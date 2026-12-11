// Testlauf von Wecker bzw. Gute Nacht (1 min, Einstellungen → Wecker / Schlafen): ein gemeinsamer Stand für beide
// Knöpfe (TestRunButton.svelte), damit der andere Knopf während eines Laufs gesperrt ist.
// POST /test_run {"mode": "alarm" | "goodnight" | "stop"}, Stand über GET /test_run → {mode, leftMs}; solange ein
// Lauf läuft, jede Sekunde neu (so sieht die Oberfläche auch ein Ende über den Knopf der Lampe).
// Firmware: src/lamp_state.cpp (startTestRun), src/route_handlers.cpp (handleTestRun).
import { writable, get } from "svelte/store";
import { getJson, postJson } from "../lib/api.js";

export const testRun = writable({ mode: "none", leftMs: 0, busy: false });

let timer = null;

// Stand von der Lampe holen; solange ein Lauf läuft, jede Sekunde wieder
export async function pollTestRun() {
  clearTimeout(timer);
  try {
    const r = await getJson("/test_run");
    testRun.update((s) => ({ ...s, mode: r.mode || "none", leftMs: r.leftMs || 0 }));
  } catch {
    // Verbindung kurz weg: weiter versuchen, solange ein Lauf angezeigt wird
  }
  if (get(testRun).mode !== "none") timer = setTimeout(pollTestRun, 1000);
}

// Lauf starten ("alarm" | "goodnight") oder beenden ("stop"); wirft bei Fehler
export async function sendTestRun(mode) {
  testRun.update((s) => ({ ...s, busy: true }));
  try {
    await postJson("/test_run", { mode });
    testRun.set({ mode: mode === "stop" ? "none" : mode, leftMs: mode === "stop" ? 0 : 60000, busy: false });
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
