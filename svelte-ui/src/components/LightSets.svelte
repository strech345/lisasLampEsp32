<script>
  // Szenen: bis zu 6 Kombinationen aus Lichtfarbe, Animation und (bei eingeschaltetem Lautsprecher) Klang.
  // Eines ist aktiv; am Drehknopf wechselt "gedrückt halten + drehen" zwischen den Sets.
  import { configStore } from "../stores/configStore.js";
  import { limits } from "../stores/limitsStore.js";
  import { speakerEnabled } from "../stores/systemStore.js";
  import { t } from "../lib/i18n.js";

  // Lichtfarben; Reihenfolge = Anzeige, id = colorMode in der Firmware
  const colorModes = [{ id: 4 }, { id: 2 }, { id: 1 }, { id: 0 }, { id: 3 }]; // Namen: color.N im Wörterbuch

  const animationModes = [{ id: 0 }, { id: 1 }, { id: 2 }]; // Namen: anim.N im Wörterbuch

  $: sets = $configStore.sets || [];
  // Klänge 0 … soundCount − 1 (Namen: sound.N im Wörterbuch); die Liste kommt von der Firmware
  $: sounds = Array.from({ length: $limits.soundCount || 1 }, (_, id) => id);
  $: activeSet = $configStore.activeSet ?? 0;

  // RGB-Objekt → "#RRGGBB" für das Farbfeld
  function rgbToHex(c) {
    const { r = 255, g = 255, b = 255 } = c || {};
    return "#" + [r, g, b].map((x) => x.toString(16).padStart(2, "0")).join("");
  }

  // Versteckte Farbwähler je Szene (für showPicker())
  let pickers = [];

  // Lichtfarbe gewählt. Beim Wechsel auf "Eigene Farbe" öffnet sich gleich der Farbwähler;
  // später ändert man die Farbe über das Farbquadrat im Auswahlfeld.
  function handleColorModeChange(i, event) {
    const mode = parseInt(event.target.value);
    configStore.updateSet(i, { colorMode: mode });
    if (mode === 3) openPicker(i);
  }

  // Öffnet den nativen Farbwähler der Szene i
  function openPicker(i) {
    const el = pickers[i];
    if (!el) return;
    try {
      el.showPicker();
    } catch {
      el.click(); // ältere Browser ohne showPicker()
    }
  }

  // "#RRGGBB" → RGB-Objekt
  function hexToRgb(hex) {
    return {
      r: parseInt(hex.substring(1, 3), 16),
      g: parseInt(hex.substring(3, 5), 16),
      b: parseInt(hex.substring(5, 7), 16),
    };
  }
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

      <!-- Lichtfarbe; bei "Eigene Farbe" steht rechts im Feld ein Farbquadrat, ein Klick darauf
           öffnet den Farbwähler -->
      <div class="color-cell">
        <select
          aria-label={$t("sets.ariaColor", { n: i + 1 })}
          class:custom={set.colorMode === 3}
          value={String(set.colorMode)}
          on:change={(e) => handleColorModeChange(i, e)}
        >
          {#each colorModes as mode}
            <option value={String(mode.id)}>{$t("color." + mode.id)}</option>
          {/each}
        </select>
        {#if set.colorMode === 3}
          <button
            type="button"
            class="swatch"
            style="background: {rgbToHex(set.color)}"
            aria-label={$t("sets.ariaCustom", { n: i + 1 })}
            title={$t("sets.ariaCustom", { n: i + 1 })}
            on:click={() => openPicker(i)}
          ></button>
        {/if}
        <!-- unsichtbarer Farbwähler (wird per showPicker() geöffnet) -->
        <input
          type="color"
          class="hidden-picker"
          tabindex="-1"
          aria-hidden="true"
          bind:this={pickers[i]}
          value={rgbToHex(set.color)}
          on:change={(e) => configStore.updateSet(i, { colorMode: 3, color: hexToRgb(e.target.value) })}
        />
      </div>

      <select
        aria-label={$t("sets.ariaAnim", { n: i + 1 })}
        value={set.animationMode}
        on:change={(e) => configStore.updateSet(i, { animationMode: parseInt(e.target.value) })}
      >
        {#each animationModes as mode}
          <option value={mode.id}>{$t("anim." + mode.id)}</option>
        {/each}
      </select>

      <!-- Klang der Szene: nur bei eingeschaltetem Lautsprecher (Settings → Töne) -->
      {#if $speakerEnabled}
        <select
          class="sound-select"
          aria-label={$t("sets.ariaSound", { n: i + 1 })}
          value={set.sound ?? 0}
          on:change={(e) => configStore.updateSet(i, { sound: parseInt(e.target.value) })}
        >
          {#each sounds as id}
            <option value={id}>{$t("sound." + id)}</option>
          {/each}
        </select>
      {/if}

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

  /* Ein Set = immer genau eine Zeile, auch bei schmalen Bildschirmen: die beiden Auswahllisten
     teilen sich den Platz und dürfen schrumpfen, alles andere hat eine feste kleine Breite */
  .set-row {
    display: grid;
    grid-template-columns: var(--row-cols);
    align-items: center;
    gap: var(--row-gap);
    padding: var(--row-pad);
    border-radius: 6px;
    border: 1px solid transparent;
  }

  /* Mit Klang-Auswahl: drei Auswahllisten teilen sich die Zeile */
  .set-row.with-sound {
    grid-template-columns: 2.5rem repeat(3, minmax(0, 1fr)) 2rem;
  }

  .set-row.active {
    border-color: var(--pico-primary, #0066cc);
  }

  input[type="radio"] {
    justify-self: start;
    margin: 0 !important;
  }

  .color-cell {
    position: relative; /* Bezug für den unsichtbaren Farbwähler (Popup erscheint dort) */
    display: flex;
    min-width: 0;
  }

  /* Eigene Farbe: rechts im Feld ein Farbquadrat ohne Rahmen, mit 5 px Abstand zum Feldrand und
     derselben Rundung wie das Feld; Text und Pfeil rücken nach links */
  .swatch {
    position: absolute;
    top: 5px;
    right: 5px;
    width: calc(var(--control-h) - 10px);
    height: calc(var(--control-h) - 10px);
    padding: 0;
    margin: 0;
    border: none !important;
    border-radius: var(--pico-border-radius, 0.25rem);
    cursor: pointer;
  }

  select.custom {
    padding-right: calc(var(--control-h) + 1.2rem) !important;
    background-position: right calc(var(--control-h) - 0.1rem) center !important;
  }

  /* Farbwähler unsichtbar über der Auswahlliste, nur zum Öffnen des nativen Dialogs */
  .hidden-picker {
    position: absolute;
    right: 0;
    bottom: 0;
    width: var(--control-h);
    height: 1px !important;
    min-height: 0 !important;
    opacity: 0;
    pointer-events: none;
    padding: 0;
    margin: 0;
    border: 0;
  }

  select {
    flex: 1 1 0;
    min-width: 0;
    width: 100% !important;
    box-sizing: border-box;
    margin: 0 !important;
    padding-left: 0.5rem !important;
    padding-right: 1.6rem !important;
    text-overflow: ellipsis;
  }



  .add {
    align-self: flex-start;
  }

  .hint {
    font-size: 0.85rem;
    opacity: 0.75;
    margin: 0;
  }

  /* Schmale Bildschirme mit Klang-Auswahl: Klang in einer zweiten Zeile unter Farbe und Animation, damit die
     Lichtfarbe lesbar bleibt (Radio und Löschen-Knopf bleiben in der ersten Zeile) */
  @media (max-width: 480px) {
    .set-row.with-sound {
      grid-template-columns: var(--row-cols);
    }
    .set-row.with-sound .sound-select {
      grid-column: 2 / 4;
      grid-row: 2;
    }
  }

  /* Schmale Bildschirme: kleinere Schrift und weniger Platz für den Pfeil → mehr Text sichtbar */
  @media (max-width: 420px) {
    select {
      font-size: 0.85rem;
      padding-left: 0.35rem !important;
      padding-right: 1.2rem !important;
      background-position: right 0.25rem center !important;
    }
  }
</style>
