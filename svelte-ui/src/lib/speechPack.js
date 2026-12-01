// Ansage-Paket im Browser bauen (Gegenstück zu lib/lamp_logic/src/speech_pack.cpp der Lampe; Format dort und in
// doc/audio.md → „Ansagen“). Reine Logik ohne DOM: Ogg-Dateien zerlegen, Dateien eines Ordners den Kennungen
// zuordnen, Paket zusammensetzen. Die Lautstärke misst Settings.svelte (decodeAudioData) und gibt sie hier mit.
// Tests: speechPack.test.js (npm test, läuft auch in test/native/run.sh).

export const HEADER_SIZE = 16;
export const ENTRY_SIZE = 32;
export const MAX_PACKET_MS = 60; // längere Opus-Pakete passen nicht in den Puffer der Lampe
export const TIME_PARTS = 91;

// Namen der 91 Uhrzeit-Teile in fester Reihenfolge (wie speech_ids.h): es_ist, h00–h23, m01–m59, wd1–wd7
export const TIME_PART_NAMES = [
  "es_ist",
  ...Array.from({ length: 24 }, (_, h) => "h" + String(h).padStart(2, "0")),
  ...Array.from({ length: 59 }, (_, m) => "m" + String(m + 1).padStart(2, "0")),
  ...Array.from({ length: 7 }, (_, d) => "wd" + (d + 1)),
];

const OPUS_EXT = ["opus", "ogg"];
// Audiodateien, die erst das Skript (scripts/make_speech_clips.py) in Opus umwandeln muss
const OTHER_AUDIO_EXT = ["mp3", "m4a", "aac", "wav", "flac", "amr", "3gp", "webm", "wma", "aiff", "aif", "mp4"];

// --- CRC-32 (wie zlib und speechCrc32 der Lampe) ---
let crcTable = null;
export function crc32(bytes, crc = 0) {
  if (!crcTable) {
    crcTable = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      crcTable[n] = c >>> 0;
    }
  }
  crc = ~crc >>> 0;
  for (let i = 0; i < bytes.length; i++) crc = crcTable[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
  return ~crc >>> 0;
}

// --- Opus ---

// Dauer eines Opus-Pakets in Millisekunden aus dem TOC-Byte (RFC 6716, Abschnitt 3.1); null bei kaputtem Paket
export function opusPacketMs(packet) {
  if (!packet || packet.length < 1) return null;
  const toc = packet[0];
  const config = toc >> 3;
  let frameMs;
  if (config < 12) frameMs = [10, 20, 40, 60][config & 3]; // SILK
  else if (config < 16) frameMs = [10, 20][config & 1]; // Hybrid
  else frameMs = [2.5, 5, 10, 20][config & 3]; // CELT
  const code = toc & 3;
  let frames = 1;
  if (code === 1 || code === 2) frames = 2;
  else if (code === 3) {
    if (packet.length < 2) return null;
    frames = packet[1] & 0x3f;
  }
  return frames * frameMs;
}

// Ogg-Datei → { packets: [Uint8Array], error } (Opus-Pakete ohne OpusHead/OpusTags)
export function parseOggOpus(bytes) {
  const packets = [];
  let pos = 0;
  let pending = []; // Teile eines Pakets, das über Seitengrenzen geht
  while (pos + 27 <= bytes.length) {
    if (bytes[pos] !== 0x4f || bytes[pos + 1] !== 0x67 || bytes[pos + 2] !== 0x67 || bytes[pos + 3] !== 0x53)
      return { packets: [], error: "keine Ogg-Datei" };
    const nSegs = bytes[pos + 26];
    let data = pos + 27 + nSegs;
    if (data > bytes.length) return { packets: [], error: "Datei abgeschnitten" };
    for (let i = 0; i < nSegs; i++) {
      const len = bytes[pos + 27 + i];
      if (data + len > bytes.length) return { packets: [], error: "Datei abgeschnitten" };
      pending.push(bytes.subarray(data, data + len));
      data += len;
      if (len < 255) {
        // Paket fertig
        const total = pending.reduce((s, p) => s + p.length, 0);
        const pkt = new Uint8Array(total);
        let o = 0;
        for (const p of pending) {
          pkt.set(p, o);
          o += p.length;
        }
        packets.push(pkt);
        pending = [];
      }
    }
    pos = data;
  }
  if (packets.length < 2) return { packets: [], error: "keine Opus-Datei" };
  const head = new TextDecoder().decode(packets[0].subarray(0, 8));
  if (head !== "OpusHead") return { packets: [], error: "keine Opus-Datei (Ogg mit anderem Codec)" };
  return { packets: packets.slice(2).filter((p) => p.length > 0), error: null };
}

// Pakete prüfen → { durationMs, error }
export function checkPackets(packets) {
  let ms = 0;
  for (const p of packets) {
    const d = opusPacketMs(p);
    if (d === null) return { durationMs: 0, error: "kaputtes Opus-Paket" };
    if (d > MAX_PACKET_MS) return { durationMs: 0, error: `Pakete länger als ${MAX_PACKET_MS} ms – mit dem Skript neu umwandeln` };
    if (p.length > 1275) return { durationMs: 0, error: "Opus-Paket zu groß" };
    ms += d;
  }
  if (packets.length === 0) return { durationMs: 0, error: "leer" };
  return { durationMs: Math.round(ms), error: null };
}

// --- Ordner → Einträge ---

// Dateiname zerlegen: "morgen.mama.ogg" → { id: "morgen", ext: "ogg" }
function splitName(name) {
  const lower = name.toLowerCase();
  const dot = lower.indexOf(".");
  const ext = lower.includes(".") ? lower.slice(lower.lastIndexOf(".") + 1) : "";
  return { id: dot > 0 ? lower.slice(0, dot) : lower, ext, stem: lower.includes(".") ? lower.slice(0, lower.lastIndexOf(".")) : lower };
}

// Ordnet die Dateien eines gewählten Ordners zu (ohne sie zu lesen).
// files: [{ path: "ansagen/morgen.1.opus", ... }] (path = webkitRelativePath), known: [{ id, parts }] von /get_speech
// → { clips: [{ id, label, files: [file] }], voices: [{ id, label, files: [file × 91] }], skipped: [{ path, reason }] }
export function classifyFiles(files, known) {
  const knownMap = new Map(known.map((k) => [k.id, k.parts]));
  const clips = [];
  const skipped = [];
  const folders = new Map(); // "uhrzeit.thorsten" → Map(teilname → file)
  for (const f of files) {
    const parts = f.path.split("/").filter(Boolean);
    // ohne den gewählten Ordner selbst; einzeln gewählte Dateien (kein Ordner im Pfad) zählen wie Dateien im Ordner
    const rel = parts.length > 1 ? parts.slice(1) : parts;
    if (rel.length === 0) continue;
    const name = rel[rel.length - 1];
    if (name.startsWith(".")) continue; // versteckte Dateien (.DS_Store …)
    if (rel.length === 1) {
      const { id, ext } = splitName(name);
      if (name.toLowerCase() === "ansagen.txt") continue; // Texte für das Skript
      if (!OPUS_EXT.includes(ext)) {
        if (OTHER_AUDIO_EXT.includes(ext)) {
          const opusTwin = files.some((o) => o.path.toLowerCase() === f.path.toLowerCase().replace(/\.[^.]+$/, ".opus"));
          if (!opusTwin) skipped.push({ path: f.path, reason: "keine Opus-Datei – mit dem Skript umwandeln" });
        } else {
          skipped.push({ path: f.path, reason: "keine Audiodatei" });
        }
        continue;
      }
      if (!knownMap.has(id)) {
        skipped.push({ path: f.path, reason: `unbekannte Kennung „${id}“` });
        continue;
      }
      if (knownMap.get(id) !== 1) {
        skipped.push({ path: f.path, reason: `„${id}“ braucht einen Ordner ${id}.<name>/ mit allen Teilen` });
        continue;
      }
      clips.push({ id, label: name, files: [f] });
    } else if (rel.length === 2) {
      const folder = rel[0].toLowerCase();
      if (!folders.has(folder)) folders.set(folder, new Map());
      const { stem, ext } = splitName(name);
      if (OPUS_EXT.includes(ext)) folders.get(folder).set(stem, f);
    } else {
      skipped.push({ path: f.path, reason: "zu tief verschachtelt" });
    }
  }
  const voices = [];
  for (const [folder, map] of folders) {
    const id = folder.split(".")[0];
    if (knownMap.get(id) !== TIME_PARTS) {
      skipped.push({ path: folder + "/", reason: `unbekannter Ordner (erwartet z. B. uhrzeit.<name>/)` });
      continue;
    }
    const missing = TIME_PART_NAMES.filter((p) => !map.has(p));
    if (missing.length > 0) {
      const list = missing.length > 6 ? missing.slice(0, 6).join(", ") + ` … (${missing.length} fehlen)` : missing.join(", ");
      skipped.push({ path: folder + "/", reason: `Uhrzeit-Stimme unvollständig: ${list}` });
      continue;
    }
    voices.push({ id, label: folder + "/", files: TIME_PART_NAMES.map((p) => map.get(p)) });
  }
  return { clips, voices, skipped };
}

// --- Paket bauen ---

// entries: [{ id, parts: [[Uint8Array packet …] …], durationMs, volumeQ12 }] → Uint8Array (nach Kennung sortiert,
// Varianten in der übergebenen Reihenfolge)
export function buildPack(entries) {
  const sorted = entries.map((e, i) => ({ ...e, i })).sort((a, b) => (a.id < b.id ? -1 : a.id > b.id ? 1 : a.i - b.i));
  // Datenblöcke der Einträge
  const blocks = sorted.map((e) => {
    const n = e.parts.length;
    const tableSize = n > 1 ? 4 * n : 0;
    let size = tableSize;
    for (const part of e.parts) size += part.reduce((s, p) => s + 2 + p.length, 0) + 2;
    const b = new Uint8Array(size);
    const dv = new DataView(b.buffer);
    let o = tableSize;
    e.parts.forEach((part, pi) => {
      if (n > 1) dv.setUint32(4 * pi, o, true);
      for (const p of part) {
        dv.setUint16(o, p.length, true);
        b.set(p, o + 2);
        o += 2 + p.length;
      }
      dv.setUint16(o, 0, true);
      o += 2;
    });
    return b;
  });
  const dirEnd = HEADER_SIZE + sorted.length * ENTRY_SIZE;
  const total = dirEnd + blocks.reduce((s, b) => s + b.length, 0);
  const out = new Uint8Array(total);
  const dv = new DataView(out.buffer);
  let off = dirEnd;
  sorted.forEach((e, i) => {
    const at = HEADER_SIZE + i * ENTRY_SIZE;
    const idBytes = new TextEncoder().encode(e.id);
    out.set(idBytes.subarray(0, 15), at);
    dv.setUint32(at + 16, off, true);
    dv.setUint32(at + 20, blocks[i].length, true);
    dv.setUint32(at + 24, e.durationMs, true);
    dv.setUint16(at + 28, e.volumeQ12, true);
    dv.setUint16(at + 30, e.parts.length, true);
    out.set(blocks[i], off);
    off += blocks[i].length;
  });
  out.set([0x4c, 0x4c, 0x41, 0x31], 0); // "LLA1"
  dv.setUint16(4, sorted.length, true);
  dv.setUint32(8, total, true);
  dv.setUint32(12, crc32(out.subarray(HEADER_SIZE)), true);
  return out;
}

// Lautstärkefaktor (Q12, 4096 = 1,0) aus dem gemessenen RMS (0 … 1): Ziel −20 dBFS, begrenzt auf ¼ … 4
export function volumeQ12FromRms(rms) {
  if (!rms || rms <= 0) return 4096;
  const f = 0.1 / rms;
  return Math.round(4096 * Math.min(4, Math.max(0.25, f)));
}
