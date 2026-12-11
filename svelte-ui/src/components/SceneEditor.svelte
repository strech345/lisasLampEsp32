<!-- Eine Szene bearbeiten: Lichtfarbe (bei "Eigene Farbe" mit Farbquadrat, das den Farbwähler öffnet), Animation und
     (mit Lautsprecher) Klang. Gibt drei bzw. zwei Zellen ohne eigene Hülle aus — die Anordnung (Raster) bestimmt der
     Aufrufer: Szenen-Zeilen auf der Startseite (LightSets.svelte), Wecker und Schlafen in den Einstellungen.
     Änderungen meldet sie als Ereignis "change" mit den geänderten Feldern ({colorMode}, {color}, …). -->
<script>
  import { createEventDispatcher } from "svelte";
  import { limits } from "../stores/limitsStore.js";
  import { t } from "../lib/i18n.js";

  export let set;               // { colorMode, animationMode, sound, color: {r, g, b} }
  export let name;              // Name für Vorlesehilfen, z. B. "Szene 2" oder "Wecker"
  export let withSound = false; // Klang-Auswahl zeigen (Lautsprecher an)

  const dispatch = createEventDispatcher();

  // Lichtfarben; Reihenfolge = Anzeige, id = colorMode in der Firmware (Namen: color.N im Wörterbuch)
  const colorModes = [4, 2, 1, 0, 3];
  const animationModes = [0, 1, 2]; // Namen: anim.N im Wörterbuch
  // Klänge 0 … soundCount − 1 (Namen: sound.N im Wörterbuch); die Liste kommt von der Firmware
  $: sounds = Array.from({ length: $limits.soundCount || 1 }, (_, id) => id);

  let picker; // versteckter Farbwähler (für showPicker())

  // RGB-Objekt → "#RRGGBB" für das Farbfeld
  function rgbToHex(c) {
    const { r = 255, g = 255, b = 255 } = c || {};
    return "#" + [r, g, b].map((x) => x.toString(16).padStart(2, "0")).join("");
  }

  // "#RRGGBB" → RGB-Objekt
  function hexToRgb(hex) {
    return {
      r: parseInt(hex.substring(1, 3), 16),
      g: parseInt(hex.substring(3, 5), 16),
      b: parseInt(hex.substring(5, 7), 16),
    };
  }

  // Lichtfarbe gewählt. Beim Wechsel auf "Eigene Farbe" öffnet sich gleich der Farbwähler;
  // später ändert man die Farbe über das Farbquadrat im Auswahlfeld.
  function colorModeChanged(event) {
    const mode = parseInt(event.target.value);
    dispatch("change", { colorMode: mode });
    if (mode === 3) openPicker();
  }

  // Öffnet den nativen Farbwähler
  function openPicker() {
    if (!picker) return;
    try {
      picker.showPicker();
    } catch {
      picker.click(); // ältere Browser ohne showPicker()
    }
  }
</script>

<!-- Lichtfarbe; bei "Eigene Farbe" steht rechts im Feld ein Farbquadrat, ein Klick darauf öffnet den Farbwähler -->
<div class="color-cell">
  <select
    aria-label={$t("scene.ariaColor", { name })}
    class:custom={set.colorMode === 3}
    value={String(set.colorMode)}
    on:change={colorModeChanged}
  >
    {#each colorModes as id}
      <option value={String(id)}>{$t("color." + id)}</option>
    {/each}
  </select>
  {#if set.colorMode === 3}
    <button
      type="button"
      class="swatch"
      style="background: {rgbToHex(set.color)}"
      aria-label={$t("scene.ariaCustom", { name })}
      title={$t("scene.ariaCustom", { name })}
      on:click={openPicker}
    ></button>
  {/if}
  <!-- unsichtbarer Farbwähler (wird per showPicker() geöffnet); liegt absolut über dem Feld und nimmt keinen
       Platz in der Zeile ein -->
  <input
    type="color"
    class="hidden-picker"
    tabindex="-1"
    aria-hidden="true"
    bind:this={picker}
    value={rgbToHex(set.color)}
    on:change={(e) => dispatch("change", { colorMode: 3, color: hexToRgb(e.target.value) })}
  />
</div>

<select
  aria-label={$t("scene.ariaAnim", { name })}
  value={set.animationMode}
  on:change={(e) => dispatch("change", { animationMode: parseInt(e.target.value) })}
>
  {#each animationModes as id}
    <option value={id}>{$t("anim." + id)}</option>
  {/each}
</select>

{#if withSound}
  <select
    aria-label={$t("scene.ariaSound", { name })}
    value={set.sound ?? 0}
    on:change={(e) => dispatch("change", { sound: parseInt(e.target.value) })}
  >
    {#each sounds as id}
      <option value={id}>{$t("sound." + id)}</option>
    {/each}
  </select>
{/if}

<style>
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

  /* Farbwähler unsichtbar am rechten Rand des Felds, nur zum Öffnen des nativen Dialogs. position mit !important:
     Pico setzt Eingabefelder auf relative — dann nahm er 2,4rem Platz ein und ließ eine Lücke hinter dem Feld */
  .hidden-picker {
    position: absolute !important;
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
