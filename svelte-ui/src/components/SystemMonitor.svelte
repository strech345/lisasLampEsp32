<!-- Systemmonitor (System-Gruppe u. a. mit live gemessenem RTC-Takt): fragt /get_system_info alle 5 s ab (die Lampe
     misst nur, solange abgefragt wird; eine veraltete erste Antwort mit fresh=false wird verworfen), zeichnet CPU-Last, RAM und WLAN-Signal zum Router als SVG-Liniendiagramm
     und zeigt darunter die Kennzahlen der letzten Abfrage in Gruppen: Uhr (Systemzeit zum Abfragezeitpunkt, Bezug der
     Uhrzeit mit geschätzter Abweichung, letzte und nächste NTP-/RDS-Abgleiche),
     WLAN, RAM (gesamt, Heap mit Höchststand, IRAM-Code, feste Variablen, RTC-RAM), Flash (Chip gesamt und jede
     Partition inkl. Bootloader und Partitionstabelle; je Zeile Zahl und Balken), System. Der Verlauf liegt im systemInfoStore. -->
<script>
  import { onMount, onDestroy } from "svelte";
  import { getJson } from "../lib/api.js";
  import { t, lang, localeFor } from "../lib/i18n.js";
  import { systemInfoHistory, addSystemInfoPoint, MAX_POINTS } from "../stores/systemInfoStore.js";
  import { UI_VERSION } from "../stores/systemStore.js";
  import { clockRefText, clockErrText } from "../lib/clockText.js";

  const INTERVAL_MS = 5000;
  // Diagramm-Geometrie im viewBox-Koordinatensystem (skaliert per width:100%)
  const W = 320, H = 150, PL = 28, PR = 6, PT = 6, PB = 18;

  let info = null; // letzte Antwort des Geräts
  let offline = false; // true, wenn die letzte Abfrage fehlschlug
  let busy = false; // verhindert überlappende Anfragen
  let timer = null;

  // Signalqualität in Prozent aus dBm: -100 dBm = 0 %, -50 dBm = 100 % (begrenzt auf 0..100)
  const rssiToPct = (rssi) => Math.min(100, Math.max(0, 2 * (rssi + 100)));

  // Holt einmal die Systemdaten und hängt einen Messpunkt an den Verlauf an
  async function poll() {
    if (busy) return; // läuft noch eine Anfrage: überspringen
    busy = true;
    try {
      const d = await getJson("/get_system_info", { background: true }); // Polling zählt nicht als Bedienung
      // Die Lampe misst nur, solange abgefragt wird: die erste Antwort nach einer Pause hat veraltete
      // Treiberwerte (fresh=false) → verwerfen und gleich noch einmal fragen (Messung läuft dann schon)
      if (d.fresh === false) {
        offline = false;
        setTimeout(poll, 600);
        return;
      }
      info = d;
      offline = false;
      // Eigenes Gerät am Hotspot (you=true); fehlt es, ist man über den Router verbunden
      const me = (d.apClients || []).find((c) => c.you);
      addSystemInfoPoint({
        t: Date.now(),
        cpu: d.cpuLoad, // -1 = noch nicht messbar (Lücke im Diagramm)
        heapUsedPct: d.heapTotal > 0 ? (100 * (d.heapTotal - d.heapFree)) / d.heapTotal : 0,
        heapFree: d.heapFree,
        rssi: d.rssi,
        wifiPct: d.rssi === 0 ? -1 : rssiToPct(d.rssi), // -1 = nicht verbunden (Lücke im Diagramm)
        clientPct: me ? rssiToPct(me.rssi) : -1, // eigenes Gerät → Hotspot; -1 = nicht am Hotspot (Lücke)
        tempC: d.tempC,
      });
    } catch (e) {
      offline = true; // still: letzte Werte bleiben, nur Hinweis
    } finally {
      busy = false;
    }
  }

  onMount(() => {
    poll(); // sofort beim Öffnen
    timer = setInterval(poll, INTERVAL_MS);
  });
  onDestroy(() => {
    if (timer) clearInterval(timer);
  });

  // --- Uhr-Gruppe ---
  // Gerätezeit zum Zeitpunkt der letzten Abfrage (ms); läuft bewusst nicht weiter. null ohne Antwort
  $: deviceNowMs = info && info.clock && info.clock.now ? info.clock.now * 1000 : null;

  // Datum + Uhrzeit in der Sprache der Oberfläche
  const fmtDateTime = (ms, _l) =>
    new Date(ms).toLocaleString(localeFor($lang), { day: "2-digit", month: "2-digit", year: "numeric", hour: "2-digit", minute: "2-digit", second: "2-digit" });
  const fmtShort = (ms, _l) =>
    new Date(ms).toLocaleString(localeFor($lang), { day: "2-digit", month: "2-digit", hour: "2-digit", minute: "2-digit" });

  // Abstand in der Vergangenheit als "vor …" (gegen die Gerätezeit gerechnet, nicht die Handyzeit)
  function ago(ms, _t) {
    const s = Math.max(0, Math.floor(ms / 1000));
    if (s < 60) return $t("set.sysmon.agoSec", { n: s });
    const m = Math.floor(s / 60);
    if (m < 60) return $t("set.sysmon.agoMin", { n: m });
    if (m < 1440) return $t("set.sysmon.agoHour", { h: Math.floor(m / 60), m: m % 60 });
    return $t("set.sysmon.agoDay", { d: Math.floor(m / 1440) });
  }

  // Zeitpunkt eines Abgleichs (Unix-Sekunden, 0 = nie) als "TT.MM. hh:mm · vor …"
  function syncText(atSec, nowMs, _t) {
    if (!atSec) return $t("set.sysmon.never");
    const atMs = atSec * 1000;
    return `${fmtShort(atMs, $lang)} · ${ago((nowMs ?? atMs) - atMs, $t)}`;
  }

  $: clk = info && info.clock;

  // Restzeit in Minuten als "in … min" / "in … h … min"
  function inText(min, _t) {
    return min < 60 ? $t("set.sysmon.inMin", { n: min }) : $t("set.sysmon.inHour", { h: Math.floor(min / 60), m: min % 60 });
  }

  // Nächster NTP-Abgleich: -1 = kein Heimnetz, 0 = läuft gerade, sonst Restzeit
  function nextText(ms, _t) {
    if (ms === -1) return $t("set.sysmon.noHomeWifi");
    if (ms === 0) return $t("set.sysmon.running");
    return inText(Math.ceil(ms / 60000), $t);
  }

  // Nächster RDS-Versuch (s): -1 = ruht, solange NTP/Heimnetz geht, 0 = läuft gerade, sonst Restzeit
  function rdsNextText(s, _t) {
    if (s === -1) return $t("set.sysmon.rdsResting");
    if (s === 0) return $t("set.sysmon.running");
    return inText(Math.ceil(s / 60), $t);
  }

  // Linien: Schlüssel im Messpunkt, i18n-Label, CSS-Farbvariable
  const series = [
    { key: "cpu", label: "set.sysmon.cpu", color: "var(--sm-cpu)" },
    { key: "heapUsedPct", label: "set.sysmon.ram", color: "var(--sm-ram)" },
    { key: "wifiPct", label: "set.sysmon.wifiRouter", color: "var(--sm-wifi)" },
    { key: "clientPct", label: "set.sysmon.wifiClient", color: "var(--sm-client)" },
  ];

  $: hist = $systemInfoHistory;
  $: tFirst = hist.length ? hist[0].t : Date.now();
  // Zeitspanne in ms; mindestens 1 min, damit wenige Punkte nicht die ganze Breite füllen
  $: span = Math.max(60000, (hist.length ? hist[hist.length - 1].t : Date.now()) - tFirst);
  $: spanMin = Math.round(span / 60000);

  // Rechnet Zeit und Prozent in viewBox-Koordinaten um
  const px = (tt) => PL + ((tt - tFirst) / span) * (W - PL - PR);
  const py = (v) => PT + (1 - Math.min(100, Math.max(0, v)) / 100) * (H - PT - PB);

  // Abstand, ab dem zwei Punkte nicht verbunden werden (Rubrik war zu / Verbindung weg)
  const GAP_MS = INTERVAL_MS * 3;

  // Baut den Pfad einer Reihe; ungültige Werte (<0) und Zeitlücken beenden das Segment
  function pathFor(list, key, _span) {
    let d = "";
    let pen = false; // true = nächster Punkt wird mit Linie verbunden
    let prevT = 0; // Zeitstempel des vorigen Punkts
    for (const p of list) {
      const v = p[key];
      if (p.t - prevT > GAP_MS) pen = false; // Lücke im Verlauf: neu ansetzen
      prevT = p.t;
      if (v == null || v < 0) { pen = false; continue; }
      d += `${pen ? "L" : "M"}${px(p.t).toFixed(1)},${py(v).toFixed(1)}`;
      pen = true;
    }
    return d;
  }

  $: paths = series.map((s) => pathFor(hist, s.key, span + tFirst));
  $: last = hist.length ? hist[hist.length - 1] : null;

  // --- Speicher-Gruppen ---
  // Prozent (0..100) aus belegt/gesamt; 0 ohne Gesamtgröße
  const share = (used, total) => (total > 0 ? Math.min(100, Math.max(0, (100 * used) / total)) : 0);

  // Bytes lesbar: unter 1 KB in Byte, unter 10 KB mit einer Nachkommastelle, sonst ganze KB
  function fmtBytes(b) {
    const loc = localeFor($lang);
    if (b < 1024) return `${b} B`;
    if (b < 10240) return (b / 1024).toLocaleString(loc, { maximumFractionDigits: 1 }) + " KB";
    return Math.round(b / 1024).toLocaleString(loc) + " KB";
  }
  // "belegt / gesamt (p %)"
  const usedText = (used, total) => `${fmtBytes(used)} / ${fmtBytes(total)} (${Math.round(share(used, total))} %)`;

  // Farbe des Balkens nach Füllstand: ab 85 % Warnung, ab 95 % kritisch
  const barLevel = (pct) => (pct >= 95 ? "sm-crit" : pct >= 85 ? "sm-warn" : "");

  // RAM-Zeilen: gesamt (Code + feste Variablen + Heap), darunter eingerückt dessen Teile Heap (mit Höchststand),
  // IRAM-Code und feste Variablen; dann das RTC-RAM (eigener Speicher, nicht in „gesamt“).
  // Ältere Firmware ohne "mem": nur der Heap.
  function ramRows(i, _t) {
    const heapUsed = i.heapTotal - i.heapFree;
    const peak = i.heapTotal - i.heapMinFree; // Höchststand seit dem Start
    const heap = {
      label: $t("set.sysmon.heap"),
      text: usedText(heapUsed, i.heapTotal),
      pct: share(heapUsed, i.heapTotal),
      mark: share(peak, i.heapTotal),
      note: $t("set.sysmon.heapNote", { peak: fmtBytes(peak), block: fmtBytes(i.heapMaxAlloc) }),
    };
    const m = i.mem && i.mem.ram;
    if (!m) return [heap];
    const total = m.iram + m.static + i.heapTotal; // für Programme nutzbarer RAM
    const part = (key, v) => ({ sub: true, label: $t(key), text: $t("set.sysmon.ofRam", { v: fmtBytes(v), p: Math.round(share(v, total)) }), pct: share(v, total) });
    return [
      { label: $t("set.sysmon.ramTotal"), text: usedText(m.iram + m.static + heapUsed, total), pct: share(m.iram + m.static + heapUsed, total) },
      { ...heap, sub: true },
      part("set.sysmon.iram", m.iram),
      part("set.sysmon.staticRam", m.static),
      { label: $t("set.sysmon.rtcRam"), text: usedText(m.rtcUsed, m.rtcTotal), pct: share(m.rtcUsed, m.rtcTotal) },
    ];
  }

  // Bezeichnung einer Partition nach ihrer Art (k); run = Firmware-Platz, von dem die Lampe läuft
  function partLabel(p, _t) {
    if (p.k === "app") return $t(p.run ? "set.sysmon.part.appRun" : "set.sysmon.part.appOther");
    return $t("set.sysmon.part." + p.k);
  }

  // Flash-Zeilen: Chip gesamt (Summe der belegten Bytes), darunter jede Partition in Flash-Reihenfolge.
  // NVS zählt Einträge (je 32 Byte); für die Summe werden sie in Bytes umgerechnet.
  // Ältere Firmware ohne "mem": Dateisystem und Firmware aus den Einzelwerten.
  function flashRows(i, _t) {
    const parts = (i.mem && i.mem.flash) || [
      { n: "app", k: "app", run: true, size: i.sketchSize + i.sketchFree, used: i.sketchSize },
      { n: "spiffs", k: "fs", size: i.fsTotal, used: i.fsUsed },
    ];
    const bytes = (p) => (p.unit === "e" ? p.used * 32 : p.used);
    const sum = parts.reduce((a, p) => a + bytes(p), 0);
    const rows = [{ label: $t("set.sysmon.flashTotal"), text: usedText(sum, i.flashSize), pct: share(sum, i.flashSize) }];
    for (const p of parts) {
      const entries = p.unit === "e";
      rows.push({
        sub: true,
        label: partLabel(p, $t),
        name: p.n,
        pct: entries ? share(p.used, p.cap) : share(p.used, p.size),
        text: entries
          ? $t("set.sysmon.entries", { u: p.used, c: p.cap, p: Math.round(share(p.used, p.cap)), size: fmtBytes(p.size) })
          : usedText(p.used, p.size),
      });
    }
    return rows;
  }

  // Laufzeit als "d h min"
  function fmtUptime(ms) {
    const m = Math.floor(ms / 60000);
    const d = Math.floor(m / 1440), h = Math.floor((m % 1440) / 60);
    return (d ? `${d}d ` : "") + `${h}h ${m % 60}min`;
  }

  // Neustartgrund: bekannte Werte übersetzen, unbekannte roh anzeigen
  const knownReasons = ["poweron", "software", "panic", "int_wdt", "task_wdt", "wdt", "deepsleep", "brownout", "sdio", "ext", "usb", "unknown"];
  function reasonText(r, _t) {
    return knownReasons.includes(r) ? $t("set.sysmon.reason." + r) : r;
  }

  // RTC-Takt als "32-kHz-Quarz · 32.768,1 Hz (+3 ppm)" bzw. "RC-Oszillator · 136,2 kHz (+0,4 %)".
  // Abweichung gegen die Nennfrequenz; gemessen am 40-MHz-Hauptquarz (selbst ±10 ppm).
  function rtcText(i, _t) {
    if (!i.rtcSrc) return "?"; // ältere Firmware
    const loc = localeFor($lang);
    const xtal = i.rtcSrc === "xtal";
    const name = $t(xtal ? "set.sysmon.rtcXtal" : "set.sysmon.rtcRc");
    if (!i.rtcHz) return `${name} · ${$t("set.sysmon.rtcNoMeas")}`;
    const dev = i.rtcNomHz ? (i.rtcHz - i.rtcNomHz) / i.rtcNomHz : 0;
    const sign = dev >= 0 ? "+" : "−";
    const freq = xtal
      ? i.rtcHz.toLocaleString(loc, { minimumFractionDigits: 1, maximumFractionDigits: 1 }) + " Hz"
      : (i.rtcHz / 1000).toLocaleString(loc, { minimumFractionDigits: 1, maximumFractionDigits: 1 }) + " kHz";
    const devText = xtal
      ? `${sign}${Math.round(Math.abs(dev) * 1e6)} ppm`
      : `${sign}${(Math.abs(dev) * 100).toLocaleString(loc, { maximumFractionDigits: 1 })} %`;
    return `${name} · ${freq} (${devText})`;
  }

  // Wert für Legende (Prozent oder Strich)
  const pct = (v) => (v == null || v < 0 ? "–" : Math.round(v) + " %");
</script>

<div class="sysmon">
  {#if offline}
    <small class="hint sm-offline">{$t("set.sysmon.offline")}</small>
  {/if}

  <div class="sm-legend">
    {#each series as s}
      <span class="sm-leg"><i style="background:{s.color}"></i>{$t(s.label)} <b>{last ? pct(last[s.key]) : "–"}</b></span>
    {/each}
  </div>

  <svg viewBox="0 0 {W} {H}" width="100%" role="img" aria-label={$t("set.sysmon.chart")}>
    {#each [0, 25, 50, 75, 100] as g}
      <line x1={PL} x2={W - PR} y1={py(g)} y2={py(g)} class="sm-grid" />
      <text x={PL - 4} y={py(g) + 3} class="sm-axis" text-anchor="end">{g}</text>
    {/each}
    {#each series as s, i}
      <path d={paths[i]} fill="none" stroke={s.color} stroke-width="1.6" stroke-linejoin="round" />
    {/each}
    <text x={PL} y={H - 4} class="sm-axis">{$t("set.sysmon.axisPast", { min: spanMin })}</text>
    <text x={W - PR} y={H - 4} class="sm-axis" text-anchor="end">{$t("set.sysmon.axisNow")}</text>
  </svg>

  {#if info}
    {#if clk}
      <h4 class="sm-group">{$t("set.sysmon.grpClock")}</h4>
      <dl class="sm-list">
        <dt>{$t("set.sysmon.systemTime")}</dt><dd>{deviceNowMs ? fmtDateTime(deviceNowMs, $lang) : "–"}</dd>
        <!-- Worauf sich die Uhrzeit stützt, seit wann, und wie weit sie seitdem höchstens danebenliegt -->
        <dt>{$t("set.sysmon.ref")}</dt><dd>{clockRefText(clk, $t)}</dd>
        {#if clk.refAt}
          <dt>{$t("set.sysmon.refSince")}</dt><dd>{syncText(clk.refAt, deviceNowMs, $t)}</dd>
        {/if}
        <dt>{$t("set.sysmon.err")}</dt><dd>{clockErrText(clk.errMs, $t, localeFor($lang))}</dd>
        <!-- NTP: letzter Erfolg, Ergebnis des letzten Versuchs, nächster Versuch -->
        <dt>{$t("set.sysmon.lastNtp")}</dt><dd>{syncText(clk.ntpAt, deviceNowMs, $t)}</dd>
        {#if clk.nextSyncInMs !== -1}
          <dt>{$t("set.sysmon.lastAttempt")}</dt>
          <dd class={clk.lastSyncOk ? "sm-ok" : "sm-bad"}>{clk.lastSyncOk ? $t("set.sysmon.ok") : $t("set.sysmon.failed")}</dd>
        {/if}
        <dt>{$t("set.sysmon.nextSync")}</dt><dd>{nextText(clk.nextSyncInMs, $t)}</dd>
        <!-- RDS nur mit eingeschaltetem Modul (rdsNextInS -2 = aus/kein Modul) oder früherem RDS-Abgleich -->
        {#if clk.rdsNextInS !== -2 || clk.rdsAt}
          <dt>{$t("set.sysmon.lastRds")}</dt><dd>{syncText(clk.rdsAt, deviceNowMs, $t)}</dd>
          {#if clk.rdsNextInS !== -2}
            <dt>{$t("set.sysmon.nextRds")}</dt><dd>{rdsNextText(clk.rdsNextInS, $t)}</dd>
          {/if}
        {/if}
      </dl>
    {/if}

    <h4 class="sm-group">{$t("set.sysmon.grpWifi")}</h4>
    <dl class="sm-list">
      {#if clk}
        <dt>{$t("set.sysmon.homeWifi")}</dt><dd>{clk.staActive ? $t("set.sysmon.staOn") : $t("set.sysmon.staOff")}</dd>
      {/if}
      <dt>{$t("set.sysmon.wifi")}</dt><dd>{info.rssi === 0 ? $t("set.sysmon.notConnected") : `${info.rssi} dBm (${Math.round(rssiToPct(info.rssi))} %)`}</dd>
      <dt>{$t("set.sysmon.apClients")}</dt>
      <dd>
        {#if !info.apClients || info.apClients.length === 0}
          {$t("set.sysmon.none")}
        {:else}
          {#each info.apClients as c}
            <span class="sm-client" class:sm-you={c.you}>{c.ip || "?"} – {c.rssi} dBm{c.you ? " " + $t("set.sysmon.you") : ""}</span>
          {/each}
        {/if}
      </dd>
    </dl>

    <!-- Speicher: jede Zeile mit Zahl und Balken (Belegung); Markierung im Heap-Balken = Höchststand seit dem Start -->
    <h4 class="sm-group">{$t("set.sysmon.grpRam")}</h4>
    <div class="sm-mem">
      {#each ramRows(info, $t) as r}
        <div class="sm-row" class:sm-sub={r.sub}>
          <span class="sm-lbl">{r.label}</span><span class="sm-num">{r.text}</span>
          <div class="sm-bar" title={r.text}>
            <i class={barLevel(r.pct)} style="width:{r.pct}%"></i>
            {#if r.mark != null}<b style="left:{r.mark}%"></b>{/if}
          </div>
          {#if r.note}<small class="sm-note">{r.note}</small>{/if}
        </div>
      {/each}
    </div>

    <h4 class="sm-group">{$t("set.sysmon.grpFlash")}</h4>
    <div class="sm-mem">
      {#each flashRows(info, $t) as r}
        <div class="sm-row" class:sm-sub={r.sub}>
          <span class="sm-lbl">{r.label}{#if r.name}<small class="mono">{r.name}</small>{/if}</span><span class="sm-num">{r.text}</span>
          <div class="sm-bar" title={r.text}><i class={barLevel(r.pct)} style="width:{r.pct}%"></i></div>
        </div>
      {/each}
    </div>

    <h4 class="sm-group">{$t("set.sysmon.grpSystem")}</h4>
    <dl class="sm-list">
      <dt>{$t("set.sysmon.cpu")}</dt><dd>{info.cpuLoad < 0 ? $t("set.sysmon.notYet") : Math.round(info.cpuLoad) + " %"}</dd>
      <dt>{$t("set.sysmon.cpuMhz")}</dt><dd>{info.cpuMhz ? info.cpuMhz + " MHz" : "?"}</dd>
      <!-- RTC-Takt (zählt im Deep Sleep): Quelle, live gemessene Frequenz und Abweichung vom Nennwert -->
      <dt>{$t("set.sysmon.rtcClk")}</dt><dd>{rtcText(info, $t)}</dd>
      <dt>{$t("set.sysmon.temp")}</dt><dd>{Number(info.tempC).toFixed(1)} °C</dd>
      <dt>{$t("set.sysmon.uptime")}</dt><dd>{fmtUptime(info.uptimeMs)}</dd>
      <dt>{$t("set.sysmon.version")}</dt><dd class="mono">{info.fwVersion || "?"} / {UI_VERSION}</dd>
      <dt>{$t("set.sysmon.reset")}</dt><dd>{reasonText(info.resetReason, $t)}</dd>
      {#if info.audioSound !== undefined}
        <!-- Ton: Klang, der gerade läuft, und Unterläufe seit dem Start (Aussetzer, sollten 0 sein) -->
        <dt>{$t("set.sysmon.audio")}</dt>
        <dd class={info.audioUnderruns > 0 ? "sm-bad" : ""}>
          {$t("sound." + info.audioSound)} · {$t("set.sysmon.audioUnderruns", { n: info.audioUnderruns })}
        </dd>
      {/if}
      {#if info.wifiMsgDropped > 0}
        <!-- Verworfene WLAN-Nachrichten (Queue voll) — sollte nie vorkommen -->
        <dt>{$t("set.sysmon.wifiDropped")}</dt><dd>{info.wifiMsgDropped}</dd>
      {/if}
      {#if info.lastCrash}
        <!-- Zusammenfassung des letzten Core-Dumps (Task, PC, RA, Ursache); bleibt bis zum nächsten Absturz -->
        <dt>{$t("set.sysmon.lastCrash")}</dt><dd class="mono">{info.lastCrash}</dd>
      {/if}
    </dl>
  {/if}
</div>

<style>
  /* Farben: in hellem und dunklem Pico-Theme gut lesbar */
  .sysmon {
    --sm-cpu: #d97706;
    --sm-ram: #2563eb;
    --sm-wifi: #16a34a;
    --sm-client: #9333ea;
  }
  /* Pico folgt ohne data-theme dem System-Theme → hellere Farben nur im dunklen Modus */
  @media (prefers-color-scheme: dark) {
    :global(:root:not([data-theme="light"])) .sysmon {
      --sm-cpu: #fbbf24;
      --sm-ram: #60a5fa;
      --sm-wifi: #4ade80;
      --sm-client: #c084fc;
    }
  }
  :global([data-theme="dark"]) .sysmon {
    --sm-cpu: #fbbf24;
    --sm-ram: #60a5fa;
    --sm-wifi: #4ade80;
    --sm-client: #c084fc;
  }
  .sm-legend { display: flex; flex-wrap: wrap; gap: 0.25rem 1rem; font-size: 0.85rem; margin-bottom: 0.25rem; }
  .sm-leg i { display: inline-block; width: 0.8rem; height: 0.25rem; border-radius: 2px; margin-right: 0.3rem; vertical-align: middle; }
  svg { display: block; max-width: 100%; height: auto; }
  .sm-grid { stroke: currentColor; stroke-opacity: 0.18; stroke-width: 0.6; }
  .sm-axis { fill: currentColor; fill-opacity: 0.65; font-size: 10px; }
  .sm-offline { color: var(--pico-del-color, #c62828); display: block; }
  .sm-list { display: grid; grid-template-columns: 1fr auto; gap: 0.2rem 1rem; margin: 0; font-size: 0.9rem; }
  /* Gruppenüberschrift (Uhr, WLAN, Speicher, System) mit Trennlinie */
  .sm-group {
    font-size: 0.8rem; font-weight: 600; text-transform: uppercase; letter-spacing: 0.04em;
    color: var(--pico-muted-color); margin: 0.9rem 0 0.35rem; padding-bottom: 0.2rem;
    border-bottom: 1px solid var(--pico-muted-border-color, rgba(127, 127, 127, 0.25));
  }
  /* Speicherzeilen: Bezeichnung links, Zahl rechts, Balken darunter über die ganze Breite */
  .sm-mem { display: flex; flex-direction: column; gap: 0.45rem; font-size: 0.9rem; }
  .sm-row { display: grid; grid-template-columns: 1fr auto; gap: 0.1rem 1rem; align-items: baseline; }
  .sm-lbl { color: var(--pico-muted-color); }
  .sm-num { text-align: right; font-variant-numeric: tabular-nums; }
  .sm-note { grid-column: 1 / -1; color: var(--pico-muted-color); font-size: 0.78rem; }
  /* Teile eingerückt unter „RAM gesamt“ bzw. „Flash-Chip gesamt“ */
  .sm-sub { padding-left: 0.75rem; }
  .sm-lbl small.mono { font-family: monospace; font-size: 0.8em; opacity: 0.8; margin-left: 0.4em; }
  .sm-bar {
    grid-column: 1 / -1; position: relative; height: 0.45rem; border-radius: 3px; overflow: hidden;
    background: var(--pico-muted-border-color, rgba(127, 127, 127, 0.25));
  }
  .sm-bar i { display: block; height: 100%; background: var(--sm-ram); border-radius: 3px; }
  .sm-bar i.sm-warn { background: var(--sm-cpu); }
  .sm-bar i.sm-crit { background: var(--pico-del-color, #c62828); }
  /* Höchststand: dünner Strich im Balken */
  .sm-bar b { position: absolute; top: 0; bottom: 0; width: 2px; margin-left: -1px; background: currentColor; opacity: 0.7; }
  .sm-ok { color: #16a34a; }
  .sm-bad { color: var(--pico-del-color, #c62828); }
  .sm-list dt { color: var(--pico-muted-color); margin: 0; }
  .sm-list dd { margin: 0; text-align: right; }
  /* Absturz-Zusammenfassung und Versionen: Festbreitenschrift, lange Werte dürfen umbrechen */
  .sm-list dd.mono { font-family: monospace; font-size: 0.8em; word-break: break-all; }
  /* Ein Hotspot-Gerät pro Zeile; das eigene Gerät fett */
  .sm-client { display: block; overflow-wrap: anywhere; }
  .sm-you { font-weight: 700; }
</style>
