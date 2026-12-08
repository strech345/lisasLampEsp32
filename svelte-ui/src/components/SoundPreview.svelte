<!-- Klänge probehören (Einstellungen → Töne, nur bei eingeschaltetem Lautsprecher): alle erzeugten Klänge
     (Rauschen, Wellen, Melodien …, Liste aus limitsStore.soundCount) mit einem Knopf zum Anhören auf der Lampe.
     POST /play_sound {"sound"} spielt 20 s, {"sound": 0} beendet die Probe; danach setzt die Lampe den Klang der
     Szene fort. Firmware: src/route_handlers.cpp (handlePlaySound), src/web_commands.cpp; Doku: doc/audio.md. -->
<script>
  import { onDestroy } from "svelte";
  import { postJson } from "../lib/api.js";
  import { limits } from "../stores/limitsStore.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t } from "../lib/i18n.js";

  const PREVIEW_MS = 20000; // so lange spielt die Lampe eine Probe (SOUND_PREVIEW_MS in der Firmware)

  let playing = 0; // Klang, der gerade probe-spielt (0 = keiner)
  let timer = null;

  // Klänge 1 … soundCount − 1 (0 = Aus)
  $: sounds = Array.from({ length: Math.max(($limits.soundCount || 1) - 1, 0) }, (_, i) => i + 1);

  // Probe-Ende in der Oberfläche nachführen (die Lampe blendet selbst aus)
  function setPlaying(id) {
    clearTimeout(timer);
    playing = id;
    if (id) timer = setTimeout(() => (playing = 0), PREVIEW_MS);
  }
  onDestroy(() => clearTimeout(timer));

  async function play(id) {
    try {
      await postJson("/play_sound", { sound: id });
      setPlaying(id);
    } catch (e) {
      messageStore.show("error", `${$t("set.sounds.playFailed")}: ${e.message}`);
    }
  }

  async function stop() {
    setPlaying(0);
    try {
      await postJson("/play_sound", { sound: 0 });
    } catch {
      // Lampe nicht erreichbar: nichts weiter zu tun
    }
  }
</script>

<section class="group sounds">
  <h5>{$t("set.sounds.title")}</h5>
  <table class="sound-list">
    <tbody>
      {#each sounds as id}
        <tr>
          <td>{$t("sound." + id)}</td>
          <td>
            {#if playing === id}
              <button type="button" class="play" on:click={stop}>■ {$t("set.sounds.stop")}</button>
            {:else}
              <button type="button" class="play" title={$t("set.speech.play")} on:click={() => play(id)}>▶ 20 s</button>
            {/if}
          </td>
        </tr>
      {/each}
    </tbody>
  </table>
  <small class="hint">{$t("set.sounds.hint")}</small>
</section>

<style>
  .sounds h5 {
    margin: 0 0 0.4rem;
  }
  table {
    width: 100%;
    font-size: 0.85rem;
    margin: 0.3rem 0 0.4rem;
  }
  td {
    padding: 0.25rem 0.35rem;
    vertical-align: middle;
  }
  .sound-list td:first-child {
    white-space: nowrap;
    width: 1%;
  }
  .hint {
    display: block;
    font-size: 0.8rem;
    opacity: 0.8;
    margin: 0.2rem 0 0.5rem;
  }
  /* gleicher kleiner Rahmen-Knopf wie in der Ansagen-Liste */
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
    margin: 0.1rem 0.25rem 0.1rem 0;
  }
  .play:hover {
    opacity: 0.7;
  }
</style>
