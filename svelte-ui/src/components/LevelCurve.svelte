<!-- Kurven über die Dauer von Wecker oder Gute Nacht in einem Diagramm mit Legende (Einstellungen → Wecker bzw.
     Schlafen): Helligkeit und (bei eingeschaltetem Lautsprecher) Lautstärke. Je Linie drei Punkte: Anfang (x = 0 %)
     und Ende (x = 100 %) nur senkrecht verschiebbar, die Mitte auch in der Zeit an 8 Positionen (1/9 … 8/9 der
     Dauer: Abstand zum Rand = ein Schritt, nie ganz am Rand). Stufen 0–7 (0 = aus bzw. still).
     Helligkeit: LED-Stufe, dazwischen linear (lib/lamp_logic/src/level_curve.cpp); Lautstärke: 1 = −56 dB … 7 = 0 dB,
     dazwischen gleichmäßig in dB (audio_gain.cpp), Klang und Ansagen folgen.
     Bedienung mit Maus/Finger (ziehen) oder Tastatur (Punkt anwählen, ↑/↓ Stufe, ←/→ Lage der Mitte). Liegen zwei
     Punkte aufeinander, greift man den der zuletzt gezeichneten Linie. Gespeichert wird beim Loslassen: Ereignis
     „change“ mit { key, curve: {start, mid, end, midPos} }.
     Optional Marker am unteren Rand (marks, z. B. die drei Aufsteh-Ansagen des Weckers): nur waagerecht ziehbar,
     0–100 % der Dauer in 5-%-Schritten, Reihenfolge bleibt (ein Marker kommt nicht an seinen Nachbarn vorbei);
     Ereignis „marks“ mit den neuen Werten beim Loslassen. Senkrechte gestrichelte Linie zeigt den Zeitpunkt im Diagramm.
     Vorschau: Solange ein Punkt gehalten wird, meldet das Diagramm „preview“ mit { key, level } (beim Greifen und bei
     jeder neuen Stufe) und beim Loslassen „previewEnd“ — die Lampe zeigt so die Helligkeit bzw. Lautstärke live.
     Unten eine Zeitleiste in Minuten bzw. Stunden ab Beginn, Abstände passend zur Dauer (durationMin).
     Testlauf: progress (0–1, sonst null) zeigt als durchgehende senkrechte Linie, wo der Lauf gerade steht; sie
     gleitet zwischen zwei Abfragen (jede Sekunde) gleichmäßig weiter — progress ist schon auf die nächste Abfrage
     vorausgerechnet (testRunStore.js), so steht sie auf der aktuellen Zeit.
     Doku: doc/audio.md, doc/bedienung.md. -->
<script>
  import { createEventDispatcher } from "svelte";
  import { t } from "../lib/i18n.js";

  // Linien: [{ key: Feld in den Systemeinstellungen, curve: {start, mid, end, midPos}, color, label }]
  export let lines = [];
  // Marker am unteren Rand: { values: [% der Dauer, aufsteigend], color, label } oder null
  export let marks = null;
  // Dauer in Minuten (Wecker bzw. Gute Nacht) für die Zeitleiste
  export let durationMin = 30;
  export let disabled = false;
  // Zeitpunkt des laufenden Tests als Anteil der Dauer (0–1), null = kein Test
  export let progress = null;

  const dispatch = createEventDispatcher();

  // Zeichenfläche (SVG-Einheiten): Diagramm zwischen X0…X1 und Y0 (Stufe 7) … Y1 (Stufe 0)
  // Zahlen der Stufen ganz links (x = 0), Raster von X0 bis an den rechten Rand; der Ende-Punkt (Radius 6) ragt
  // höchstens 1 Einheit über die Kante, deshalb overflow: visible
  const W = 400;
  const X0 = 20, X1 = 394, Y0 = 10, Y1 = 196;
  const YT = Y1 + 18;                  // Grundlinie der Zeitleiste direkt unter der Stufe 0 (im Hintergrund)
  const YM = Y1 + 14;                  // Mitte der Marker: dürfen die Zeitleiste überdecken
  const MARK_STEP = 5;                 // Marker rasten in 5-%-Schritten ein
  $: H = marks ? YM + 12 : YT + 4;     // mit Markern Platz für ihren unteren Rand
  const LEVELS = [0, 1, 2, 3, 4, 5, 6, 7];
  const MID_POSITIONS = 8; // wie CURVE_MID_POSITIONS in der Firmware: Mitte bei (pos + 1) / 9
  const POSITIONS = [0, 1, 2, 3, 4, 5, 6, 7];

  const xOf = (pct) => X0 + ((X1 - X0) * pct) / 100;
  const posPct = (pos) => ((pos + 1) * 100) / (MID_POSITIONS + 1); // Position der Mitte → % der Dauer
  const yOf = (level) => Y1 - ((Y1 - Y0) * level) / 7;
  const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));

  // Zeitleiste: Schrittweite so, dass etwa 3–6 Marken entstehen; die letzte Marke ist immer das Ende der Dauer
  // (liegt die letzte runde Marke zu nah davor, entfällt sie)
  const TIME_STEPS = [1, 2, 5, 10, 15, 20, 30, 60, 120, 180, 240, 360, 720];
  function timeTicks(d) {
    d = Math.max(1, Math.round(d || 1));
    const step = TIME_STEPS.find((s) => d / s <= 6) || 720;
    const ticks = [];
    for (let m = 0; m < d; m += step) ticks.push(m);
    if (ticks.length > 1 && d - ticks[ticks.length - 1] < step * 0.6) ticks.pop();
    ticks.push(d);
    return ticks;
  }
  // Beschriftung: unter 2 h in Minuten ohne Einheit („45“), sonst Stunden („1:30“, die letzte mit „h“)
  function timeLabel(m, last, d) {
    if (d < 120) return `${m}`;
    const h = Math.floor(m / 60), r = m % 60;
    const txt = r ? `${h}:${String(r).padStart(2, "0")}` : `${h}`;
    return last ? `${txt} h` : txt;
  }
  $: ticks = timeTicks(durationMin);

  let svg;
  let drag = null;     // { key, point: "start" | "mid" | "end", before: JSON, level: zuletzt gemeldete Stufe }
  let markDrag = null; // { i: Nummer des Markers, before: JSON }

  // Marker i auf pct setzen (gerastert, zwischen den Nachbarn)
  function setMark(i, pct) {
    const v = [...marks.values];
    const lo = i > 0 ? v[i - 1] : 0;
    const hi = i < v.length - 1 ? v[i + 1] : 100;
    v[i] = clamp(Math.round(pct / MARK_STEP) * MARK_STEP, lo, hi);
    marks = { ...marks, values: v };
  }
  function markDown(e, i) {
    if (disabled) return;
    e.preventDefault();
    e.currentTarget.setPointerCapture(e.pointerId);
    markDrag = { i, before: JSON.stringify(marks.values) };
    setMark(i, ((svgPoint(e).x - X0) * 100) / (X1 - X0));
  }
  function markSave(before) {
    if (JSON.stringify(marks.values) !== before) dispatch("marks", marks.values);
  }
  // Tastatur: ←/→ einen Schritt
  function markKey(e, i) {
    if (disabled || (e.key !== "ArrowLeft" && e.key !== "ArrowRight")) return;
    e.preventDefault();
    const before = JSON.stringify(marks.values);
    setMark(i, marks.values[i] + (e.key === "ArrowRight" ? MARK_STEP : -MARK_STEP));
    markSave(before);
  }

  const lineOf = (k) => lines.find((l) => l.key === k);

  // Zeigerposition → SVG-Koordinaten
  function svgPoint(e) {
    const p = svg.createSVGPoint();
    p.x = e.clientX;
    p.y = e.clientY;
    return p.matrixTransform(svg.getScreenCTM().inverse());
  }

  // Punkt an die Zeigerposition setzen: Stufe gerundet, Mitte zusätzlich auf die nächste der 8 Positionen.
  // Die Kurve wird im Linien-Objekt ersetzt; der Elternteil bekommt sie mit „change“ beim Loslassen.
  function moveTo(k, point, e) {
    const p = svgPoint(e);
    const level = clamp(Math.round(((Y1 - p.y) * 7) / (Y1 - Y0)), 0, 7);
    const ln = lineOf(k);
    const c = { ...ln.curve, [point]: level };
    if (point === "mid")
      c.midPos = clamp(Math.round(((p.x - X0) * (MID_POSITIONS + 1)) / (X1 - X0)) - 1, 0, MID_POSITIONS - 1);
    ln.curve = c;
    lines = lines;
    // Vorschau nur bei neuer Stufe melden (nicht bei jeder Mausbewegung)
    if (drag && drag.level !== level) {
      drag.level = level;
      dispatch("preview", { key: k, level });
    }
  }

  function down(e, k, point) {
    if (disabled) return;
    e.preventDefault();
    e.currentTarget.setPointerCapture(e.pointerId);
    drag = { key: k, point, before: JSON.stringify(lineOf(k).curve), level: -1 };
    moveTo(k, point, e);
  }
  function move(e) {
    if (drag) moveTo(drag.key, drag.point, e);
    else if (markDrag) setMark(markDrag.i, ((svgPoint(e).x - X0) * 100) / (X1 - X0));
  }
  function up() {
    if (markDrag) {
      const { before } = markDrag;
      markDrag = null;
      markSave(before);
      return;
    }
    if (!drag) return;
    const { key: k, before } = drag;
    drag = null;
    dispatch("previewEnd");
    save(k, before);
  }

  // Speichern, wenn sich etwas geändert hat
  function save(k, before) {
    const curve = lineOf(k).curve;
    if (JSON.stringify(curve) !== before) dispatch("change", { key: k, curve });
  }

  // Tastatur: ↑/↓ Stufe, ←/→ Lage der Mitte (eine Position)
  function onKey(e, k, point) {
    if (disabled) return;
    const ln = lineOf(k);
    const before = JSON.stringify(ln.curve);
    const c = { ...ln.curve };
    if (e.key === "ArrowUp") c[point] = clamp(c[point] + 1, 0, 7);
    else if (e.key === "ArrowDown") c[point] = clamp(c[point] - 1, 0, 7);
    else if (point === "mid" && e.key === "ArrowRight") c.midPos = clamp(c.midPos + 1, 0, MID_POSITIONS - 1);
    else if (point === "mid" && e.key === "ArrowLeft") c.midPos = clamp(c.midPos - 1, 0, MID_POSITIONS - 1);
    else return;
    e.preventDefault();
    ln.curve = c;
    lines = lines;
    save(k, before);
  }

  // Punkte einer Kurve
  const points = (c) => [
    { point: "start", x: xOf(0), y: yOf(c.start) },
    { point: "mid", x: xOf(posPct(c.midPos)), y: yOf(c.mid) },
    { point: "end", x: xOf(100), y: yOf(c.end) },
  ];
</script>

<div class="curve" class:disabled>
  <svg bind:this={svg} viewBox="0 0 {W} {H}" role="group"
    on:pointermove={move} on:pointerup={up} on:pointercancel={up}>
    <!-- Raster: eine Linie je Stufe, Beschriftung links (0 = aus) -->
    {#each LEVELS as l}
      <line class="grid" x1={X0} x2={X1} y1={yOf(l)} y2={yOf(l)} />
      <text class="axis" x="0" y={yOf(l) + 5} text-anchor="start">{l}</text>
    {/each}
    <!-- die 8 möglichen Lagen der Mitte als feine senkrechte Linien -->
    {#each POSITIONS as pos}
      <line class="grid mid-guide" x1={xOf(posPct(pos))} x2={xOf(posPct(pos))} y1={Y0} y2={Y1} />
    {/each}
    <!-- Zeitleiste: kleine Striche an der Stufe 0, Beschriftung direkt darunter (erste links-, letzte rechtsbündig);
         vor den Markern gezeichnet, damit diese sie überdecken -->
    {#each ticks as m, i}
      <line class="grid" x1={xOf((m * 100) / ticks[ticks.length - 1])} x2={xOf((m * 100) / ticks[ticks.length - 1])}
        y1={Y1} y2={Y1 + 5} />
      <text class="axis" x={i === 0 ? X0 : i === ticks.length - 1 ? W : xOf((m * 100) / ticks[ticks.length - 1])}
        y={YT} text-anchor={i === 0 ? "start" : i === ticks.length - 1 ? "end" : "middle"}>
        {timeLabel(m, i === ticks.length - 1, ticks[ticks.length - 1])}
      </text>
    {/each}

    <!-- Marker (z. B. Aufsteh-Ansagen): gestrichelte Linie über das Diagramm, Griff mit Nummer am unteren Rand -->
    {#if marks}
      {#each marks.values as v, i}
        <line class="mark-line" x1={xOf(v)} x2={xOf(v)} y1={Y0} y2={YM} stroke={marks.color} />
      {/each}
      {#each marks.values as v, i}
        <g class="handle mark" class:active={markDrag && markDrag.i === i}
          role="slider" tabindex={disabled ? -1 : 0}
          aria-label="{marks.label} {i + 1}" aria-valuemin="0" aria-valuemax="100" aria-valuenow={v}
          on:pointerdown={(e) => markDown(e, i)} on:keydown={(e) => markKey(e, i)}>
          <circle class="hit" cx={xOf(v)} cy={YM} r="16" />
          <circle class="dot" cx={xOf(v)} cy={YM} r="10" fill={marks.color} />
          <text class="mark-num" x={xOf(v)} y={YM + 5} text-anchor="middle">{i + 1}</text>
        </g>
      {/each}
    {/if}

    <!-- Testlauf: wo er gerade steht; per transform verschoben, damit sie zwischen den Abfragen weich gleitet -->
    {#if progress !== null}
      <line class="now-line" x1="0" x2="0" y1={Y0 - 4} y2={Y1}
        style="transform: translateX({xOf(progress * 100)}px)" />
    {/if}

    {#each lines as ln (ln.key)}
      <polyline class="line" stroke={ln.color} points={points(ln.curve).map((p) => `${p.x},${p.y}`).join(" ")} />
      {#each points(ln.curve) as p (p.point)}
        <!-- großer unsichtbarer Greifbereich (Finger), sichtbarer Punkt darin -->
        <g class="handle" class:active={drag && drag.key === ln.key && drag.point === p.point}
          role="slider" tabindex={disabled ? -1 : 0}
          aria-label="{ln.label} – {$t('set.curve.' + p.point)}"
          aria-valuemin="0" aria-valuemax="7" aria-valuenow={ln.curve[p.point]}
          on:pointerdown={(e) => down(e, ln.key, p.point)}
          on:keydown={(e) => onKey(e, ln.key, p.point)}>
          <circle class="hit" cx={p.x} cy={p.y} r="16" />
          <circle class="dot" cx={p.x} cy={p.y} r={p.point === "mid" ? 7 : 6} fill={ln.color} />
        </g>
      {/each}
    {/each}
  </svg>

  <!-- Legende: Farbe und Name je Linie -->
  <div class="legend">
    {#each lines as ln (ln.key)}
      <span class="item"><span class="swatch" style="background:{ln.color}"></span>{ln.label}</span>
    {/each}
    {#if marks}
      <span class="item"><span class="swatch dotted" style="background:{marks.color}"></span>{marks.label}</span>
    {/if}
  </div>
</div>

<style>
  .curve {
    margin-top: 0.25rem;
  }
  .curve.disabled {
    opacity: 0.5;
    pointer-events: none;
  }
  svg {
    width: 100%;
    display: block;
    overflow: visible; /* Punkte am Rand nicht abschneiden */
    touch-action: none; /* Ziehen statt Scrollen */
    user-select: none;
  }
  .grid {
    stroke: var(--pico-muted-border-color);
    stroke-width: 1;
  }
  .mid-guide {
    stroke-dasharray: 2 4;
    opacity: 0.6;
  }
  .axis {
    fill: var(--pico-muted-color);
    font-size: 15px;
  }
  .line {
    fill: none;
    stroke-width: 2.5;
    stroke-linejoin: round;
  }
  .handle {
    cursor: grab;
    outline: none;
  }
  .handle.active {
    cursor: grabbing;
  }
  .hit {
    fill: transparent;
  }
  .dot {
    stroke: var(--pico-background-color);
    stroke-width: 2;
  }
  .handle:focus-visible .dot,
  .handle.active .dot {
    stroke: var(--pico-color);
  }
  .legend {
    display: flex;
    flex-wrap: wrap;
    gap: 0.25rem 1rem;
    margin-top: 0;
    font-size: 0.9em;
  }
  .item {
    display: inline-flex;
    align-items: center;
    gap: 0.4rem;
  }
  .swatch {
    width: 0.9rem;
    height: 0.25rem;
    border-radius: 2px;
  }
  .swatch.dotted {
    width: 0.7rem;
    height: 0.7rem;
    border-radius: 50%;
  }
  .mark-line {
    stroke-width: 1.5;
    stroke-dasharray: 4 4;
    opacity: 0.7;
  }
  /* Zeitlinie des Testlaufs: kräftig, in Textfarbe; gleitet über die Abfragezeit (1 s) weiter */
  .now-line {
    stroke: var(--pico-color);
    stroke-width: 2;
    opacity: 0.8;
    transition: transform 1s linear;
    pointer-events: none;
  }
  .mark-num {
    fill: #fff;
    font-size: 13px;
    font-weight: 600;
    pointer-events: none;
  }
</style>
