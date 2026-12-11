<!-- Ansagen (Einstellungen → Töne, nur bei eingeschaltetem Lautsprecher): was auf der Lampe liegt (je Kennung die
     Varianten zum Anhören, belegter Platz), Ordner vom Rechner einlesen, daraus ein Paket bauen und komplett
     hochladen. Format und Zuordnung: lib/speechPack.js; Lampe: src/speech_store.cpp; Doku: doc/audio.md. -->
<script>
  import { onMount } from "svelte";
  import { getJson, postJson, authHeaders } from "../lib/api.js";
  import { isMockEnabled } from "../lib/mockData.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t } from "../lib/i18n.js";
  import { classifyFiles, parseOggOpus, checkPackets, buildPack, volumeQ12FromRms } from "../lib/speechPack.js";

  let status = null; // Antwort von GET /get_speech
  let reading = 0; // Dateien, die gerade gelesen werden (0 = fertig)
  let preview = null; // { rows, skipped, pack, volumeHint }
  let uploadProgress = -1; // -1 = kein Upload
  let folderInput; // verstecktes Ordner-Feld, geöffnet über einen normalen Knopf (sieht aus wie die anderen)

  const kb = (bytes) => Math.round(bytes / 1024);
  const sec = (ms) => (ms / 1000).toLocaleString(undefined, { maximumFractionDigits: 1 }) + " s";

  async function load() {
    try {
      status = await getJson("/get_speech");
    } catch (e) {
      messageStore.show("error", `${$t("set.speech.loadFailed")}: ${e.message}`);
    }
  }
  onMount(load);

  // Varianten einer Kennung auf der Lampe
  function clipsOf(id, _status) {
    return (_status?.ids || []).find((x) => x.id === id)?.clips || [];
  }

  async function play(id, n) {
    try {
      await postJson("/play_speech", { id, n });
    } catch (e) {
      messageStore.show("error", `${$t("set.speech.playFailed")}: ${e.message}`);
    }
  }

  // Lautheit (RMS, 0 … 1) aus Audiodateien messen; null, wenn der Browser Opus nicht dekodieren kann
  async function measureRms(buffers) {
    const Ctx = window.OfflineAudioContext || window.webkitOfflineAudioContext;
    if (!Ctx) return null;
    let sum = 0;
    let count = 0;
    try {
      for (const buf of buffers) {
        const ctx = new Ctx(1, 24000, 24000);
        const audio = await ctx.decodeAudioData(buf.slice(0));
        const d = audio.getChannelData(0);
        for (let i = 0; i < d.length; i++) sum += d[i] * d[i];
        count += d.length;
      }
    } catch {
      return null;
    }
    return count ? Math.sqrt(sum / count) : null;
  }

  // Größe eines Eintrags im Paket (Pakete + Längenfelder, ohne Verzeichnis)
  function entryBytes(parts) {
    return parts.reduce((s, part) => s + part.reduce((a, p) => a + 2 + p.length, 0) + 2, parts.length > 1 ? 4 * parts.length : 0);
  }

  // Ordner gewählt: Dateien zuordnen, lesen, prüfen, Lautstärke messen, Paket bauen
  async function chooseFolder(event) {
    const files = [...event.target.files].map((f) => ({ path: f.webkitRelativePath || f.name, file: f }));
    event.target.value = ""; // dieselbe Auswahl später erneut möglich
    if (!status) return;
    preview = null;
    const r = classifyFiles(files, status.known || []);
    const skipped = [...r.skipped];
    const entries = [];
    const rows = [];
    let volumeHint = false;
    reading = r.clips.length + r.voices.reduce((s, v) => s + v.files.length, 0);
    for (const group of [...r.clips, ...r.voices]) {
      const buffers = [];
      const parts = [];
      let ms = 0;
      let error = null;
      for (const f of group.files) {
        const buf = await f.file.arrayBuffer();
        reading--;
        if (error) continue;
        const parsed = parseOggOpus(new Uint8Array(buf));
        const chk = parsed.error ? parsed : checkPackets(parsed.packets);
        if (chk.error) {
          error = `${f.path.split("/").pop()}: ${chk.error}`;
          continue;
        }
        buffers.push(buf);
        parts.push(parsed.packets);
        ms += chk.durationMs;
      }
      if (error) {
        skipped.push({ path: group.label, reason: error });
        continue;
      }
      const rms = await measureRms(buffers); // Uhrzeit-Stimme: ein Wert für alle Teile
      if (rms === null) volumeHint = true;
      entries.push({ id: group.id, parts, durationMs: ms, volumeQ12: volumeQ12FromRms(rms) });
      rows.push({ label: group.label, id: group.id, ms, bytes: entryBytes(parts) });
    }
    reading = 0;
    preview = { rows, skipped, pack: entries.length ? buildPack(entries) : null, volumeHint };
  }

  $: packSize = preview?.pack ? preview.pack.length : 0;
  $: total = status?.total || 0;
  $: tooMuch = packSize > total ? packSize - total : 0;
  $: largest = preview ? [...preview.rows].sort((a, b) => b.bytes - a.bytes).slice(0, 5) : [];

  // Paket hochladen (ersetzt das ganze Paket); XMLHttpRequest für den Fortschritt
  function upload() {
    if (!preview?.pack || tooMuch || uploadProgress >= 0) return;
    uploadProgress = 0;
    if (isMockEnabled()) {
      const timer = setInterval(() => {
        uploadProgress = Math.min(100, uploadProgress + 25);
        if (uploadProgress >= 100) {
          clearInterval(timer);
          uploadProgress = -1;
          preview = null;
          messageStore.show("success", $t("set.speech.uploaded"));
        }
      }, 200);
      return;
    }
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/upload_speech_pack");
    xhr.setRequestHeader("Content-Type", "application/octet-stream");
    for (const [k, v] of Object.entries(authHeaders())) xhr.setRequestHeader(k, v); // Token im Heimnetz
    xhr.upload.onprogress = (e) => {
      if (e.lengthComputable) uploadProgress = Math.round((100 * e.loaded) / e.total);
    };
    xhr.onload = () => {
      uploadProgress = -1;
      if (xhr.status === 200) {
        try {
          status = JSON.parse(xhr.responseText);
        } catch {
          load();
        }
        preview = null;
        messageStore.show("success", $t("set.speech.uploaded"));
      } else {
        let msg = xhr.statusText || `HTTP ${xhr.status}`;
        try {
          msg = JSON.parse(xhr.responseText).message || msg;
        } catch {}
        messageStore.show("error", `${$t("set.speech.uploadFailed")}: ${msg}`);
        load(); // nach einem Fehler hat die Lampe kein gültiges Paket mehr (außer bei „zu groß“)
      }
    };
    xhr.onerror = () => {
      uploadProgress = -1;
      messageStore.show("error", `${$t("set.speech.uploadFailed")}: ${$t("api.noConn", { msg: "" })}`);
    };
    xhr.send(new Blob([preview.pack]));
  }
</script>

<section class="group speech">
  <h5>{$t("set.speech.title")}</h5>
  {#if !status}
    <small>{$t("set.speech.loading")}</small>
  {:else}
    <!-- Belegter Platz in der Partition „audio“ -->
    <div class="line">
      <span>{$t("set.speech.used", { used: kb(status.used), total: kb(status.total) })}</span>
    </div>
    <progress value={status.used} max={status.total}></progress>
    {#if !status.valid && status.error !== "kein Paket"}
      <div class="warn"><span>{$t("set.speech.invalid", { msg: status.error })}</span></div>
    {/if}

    <!-- Auf der Lampe: je Kennung die Varianten zum Anhören -->
    <table class="speech-list">
      <tbody>
        {#each status.known || [] as k}
          <tr>
            <td>{$t("speech." + k.id)}</td>
            <td>
              {#each clipsOf(k.id, status) as c}
                <button type="button" class="play" title={$t("set.speech.play")} on:click={() => play(k.id, c.n)}>
                  ▶ {k.parts > 1 ? $t("set.speech.voice", { n: c.n }) : sec(c.ms)}
                </button>
              {:else}
                <small>{$t("set.speech.none")}</small>
              {/each}
            </td>
          </tr>
        {/each}
      </tbody>
    </table>

    <!-- Ordner vom Rechner: Vorschau, Größe, Hochladen -->
    <button type="button" class="btn-small btn-blue" on:click={() => folderInput.click()}>{$t("set.speech.choose")}</button>
    <input bind:this={folderInput} type="file" webkitdirectory multiple on:change={chooseFolder} hidden />
    <small class="hint">{$t("set.speech.chooseHint")}</small>
    {#if reading > 0}
      <small>{$t("set.speech.reading", { n: reading })}</small>
    {/if}
    {#if preview}
      {#if preview.rows.length}
        <table class="speech-preview">
          <thead>
            <tr><th>{$t("set.speech.colFile")}</th><th>{$t("set.speech.colId")}</th><th>{$t("set.speech.colDur")}</th><th>{$t("set.speech.colSize")}</th></tr>
          </thead>
          <tbody>
            {#each preview.rows as r}
              <tr><td>{r.label}</td><td>{$t("speech." + r.id)}</td><td>{sec(r.ms)}</td><td>{kb(r.bytes)} KB</td></tr>
            {/each}
          </tbody>
        </table>
      {:else}
        <small>{$t("set.speech.empty")}</small>
      {/if}
      {#if preview.skipped.length}
        <details open>
          <summary>{$t("set.speech.skipped", { n: preview.skipped.length })}</summary>
          <ul class="skipped">
            {#each preview.skipped as s}<li><code>{s.path}</code> – {s.reason}</li>{/each}
          </ul>
        </details>
      {/if}
      {#if preview.volumeHint}
        <small class="hint">{$t("set.speech.volumeHint")}</small>
      {/if}
      {#if preview.pack}
        <div class="line">
          <span>{$t("set.speech.packSize", { size: kb(packSize), total: kb(total) })}</span>
        </div>
        <progress class:too-big={tooMuch > 0} value={Math.min(packSize, total)} max={total}></progress>
        {#if tooMuch}
          <div class="warn">
            <span>{$t("set.speech.tooBig", { kb: Math.ceil(tooMuch / 1024) })}</span>
            <ul class="skipped">{#each largest as r}<li>{r.label} – {kb(r.bytes)} KB</li>{/each}</ul>
          </div>
        {/if}
        <button type="button" class="btn-small btn-blue" disabled={tooMuch > 0 || uploadProgress >= 0} on:click={upload}>
          {uploadProgress >= 0 ? $t("set.speech.uploading", { p: uploadProgress }) : $t("set.speech.upload")}
        </button>
        <small class="hint">{$t("set.speech.uploadHint")}</small>
      {/if}
    {/if}
  {/if}
</section>

<style>
  .speech h5 {
    margin: 0 0 0.4rem;
  }
  progress {
    width: 100%;
    margin: 0.2rem 0 0.6rem;
  }
  progress.too-big {
    accent-color: var(--pico-del-color, #c62828);
  }
  table {
    width: 100%;
    font-size: 0.85rem;
    margin: 0.3rem 0 0.6rem;
  }
  td,
  th {
    padding: 0.25rem 0.35rem;
    vertical-align: middle;
  }
  .speech-list td:first-child {
    white-space: nowrap;
    width: 1%;
  }
  .speech-list button {
    margin: 0.1rem 0.25rem 0.1rem 0;
  }
  .skipped {
    font-size: 0.8rem;
    margin: 0.2rem 0 0.4rem 1rem;
    padding: 0;
  }
  .skipped li {
    margin: 0.1rem 0;
  }
  .line {
    font-size: 0.9rem;
  }
  .hint {
    display: block;
    font-size: 0.8rem;
    opacity: 0.8;
    margin: 0.2rem 0 0.5rem;
  }
  .warn {
    font-size: 0.85rem;
    padding: 0.4rem 0.6rem;
    margin: 0.3rem 0;
    border-left: 3px solid #d97706;
    background: rgba(217, 119, 6, 0.08);
  }
  .play {
    background: none;
    border: 1px solid currentColor;
    border-radius: 4px;
    cursor: pointer;
    font-size: 0.75rem;
    padding: 1px 6px;
    color: inherit;
    line-height: 1.4;
    width: auto;
  }
  .play:hover {
    opacity: 0.7;
  }
</style>
