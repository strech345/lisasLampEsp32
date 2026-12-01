<!-- Eigenes Stück (Einstellungen → Töne, nur bei eingeschaltetem Lautsprecher): Notentext bearbeiten, auf der Lampe
     probehören (POST /play_melody, spielt einmal durch) und speichern (Feld melody der Konfiguration). Geprüft wird
     auf der Lampe (gleicher Prüfer wie beim Spielen, lib/lamp_logic/src/audio_melody.cpp); Fehler mit Zeichenposition
     kommen als Meldung zurück. Wählbar ist das Stück danach wie jeder Klang („Eigenes Stück“). Doku: doc/audio.md. -->
<script>
  import { postJson } from "../lib/api.js";
  import { configStore } from "../stores/configStore.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t } from "../lib/i18n.js";

  const MAX = 255; // MELODY_TEXT_MAX − 1 (Firmware)

  let text = null; // Bearbeitungsstand; null = noch der gespeicherte Text
  let playing = false;
  $: saved = $configStore.melody ?? "";
  $: shown = text ?? saved;
  $: changed = text !== null && text !== saved;

  // Probe auf der Lampe starten
  async function listen() {
    try {
      await postJson("/play_melody", { text: shown });
      playing = true;
    } catch (e) {
      messageStore.show("error", `${$t("set.melody.playFailed")}: ${e.message}`);
    }
  }

  // Probe beenden
  async function stop() {
    playing = false;
    try {
      await postJson("/play_melody", { text: "" });
    } catch {
      // Lampe nicht erreichbar: nichts weiter zu tun
    }
  }

  // Speichern (Fehler zeigt configStore); danach gilt wieder der gespeicherte Text
  async function save() {
    await configStore.updateMelody(shown);
    text = null;
  }
</script>

<section class="group melody">
  <h5>{$t("set.melody.title")}</h5>
  <small class="hint">{$t("set.melody.hint")}</small>
  <textarea rows="4" maxlength={MAX} spellcheck="false" value={shown}
    on:input={(e) => (text = e.target.value)}></textarea>
  <div class="row">
    <small>{shown.length} / {MAX}</small>
    <span class="buttons">
      <button type="button" class="btn-small btn-blue" disabled={!shown.trim()} on:click={listen}>
        {$t("set.melody.play")}</button>
      {#if playing}
        <button type="button" class="btn-small" on:click={stop}>{$t("set.melody.stop")}</button>
      {/if}
      <button type="button" class="btn-small btn-blue" disabled={!changed} on:click={save}>{$t("set.melody.save")}</button>
    </span>
  </div>
</section>

<style>
  .melody h5 {
    margin: 0 0 0.4rem;
  }
  .hint {
    display: block;
    margin-bottom: 0.4rem;
  }
  textarea {
    font-family: monospace;
    font-size: 0.85rem;
    margin-bottom: 0.3rem;
  }
  .row {
    display: flex;
    flex-wrap: wrap;
    justify-content: space-between;
    align-items: center;
    gap: 0.4rem;
  }
  .buttons button {
    margin: 0 0 0 0.3rem;
  }
</style>
