// Testlauf von Wecker bzw. Gute Nacht (1 min, Einstellungen → Wecker / Schlafen): ein gemeinsamer Stand für beide
// Knöpfe (TestRunButton.svelte), damit der andere Knopf während eines Laufs gesperrt ist.
// POST /test_run {"mode": "alarm" | "goodnight" | "stop"}, Stand über GET /test_run → {mode, leftMs, totalMs}; solange ein
// Lauf läuft, jede Sekunde neu (so sieht die Oberfläche auch ein Ende über den Knopf der Lampe).
// Firmware: src/lamp_state.cpp (startTestRun), src/route_handlers.cpp (handleTestRun).
import { writable, get } from "svelte/store";
import { getJson, postJson } from "../lib/api.js";

const POLL_MS = 1000; // Abfrage-Abstand während eines Laufs (= Gleitzeit der Zeitlinie, LevelCurve.svelte)

// lagMs: Laufzeit der letzten Abfrage — so alt ist leftMs schon, wenn es ankommt
export const testRun = writable({ mode: "none", leftMs: 0, totalMs: 60000, lagMs: 0, busy: false });

// Fortschritt des Laufs `mode` als Anteil 0–1 (für die Zeitlinie im Diagramm), null wenn er nicht läuft.
// Vorausgerechnet auf den Zeitpunkt der nächsten Abfrage: Die Linie gleitet in POLL_MS dorthin und steht so immer
// auf der aktuellen Zeit (sonst liefe sie um Abfrage-Abstand + Laufzeit hinterher).
export function testRunProgress(s, mode) {
  if (s.mode !== mode || !s.totalMs) return null;
  const elapsed = s.totalMs - s.leftMs + s.lagMs + POLL_MS;
  return Math.min(1, Math.max(0, elapsed / s.totalMs));
}

let timer = null;

// Stand von der Lampe holen; solange ein Lauf läuft, jede Sekunde wieder
export async function pollTestRun() {
  clearTimeout(timer);
  try {
    const t0 = performance.now();
    const r = await getJson("/test_run");
    const lagMs = Math.min(1000, (performance.now() - t0) / 2); // halbe Laufzeit: Antwort ist ungefähr so alt
    testRun.update((s) => ({ ...s, mode: r.mode || "none", leftMs: r.leftMs || 0, totalMs: r.totalMs || s.totalMs, lagMs }));
  } catch {
    // Verbindung kurz weg: weiter versuchen, solange ein Lauf angezeigt wird
  }
  if (get(testRun).mode !== "none") timer = setTimeout(pollTestRun, POLL_MS);
}

// Lauf starten ("alarm" | "goodnight") oder beenden ("stop"); wirft bei Fehler
export async function sendTestRun(mode) {
  testRun.update((s) => ({ ...s, busy: true }));
  try {
    await postJson("/test_run", { mode });
    testRun.update((s) => ({ ...s, mode: mode === "stop" ? "none" : mode, leftMs: mode === "stop" ? 0 : s.totalMs, busy: false }));
    clearTimeout(timer);
    timer = setTimeout(pollTestRun, 400); // die Lampe übernimmt den Auftrag in loop()
  } catch (e) {
    testRun.update((s) => ({ ...s, busy: false }));
    throw e;
  }
}

// Abfragen beenden (Seite verlassen)
export function stopPollingTestRun() {
  clearTimeout(timer);
}
