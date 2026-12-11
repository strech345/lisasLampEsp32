<!-- Knopf für den Testlauf von Wecker bzw. Gute Nacht (Einstellungen → Wecker / Schlafen): startet sofort mit 1 min
     Dauer (Licht, Klang, Ansagen und Kurve wie echt); während des Laufs wird er zum Stopp-Knopf mit Restzeit,
     während eines anderen Laufs ist er gesperrt. Danach ist die Lampe wieder wie vorher.
     Gemeinsamer Stand und Abfrage: stores/testRunStore.js. -->
<script>
  import { onMount } from "svelte";
  import { testRun, pollTestRun, sendTestRun } from "../stores/testRunStore.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t } from "../lib/i18n.js";

  export let mode = "alarm"; // "alarm" | "goodnight"
  export let label = "";
  export let disabled = false;

  // Restzeit als m:ss
  const clock = (ms) => {
    const s = Math.ceil(ms / 1000);
    return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
  };

  async function send(m) {
    try {
      await sendTestRun(m);
    } catch (e) {
      messageStore.show("error", `${$t("set.testRun.failed")}: ${e.message}`);
    }
  }

  onMount(pollTestRun);
</script>

<div class="test-run">
  {#if $testRun.mode === mode}
    <button class="btn-small stop" type="button" disabled={$testRun.busy || disabled} on:click={() => send("stop")}>
      {$t("set.testRun.stop")} · {clock($testRun.leftMs)}
    </button>
  {:else}
    <button class="btn-small btn-blue" type="button" disabled={$testRun.busy || disabled || $testRun.mode !== "none"}
      on:click={() => send(mode)}>
      {label}
    </button>
  {/if}
</div>

<style>
  .test-run {
    margin-top: 0.5rem;
  }
  .test-run button {
    font-variant-numeric: tabular-nums;
  }
  /* Stopp: rot wie Löschen */
  .stop {
    background: var(--pico-del-color);
    border-color: var(--pico-del-color);
    color: #fff;
  }
</style>
