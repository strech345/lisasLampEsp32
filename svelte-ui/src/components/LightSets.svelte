<script>
  // Szenen: bis zu 6 Kombinationen aus Lichtfarbe, Animation und (bei eingeschaltetem Lautsprecher) Klang.
  // Eines ist aktiv; am Drehknopf wechselt "gedrückt halten + drehen" zwischen den Sets. Die Felder einer Szene
  // kommen aus SceneEditor.svelte (dieselben wie bei Wecker und Schlafen in den Einstellungen).
  import { configStore } from "../stores/configStore.js";
  import { limits } from "../stores/limitsStore.js";
  import { speakerEnabled } from "../stores/systemStore.js";
  import { t } from "../lib/i18n.js";
  import SceneEditor from "./SceneEditor.svelte";

  $: sets = $configStore.sets || [];
  $: activeSet = $configStore.activeSet ?? 0;
</script>

<div class="sets">
  {#each sets as set, i}
    <div class="set-row" class:active={i === activeSet} class:with-sound={$speakerEnabled}>
      <input
        type="radio"
        name="activeSet"
        aria-label={$t("sets.ariaActivate", { n: i + 1 })}
        title={$t("sets.titleActivate")}
        checked={i === activeSet}
        on:change={() => configStore.setActiveSet(i)}
      />

      <SceneEditor {set} name={$t("scene.nameSet", { n: i + 1 })} withSound={$speakerEnabled}
        on:change={(e) => configStore.updateSet(i, e.detail)} />

      {#if sets.length > 1}
        <button
          type="button"
          class="icon-btn"
          aria-label={$t("sets.ariaDelete", { n: i + 1 })}
          title={$t("sets.delete")}
          on:click={() => configStore.removeSet(i)}
        >
          <svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path d="M5 5 L19 19 M19 5 L5 19" stroke="currentColor" stroke-width="3.2" stroke-linecap="round" fill="none" /></svg>
        </button>
      {/if}
    </div>
  {/each}

  <!-- Beim Maximum der Firmware (limits.maxSets) ausgegraut -->
  <button
    type="button"
    class="btn-small btn-blue add"
    disabled={sets.length >= $limits.maxSets}
    on:click={() => configStore.addSet()}
  >
    {$t("sets.add")}
  </button>
  <p class="hint">{$t("sets.hint")}</p>
</div>

<style>
  .sets {
    display: flex;
    flex-direction: column;
    gap: 0.4rem;
  }

  /* Ein Set = immer genau eine Zeile, auch bei schmalen Bildschirmen: die Auswahllisten teilen sich den Platz und
     dürfen schrumpfen, alles andere hat eine feste kleine Breite. Die Spalte des Auswahlknopfs ist schmaler als bei
     den Weckern (dort braucht der Schalter 2,5rem) — mehr Platz für die Listen */
  .set-row {
    display: grid;
    grid-template-columns: 1.4rem minmax(0, 1fr) minmax(0, 1fr) 2rem;
    align-items: center;
    gap: var(--row-gap);
    padding: var(--row-pad);
    border-radius: 6px;
    border: 1px solid transparent;
  }

  /* Mit Klang-Auswahl: drei Auswahllisten teilen sich die Zeile */
  .set-row.with-sound {
    grid-template-columns: 1.4rem minmax(0, 1.3fr) minmax(0, 1fr) minmax(0, 1fr) 2rem; /* Farbe etwas breiter: längste Namen */
  }

  .set-row.active {
    border-color: var(--pico-primary, #0066cc);
  }

  input[type="radio"] {
    justify-self: start;
    margin: 0 !important;
  }

  .add {
    align-self: flex-start;
  }

  .hint {
    font-size: 0.85rem;
    opacity: 0.75;
    margin: 0;
  }

</style>
