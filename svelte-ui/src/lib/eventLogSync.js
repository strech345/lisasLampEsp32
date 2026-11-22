// Abgleich des Ereignisprotokolls mit der Lampe (GET /get_event_log) — reine Logik ohne Svelte, damit sie
// mit `node --test` geprüft werden kann (eventLogSync.test.js). EventLog.svelte hält den Zustand und ruft
// logUrl() für die nächste Anfrage und applyLogResponse() für jede Antwort auf.
//
// Vertrag der Lampe (src/event_log.cpp, include/event_log.h):
//   Antwort {next, lastSeq, entries:[{seq, ago, ev, gap?}]}, neueste zuerst; lastSeq = Nummer des neuesten
//   Eintrags, next = lastSeq + 1. Mit ?since=<n> nur Einträge mit seq > n.
// Darum fragt die Oberfläche mit since = lastSeq nach — mit since = next fehlte jeder neue Eintrag, bis die
// Anzeige komplett neu geladen wurde.

export const MAX_EVENTS = 200; // wie der Ringpuffer der Lampe

// Ausgangszustand: entries null = noch nichts geladen; lastSeq = neuester bekannter Eintrag (0 = keiner)
export function initialLogState() {
  return { entries: null, lastSeq: 0 };
}

// URL der nächsten Anfrage: erst alles, danach nur das Neue seit dem neuesten bekannten Eintrag
export function logUrl(state) {
  return state.lastSeq > 0 && state.entries ? `/get_event_log?since=${state.lastSeq}` : "/get_event_log";
}

// Verarbeitet eine Antwort. fetchedAt = Browser-Zeit (ms) des Abrufs; daraus wird je Eintrag der Zeitpunkt
// "at" berechnet (ago = Minuten vor dem Abruf, null bleibt null).
// Rückgabe { state, reload }: reload = true heißt, die Lampe hat neu nummeriert (lastSeq kleiner als bekannt,
// z. B. nach Verlust des Protokolls) → mit initialLogState() komplett neu laden; state ist dann unverändert.
export function applyLogResponse(state, d, fetchedAt) {
  const newLast = d.lastSeq || 0;
  const incremental = state.lastSeq > 0 && state.entries !== null;
  if (incremental && newLast < state.lastSeq) return { state, reload: true };
  const list = (d.entries || [])
    // Doppelte vermeiden (z. B. zwei Abrufe mit demselben since kurz hintereinander)
    .filter((e) => !incremental || e.seq > state.lastSeq)
    .map((e) => ({ ...e, at: e.ago === null || e.ago === undefined ? null : fetchedAt - e.ago * 60000 }));
  const entries = incremental ? [...list, ...state.entries].slice(0, MAX_EVENTS) : list;
  return { state: { entries, lastSeq: newLast }, reload: false };
}
