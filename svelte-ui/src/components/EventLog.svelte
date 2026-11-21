<!-- Event-Log-Anzeige: lädt /get_event_log alle 10 s und zeigt die Ereignisse als Tabelle. Nach dem ersten
     Laden werden nur neue Einträge geholt (?since=<lastSeq>) und vorne angefügt (höchstens MAX_EVENTS). -->
<script>
  import { onMount, onDestroy } from "svelte";
  import { getJson } from "../lib/api.js";
  import { messageStore } from "../stores/messageStore.js";
  import { t, lang } from "../lib/i18n.js";
  import { translateEvent } from "../lib/logTranslations.js";
  import { get } from "svelte/store";
  import { sseConnected, LOG_EVENT } from "../lib/events.js";

  const MAX_EVENTS = 200; // wie der Ringpuffer der Lampe (event_log.cpp)
  let logData = null;
  let lastSeq = 0; // Nummer des neuesten geladenen Eintrags; 0 = noch nichts geladen
  let loading = false;
  let error = null;
  let refreshInterval = null;

  // Lädt das Event-Log vom Gerät; background = automatisches Nachladen (zählt nicht als Bedienung)
  async function loadLog(background = false) {
    loading = true;
    const hadError = error !== null;
    error = null;
    try {
      const url = lastSeq > 0 ? `/get_event_log?since=${lastSeq}` : "/get_event_log";
      const d = await getJson(url, { background });
      const newSeq = d.lastSeq || 0;
      // Lampe neu gestartet (Nummern beginnen wieder bei 1, Laufzeit kleiner) → komplett neu laden
      if (lastSeq > 0 && logData && (newSeq < lastSeq || d.uptimeMs < logData.uptimeMs)) {
        lastSeq = 0;
        logData = null;
        loading = false;
        return loadLog(background);
      }
      const events = lastSeq > 0 && logData ? [...d.events, ...logData.events].slice(0, MAX_EVENTS) : d.events;
      logData = { ...d, events };
      lastSeq = newSeq;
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

  // Format relative time from millisecond delta
  function formatRelative(deltaMs) {
    const s = Math.floor(deltaMs / 1000);
    if (s < 5) return $t("log.justNow");
    if (s < 60) return `${s}s`;
    const m = Math.floor(s / 60);
    if (m < 60) return `${m}min`;
    const h = Math.floor(m / 60);
    if (h < 24) return `${h}h ${m % 60}min`;
    return `${Math.floor(h / 24)}d ${h % 24}h`;
  }

  // Format absolute time from unix timestamp (seconds)
  function formatAbsolute(unixSec) {
    const d = new Date(unixSec * 1000);
    const pad = (n) => String(n).padStart(2, "0");
    const time = `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
    // Deutsch: Tag.Monat. — Englisch: Monat/Tag
    return $lang === "en"
      ? `${pad(d.getMonth() + 1)}/${pad(d.getDate())} ${time}`
      : `${pad(d.getDate())}.${pad(d.getMonth() + 1)}. ${time}`;
  }

  // Get the best absolute time for an event:
  // Prefer event.unixTime if set, otherwise estimate from current unix + uptime diff.
  function eventAbsoluteTime(event) {
    if (!logData) return null;
    if (event.unixTime > 0) {
      return formatAbsolute(event.unixTime);
    }
    // Reconstruct if we now have a known time
    if (logData.unixTime > 0) {
      const diffMs = logData.uptimeMs - event.uptimeMs;
      const estimated = logData.unixTime - Math.floor(diffMs / 1000);
      if (estimated > 1577836800) {
        return "~" + formatAbsolute(estimated);
      }
    }
    return null;
  }

  function eventRelativeTime(event) {
    if (!logData) return "?";
    const delta = logData.uptimeMs - event.uptimeMs;
    return $t("log.ago", { t: formatRelative(delta) });
  }

  onMount(() => {
    loadLog();
    // Mit Push-Verbindung meldet die Lampe neue Einträge selbst (LOG_EVENT); Polling nur ohne sie
    refreshInterval = setInterval(() => {
      if (!get(sseConnected)) loadLog(true);
    }, 10000);
    window.addEventListener(LOG_EVENT, onLogEvent);
  });

  onDestroy(() => {
    if (refreshInterval) clearInterval(refreshInterval);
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
  {:else if !logData}
    <p class="log-empty">{$t("log.loading")}</p>
  {:else if logData.events.length === 0}
    <p class="log-empty">{$t("log.empty")}</p>
  {:else}
    <div class="log-table-wrap">
      <table class="log-table">
        <thead>
          <tr>
            <th>{$t("log.colTime")}</th>
            <th>{$t("log.colAgo")}</th>
            <th>{$t("log.colEvent")}</th>
          </tr>
        </thead>
        <tbody>
          {#each logData.events as event}
            <tr>
              <td class="col-time">
                {#if eventAbsoluteTime(event)}
                  {eventAbsoluteTime(event)}
                {:else}
                  <span class="no-time">–</span>
                {/if}
              </td>
              <td class="col-rel">{eventRelativeTime(event)}</td>
              <td class="col-msg">{$lang === "de" ? translateEvent(event.msg) : event.msg}</td>
            </tr>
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

  .col-time {
    white-space: nowrap;
    color: var(--pico-muted-color, #888);
    min-width: 90px;
  }

  .col-rel {
    white-space: nowrap;
    color: var(--pico-muted-color, #888);
    min-width: 70px;
  }

  .col-msg {
    word-break: break-word;
  }

  .no-time {
    color: var(--pico-muted-color, #aaa);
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
