<!-- Event-Log-Anzeige: lädt /get_event_log alle 10 s und zeigt die Ereignisse als Tabelle. Die Lampe liefert je
     Eintrag nur die Typnummer (ev), das Alter in Minuten vor dem Abruf (ago, null = unbekannt) und gap
     (Zeitlücke davor). Beim Abruf wird daraus der Zeitpunkt "at" (Browser-Zeit in ms) gemerkt; angezeigt wird
     die Zeit relativ zu jetzt ("vor 5 min"), alle 30 s neu berechnet. Tooltip: absolute Uhrzeit.
     Der Text kommt aus den Sprachdateien (Schlüssel "ev.<nummer>"). Nach dem ersten Laden werden nur neue
     Einträge geholt und vorne angefügt; die Abgleich-Logik (since, Zusammenführen, Neuladen) steht getestet
     in lib/eventLogSync.js. -->
<script>
  import { onMount, onDestroy } from "svelte";
  import { getJson } from "../lib/api.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t, lang } from "../lib/i18n.js";
  import { get } from "svelte/store";
  import { sseConnected, LOG_EVENT } from "../lib/events.js";
  import { initialLogState, logUrl, applyLogResponse } from "../lib/eventLogSync.js";

  let logState = initialLogState(); // { entries (neuester zuerst, null = nichts geladen), lastSeq }
  $: entries = logState.entries;
  let loading = false;
  let error = null;
  let refreshInterval = null;
  let tickInterval = null;
  let nowMs = Date.now(); // wird alle 30 s erneuert, damit die relative Zeit mitläuft

  // Lädt das Event-Log vom Gerät; background = automatisches Nachladen (zählt nicht als Bedienung)
  async function loadLog(background = false) {
    loading = true;
    const hadError = error !== null;
    error = null;
    try {
      const d = await getJson(logUrl(logState), { background });
      const fetchedAt = Date.now();
      const r = applyLogResponse(logState, d, fetchedAt);
      // Lampe hat neu nummeriert → komplett neu laden
      if (r.reload) {
        logState = initialLogState();
        loading = false;
        return loadLog(background);
      }
      logState = r.state;
      nowMs = fetchedAt; // Bezug „jetzt“ = Zeitpunkt des Abrufs (sonst wirkt alles eine Minute jünger)
    } catch (e) {
      error = $t("log.loadFailed", { msg: e.message });
      // Meldung nur beim ersten Fehler, nicht alle 10 s erneut
      if (!hadError) messageStore.show("error", error);
    } finally {
      loading = false;
      if (logEventPending) {
        logEventPending = false;
        loadLog(true);
      }
    }
  }

  // Text eines Eintrags: Übersetzung zu "ev.<nummer>", sonst der Platzhalter "Ereignis <nummer>"
  function eventText(ev) {
    const key = "ev." + ev;
    const text = $t(key);
    return text === key ? $t("log.unknownEvent", { n: ev }) : text;
  }

  // Relative Zeit eines Eintrags, kompakt: "-3 min", "-1:05 h", "-2 T 3 h" (Englisch "-2 d 3 h");
  // at = Zeitpunkt in ms, null → "?". Nimmt now als Parameter, damit Svelte die Anzeige bei jeder Änderung
  // von nowMs neu berechnet.
  function formatAgo(at, now) {
    if (at === null || at === undefined) return "?";
    const min = Math.max(0, Math.floor((now - at) / 60000));
    if (min < 60) return $t("log.relMin", { m: min });
    if (min < 1440) return $t("log.relHour", { h: Math.floor(min / 60), m: String(min % 60).padStart(2, "0") });
    return $t("log.relDay", { d: Math.floor(min / 1440), h: Math.floor((min % 1440) / 60) });
  }

  // Zeitstempel (nach der Uhr des Browsers): Deutsch TT.MM. HH:MM, Englisch MM/TT HH:MM; null → "?"
  function formatAbsolute(at) {
    if (at === null || at === undefined) return "?";
    const d = new Date(at);
    const pad = (n) => String(n).padStart(2, "0");
    const time = `${pad(d.getHours())}:${pad(d.getMinutes())}`;
    return $lang === "en"
      ? `${pad(d.getMonth() + 1)}/${pad(d.getDate())} ${time}`
      : `${pad(d.getDate())}.${pad(d.getMonth() + 1)}. ${time}`;
  }

  onMount(() => {
    loadLog();
    tickInterval = setInterval(() => (nowMs = Date.now()), 30000);
    // Mit Push-Verbindung meldet die Lampe neue Einträge selbst (LOG_EVENT); Polling nur ohne sie
    refreshInterval = setInterval(() => {
      if (!get(sseConnected)) loadLog(true);
    }, 10000);
    window.addEventListener(LOG_EVENT, onLogEvent);
  });

  onDestroy(() => {
    if (refreshInterval) clearInterval(refreshInterval);
    if (tickInterval) clearInterval(tickInterval);
    window.removeEventListener(LOG_EVENT, onLogEvent);
  });

  // Push-Nachricht: neue Einträge → nur das Neue nachladen; läuft gerade ein Abruf, danach noch einmal
  let logEventPending = false;
  function onLogEvent() {
    if (loading) logEventPending = true;
    else loadLog(true);
  }
</script>

<div class="event-log">
  <div class="log-header">
    <button class="btn-blue refresh-btn" type="button" on:click={() => loadLog()} disabled={loading}
      aria-label={$t("log.refresh")} title={$t("log.refresh")}>
      <svg class:spin={loading} viewBox="0 0 24 24" width="22" height="22" fill="none"
        stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
        <path d="M21 12a9 9 0 1 1-2.64-6.36" />
        <polyline points="21 3 21 9 15 9" />
      </svg>
    </button>
  </div>

  {#if error}
    <p class="log-error">{error}</p>
  {:else if !entries}
    <p class="log-empty">{$t("log.loading")}</p>
  {:else if entries.length === 0}
    <p class="log-empty">{$t("log.empty")}</p>
  {:else}
    <div class="log-table-wrap">
      <table class="log-table">
        <thead>
          <tr>
            <th>{$t("log.colTime")}</th>
            <th>{$t("log.colAge")}</th>
            <th>{$t("log.colEvent")}</th>
          </tr>
        </thead>
        <tbody>
          {#each entries as event (event.seq)}
            <tr>
              <td class="col-time">{formatAbsolute(event.at)}</td>
              <td class="col-age">{formatAgo(event.at, nowMs)}</td>
              <td class="col-msg">{eventText(event.ev)}</td>
            </tr>
            <!-- gap = Zeitlücke VOR diesem Eintrag, also in der Anzeige (neueste zuerst) darunter -->
            {#if event.gap}
              <tr class="gap-row">
                <td colspan="3">{$t("log.gap")}</td>
              </tr>
            {/if}
          {/each}
        </tbody>
      </table>
    </div>
  {/if}
</div>

<style>
  .event-log {
    margin-top: 0.5rem;
  }

  .log-header {
    display: flex;
    align-items: center;
    justify-content: flex-end;
    margin-bottom: 0.5rem;
  }

  .refresh-btn {
    width: 2.5rem;
    height: 2.5rem;
    padding: 0 !important;
    display: flex;
    align-items: center;
    justify-content: center;
  }

  .refresh-btn svg {
    display: block;
  }

  .spin {
    animation: spin 0.8s linear infinite;
  }

  @keyframes spin {
    to {
      transform: rotate(360deg);
    }
  }

  .log-table-wrap {
    overflow-x: auto; /* vertikal scrollt die Section im Dialog */
    border: 1px solid var(--pico-table-border-color, #e0e0e0);
    border-radius: 4px;
  }

  .log-table {
    width: 100%;
    font-size: 0.75rem;
    border-collapse: collapse;
    margin: 0;
  }

  .log-table th {
    position: sticky;
    top: 0;
    background: var(--pico-background-color, #fff);
    z-index: 1;
    padding: 0.3rem 0.5rem;
    text-align: left;
    border-bottom: 1px solid var(--pico-table-border-color, #e0e0e0);
    font-size: 0.7rem;
    text-transform: uppercase;
    letter-spacing: 0.05em;
    color: var(--pico-muted-color, #888);
  }

  .log-table td {
    padding: 0.25rem 0.5rem;
    border-bottom: 1px solid var(--pico-table-border-color, #f0f0f0);
    vertical-align: top;
  }

  .log-table tr:last-child td {
    border-bottom: none;
  }

  /* Zeitstempel und Alter: schmal, eine Zeile, gleich breite Ziffern */
  .col-time,
  .col-age {
    white-space: nowrap;
    width: 1%;
    color: var(--pico-muted-color, #888);
    font-variant-numeric: tabular-nums;
  }

  .col-age {
    text-align: right;
  }

  .col-msg {
    word-break: break-word;
  }

  /* Trennlinie bei Zeitlücke: Abstand zum älteren Eintrag unbekannt */
  .gap-row td {
    text-align: center;
    font-style: italic;
    color: var(--pico-muted-color, #888);
    border-top: 1px dashed var(--pico-muted-color, #888);
    padding: 0.2rem 0.5rem;
  }

  .log-error {
    color: #ef4444;
    font-size: 0.8rem;
  }

  .log-empty {
    font-size: 0.8rem;
    color: var(--pico-muted-color, #888);
  }
</style>
