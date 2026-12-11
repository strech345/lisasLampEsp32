// Tests für speechPack.js (Ansage-Paket im Browser bauen). Start: npm test (in svelte-ui/), läuft auch in
// test/native/run.sh mit. Die Ogg-Dateien werden hier nachgebaut: OpusHead, OpusTags, dann Opus-Pakete.
import { test } from "node:test";
import assert from "node:assert/strict";
import {
  crc32,
  opusPacketMs,
  parseOggOpus,
  checkPackets,
  classifyFiles,
  buildPack,
  volumeQ12FromRms,
  TIME_PART_NAMES,
  HEADER_SIZE,
  ENTRY_SIZE,
} from "./speechPack.js";

// Eine Ogg-Seite mit den gegebenen Paketen (Segmenttabelle mit 255er-Fortsetzungen)
function oggPage(packets) {
  const segs = [];
  for (const p of packets) {
    let n = p.length;
    while (n >= 255) {
      segs.push(255);
      n -= 255;
    }
    segs.push(n);
  }
  const body = packets.reduce((s, p) => s + p.length, 0);
  const page = new Uint8Array(27 + segs.length + body);
  page.set([0x4f, 0x67, 0x67, 0x53], 0); // "OggS"
  page[26] = segs.length;
  page.set(segs, 27);
  let o = 27 + segs.length;
  for (const p of packets) {
    page.set(p, o);
    o += p.length;
  }
  return page;
}

// Opus-Paket: TOC config 9 (SILK 20 ms), code 0 (ein Rahmen), dann len−1 Füllbytes
function opusPacket(len, fill = 1) {
  const p = new Uint8Array(len).fill(fill);
  p[0] = (9 << 3) | 0;
  return p;
}

function oggOpus(packetLens) {
  const head = new TextEncoder().encode("OpusHead\x01\x01\x38\x01\xc0\x5d\x00\x00\x00\x00\x00");
  const tags = new TextEncoder().encode("OpusTags\x00\x00\x00\x00\x00\x00\x00\x00");
  const pages = [oggPage([head]), oggPage([tags]), oggPage(packetLens.map((l) => opusPacket(l)))];
  const total = pages.reduce((s, p) => s + p.length, 0);
  const out = new Uint8Array(total);
  let o = 0;
  for (const p of pages) {
    out.set(p, o);
    o += p.length;
  }
  return out;
}

const KNOWN = [
  { id: "morgen", parts: 1 },
  { id: "aufstehen", parts: 1 },
  { id: "nacht", parts: 1 },
  { id: "uhrzeit", parts: 91 },
];

test("CRC-32 wie zlib", () => {
  assert.equal(crc32(new TextEncoder().encode("123456789")), 0xcbf43926);
  const a = crc32(new TextEncoder().encode("1234"));
  assert.equal(crc32(new TextEncoder().encode("56789"), a), 0xcbf43926);
});

test("Dauer eines Opus-Pakets aus dem TOC-Byte", () => {
  assert.equal(opusPacketMs(new Uint8Array([(9 << 3) | 0])), 20); // SILK 20 ms
  assert.equal(opusPacketMs(new Uint8Array([(11 << 3) | 1])), 120); // SILK 60 ms, 2 Rahmen
  assert.equal(opusPacketMs(new Uint8Array([(31 << 3) | 3, 3])), 60); // CELT 20 ms, 3 Rahmen
  assert.equal(opusPacketMs(new Uint8Array([(16 << 3) | 0])), 2.5);
});

test("Ogg zerlegen: OpusHead/OpusTags übersprungen, Paket über 255 Byte zusammengesetzt", () => {
  const { packets, error } = parseOggOpus(oggOpus([40, 300, 12]));
  assert.equal(error, null);
  assert.deepEqual(packets.map((p) => p.length), [40, 300, 12]);
  assert.notEqual(parseOggOpus(new Uint8Array([1, 2, 3, 4, 5])).error, null); // zu kurz: keine Seite …
  assert.notEqual(parseOggOpus(new Uint8Array(40)).error, null); // … kein „OggS“
});

test("Pakete prüfen: Dauer, zu lange Pakete abgelehnt", () => {
  assert.deepEqual(checkPackets([opusPacket(20), opusPacket(20)]), { durationMs: 40, error: null });
  const long = new Uint8Array([(11 << 3) | 1, 0]); // 120 ms
  assert.notEqual(checkPackets([long]).error, null);
});

test("Ordner zuordnen: Varianten, Uhrzeit-Stimme, Gründe für Übersprungenes", () => {
  const files = [
    { path: "ansagen/morgen.1.opus" },
    { path: "ansagen/Morgen.Mama.OGG" },
    { path: "ansagen/nacht.mp3" },
    { path: "ansagen/aufstehen.m4a" },
    { path: "ansagen/aufstehen.opus" },
    { path: "ansagen/kaffee.opus" },
    { path: "ansagen/ansagen.txt" },
    { path: "ansagen/uhrzeit.opus" },
    ...TIME_PART_NAMES.map((p) => ({ path: `ansagen/uhrzeit.thorsten/${p}.opus` })),
    ...TIME_PART_NAMES.slice(0, 50).map((p) => ({ path: `ansagen/uhrzeit.halb/${p}.opus` })),
  ];
  const r = classifyFiles(files, KNOWN);
  assert.deepEqual(r.clips.map((c) => c.id), ["morgen", "morgen", "aufstehen"]);
  assert.equal(r.voices.length, 1);
  assert.equal(r.voices[0].files.length, 91);
  assert.equal(r.voices[0].files[0].path, "ansagen/uhrzeit.thorsten/es_ist.opus");
  const reasons = Object.fromEntries(r.skipped.map((s) => [s.path, s.reason]));
  assert.match(reasons["ansagen/nacht.mp3"], /Skript/);
  assert.equal(reasons["ansagen/aufstehen.m4a"], undefined); // umgewandelte .opus liegt daneben → still
  assert.match(reasons["ansagen/kaffee.opus"], /unbekannte Kennung/);
  assert.match(reasons["ansagen/uhrzeit.opus"], /Ordner/);
  assert.match(reasons["uhrzeit.halb/"], /unvollständig.*41 fehlen/);
});

test("Einzeln gewählte Dateien (ohne Ordner im Pfad) werden zugeordnet", () => {
  const r = classifyFiles([{ path: "nacht.1.opus" }, { path: "morgen.ogg" }], KNOWN);
  assert.deepEqual(r.clips.map((c) => c.id), ["nacht", "morgen"]);
});

test("Paket bauen: Kopf, sortiert, Varianten, Uhrzeit-Teile, CRC", () => {
  const time = TIME_PART_NAMES.map((_, i) => [opusPacket(10 + (i % 3))]);
  const pack = buildPack([
    { id: "nacht", parts: [[opusPacket(30)]], durationMs: 20, volumeQ12: 4096 },
    { id: "morgen", parts: [[opusPacket(40), opusPacket(41)]], durationMs: 40, volumeQ12: 8192 },
    { id: "uhrzeit", parts: time, durationMs: 1820, volumeQ12: 4096 },
    { id: "morgen", parts: [[opusPacket(5)]], durationMs: 20, volumeQ12: 4096 },
  ]);
  const dv = new DataView(pack.buffer);
  assert.equal(new TextDecoder().decode(pack.subarray(0, 4)), "LLA1");
  assert.equal(dv.getUint16(4, true), 4);
  assert.equal(dv.getUint32(8, true), pack.length);
  assert.equal(dv.getUint32(12, true), crc32(pack.subarray(HEADER_SIZE)));
  const ids = [0, 1, 2, 3].map((i) =>
    new TextDecoder().decode(pack.subarray(HEADER_SIZE + i * ENTRY_SIZE, HEADER_SIZE + i * ENTRY_SIZE + 16)).replace(/\0+$/, "")
  );
  assert.deepEqual(ids, ["morgen", "morgen", "nacht", "uhrzeit"]);
  // erste Variante „morgen“ bleibt die erste (Reihenfolge der Varianten wie übergeben), Lautstärke 8192
  assert.equal(dv.getUint16(HEADER_SIZE + 28, true), 8192);
  // Uhrzeit: 91 Teile, erste Offset-Zeile zeigt hinter die Tabelle, erste Paketlänge 10
  const e = HEADER_SIZE + 3 * ENTRY_SIZE;
  const off = dv.getUint32(e + 16, true);
  assert.equal(dv.getUint16(e + 30, true), 91);
  assert.equal(dv.getUint32(off, true), 4 * 91);
  assert.equal(dv.getUint16(off + 4 * 91, true), 10);
});

test("Lautstärkefaktor: Ziel −20 dBFS, begrenzt", () => {
  assert.equal(volumeQ12FromRms(0.1), 4096);
  assert.equal(volumeQ12FromRms(0.05), 8192);
  assert.equal(volumeQ12FromRms(0.001), 4 * 4096);
  assert.equal(volumeQ12FromRms(1), 1024);
  assert.equal(volumeQ12FromRms(0), 4096);
});
