// Kleiner Fetch-Helfer für die Lampen-API: prüft res.ok, liefert verständliche
// Fehlertexte aus der Antwort und nutzt im Mock-Modus (?mock=true) mockFetch.
import { get } from "svelte/store";
import { isMockEnabled, mockFetch } from "./mockData.js";
import { t } from "./i18n.js";

// Fehlerklasse mit HTTP-Status (0 = Netzwerkfehler)
export class ApiError extends Error {
  constructor(message, status = 0) {
    super(message);
    this.name = "ApiError";
    this.status = status;
  }
}

// Führt den Request aus und wirft bei Netzwerk- oder HTTP-Fehlern einen ApiError
async function request(url, options) {
  const fetchFn = isMockEnabled() ? mockFetch : fetch;
  let res;
  try {
    res = await fetchFn(url, options);
  } catch (e) {
    throw new ApiError(get(t)("api.noConn", { msg: e.message }), 0);
  }
  if (!res.ok) {
    let text = "";
    try {
      text = (await res.text()).trim();
      // Firmware antwortet bei Fehlern mit {"status":"error","message":"..."} → nur die Meldung zeigen
      const parsed = JSON.parse(text);
      if (parsed && typeof parsed.message === "string") text = parsed.message;
    } catch {}
    throw new ApiError(text || res.statusText || `HTTP ${res.status}`, res.status);
  }
  return res;
}

// Kennzeichnet automatische Abfragen (Polling): Die Lampe zählt sie nicht als Bedienung, damit eine offene
// Seite die Hotspot-Laufzeit (apTimeoutMin) nicht endlos verlängert (captive_portal.cpp, markActivity)
const BACKGROUND_HEADERS = { "X-Background": "1" };

// GET und Antwort als JSON parsen; background: true = automatische Abfrage (keine Bedienung)
export async function getJson(url, { background = false } = {}) {
  const res = await request(url, background ? { headers: BACKGROUND_HEADERS } : undefined);
  return res.json();
}

// POST mit JSON-Body (Standard "{}"); gibt die Antwort als Text zurück
export async function postJson(url, body = {}) {
  const res = await request(url, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });
  try {
    return await res.text();
  } catch {
    return "";
  }
}

// Prüft ob die Lampe erreichbar ist (GET /ping, max. 5 s); true/false, wirft nie
export async function ping() {
  const controller = new AbortController();
  const timeoutId = setTimeout(() => controller.abort(), 5000);
  try {
    await request("/ping", { signal: controller.signal, headers: BACKGROUND_HEADERS });
    return true;
  } catch {
    return false;
  } finally {
    clearTimeout(timeoutId);
  }
}
