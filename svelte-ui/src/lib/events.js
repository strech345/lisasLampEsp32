// Push-Nachrichten der Lampe (Server-Sent Events, /events — siehe src/events.cpp).
// Solange die Verbindung steht (sseConnected), entfällt das Polling von aktiver Szene und Ereignisprotokoll;
// bricht sie ab, verbindet der Browser selbst neu und die UI fragt bis dahin wieder per Polling.
// Im Mock-Modus und ohne EventSource-Unterstützung (manche Captive-Portal-Browser) bleibt es beim Polling.
import { writable } from "svelte/store";
import { isMockEnabled } from "./mockData.js";
import { getToken } from "./api.js";
import { configStore } from "../stores/configStore.js";

// true, solange die Push-Verbindung zur Lampe steht
export const sseConnected = writable(false);

// Name des Fensterereignisses bei neuen Protokolleinträgen (EventLog.svelte hört darauf)
export const LOG_EVENT = "lamp-log";

let source = null;

// Liest den JSON-Inhalt einer Nachricht; bei Fehler ein leeres Objekt
function parse(e) {
  try {
    return JSON.parse(e.data);
  } catch {
    return {};
  }
}

// Baut die Push-Verbindung auf (einmal beim Start der App)
export function connectEvents() {
  if (source || isMockEnabled() || typeof EventSource === "undefined") return;
  // Im Heimnetz das Token als Parameter (EventSource kann keine Header setzen, src/auth.cpp)
  const token = getToken();
  source = new EventSource(token ? "/events?token=" + encodeURIComponent(token) : "/events");
  source.onopen = () => sseConnected.set(true);
  source.onerror = () => sseConnected.set(false); // der Browser verbindet selbst neu
  // Szene/Helligkeit/Zustand geändert (z. B. am Drehknopf)
  source.addEventListener("lamp", (e) => configStore.applyRemoteActiveSet(parse(e).activeSet));
  // Konfiguration geändert (anderes Gerät oder eigener POST) → neu laden (wird während eigener POSTs verworfen)
  source.addEventListener("config", () => configStore.load());
  // Neue Protokolleinträge
  source.addEventListener("log", (e) => window.dispatchEvent(new CustomEvent(LOG_EVENT, { detail: parse(e) })));
}

// Baut die Push-Verbindung sofort neu auf, wenn sie nicht steht (Seite wieder sichtbar, Lampe wieder erreichbar).
// Der Browser verbindet zwar selbst neu, aber erst nach seiner Wartezeit — und nach manchen Fehlern gar nicht mehr
// (readyState CLOSED).
export function reconnectEvents() {
  if (!source || source.readyState === EventSource.OPEN) return;
  disconnectEvents();
  connectEvents();
}

// Schließt die Verbindung (z. B. beim Abbau der App)
export function disconnectEvents() {
  if (source) source.close();
  source = null;
  sseConnected.set(false);
}
