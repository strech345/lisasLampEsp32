// Kleiner Fetch-Helfer für die Lampen-API: prüft res.ok, liefert verständliche
// Fehlertexte aus der Antwort und nutzt im Mock-Modus (?mock=true) mockFetch.
// Anmeldung im Heimnetz (src/auth.cpp): Das Token steht im localStorage dieser Adresse und geht bei jeder
// Anfrage im Header X-Lamp-Token mit. Antwortet die Lampe mit 401, ist needsLogin true (App.svelte zeigt dann
// die Anmeldung). Über den Hotspot und ohne Hotspot-Passwort kommt nie ein 401.
import { get, writable } from "svelte/store";
import { isMockEnabled, mockFetch } from "./mockData.js";
import { t } from "./i18n.js";

const TOKEN_KEY = "lampToken";

// true = die Lampe verlangt eine Anmeldung (401)
export const needsLogin = writable(false);

// Gespeichertes Token oder "" (localStorage kann gesperrt sein, z. B. im privaten Fenster)
export function getToken() {
  try {
    return localStorage.getItem(TOKEN_KEY) || "";
  } catch {
    return "";
  }
}

// Token speichern ("" = löschen)
function setToken(token) {
  try {
    if (token) localStorage.setItem(TOKEN_KEY, token);
    else localStorage.removeItem(TOKEN_KEY);
  } catch {}
}

// Header mit dem Token (leer, wenn keins gespeichert ist) — auch für den Update-Upload (XMLHttpRequest)
export function authHeaders() {
  const token = getToken();
  return token ? { "X-Lamp-Token": token } : {};
}

// Fehlerklasse mit HTTP-Status (0 = Netzwerkfehler)
export class ApiError extends Error {
  constructor(message, status = 0) {
    super(message);
    this.name = "ApiError";
    this.status = status;
  }
}

// Führt den Request aus und wirft bei Netzwerk- oder HTTP-Fehlern einen ApiError
async function request(url, options = {}) {
  const fetchFn = import.meta.env.DEV && isMockEnabled() ? mockFetch : fetch; // DEV: Mock nur im Dev-Server
  const opts = { ...options, headers: { ...(options.headers || {}), ...authHeaders() } };
  let res;
  try {
    res = await fetchFn(url, opts);
  } catch (e) {
    // abgebrochen nach Zeitlimit (postJson, ping): verständliche Meldung statt "signal is aborted …"
    const msg = e.name === "AbortError" ? get(t)("api.timeout") : e.message;
    throw new ApiError(get(t)("api.noConn", { msg }), 0);
  }
  if (res.status === 401) {
    setToken(""); // abgelaufen (Hotspot-Passwort geändert) oder nie angemeldet
    needsLogin.set(true);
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

// Lädt url vollständig (z. B. Testdaten von /wifi_speedtest) und gibt die Anzahl empfangener Bytes zurück (0 bei
// 204 ohne Inhalt); bricht nach timeoutMs ab (wirft dann). Zählt als automatische Abfrage (keine Bedienung), nie aus dem Cache.
export async function downloadBytes(url, timeoutMs) {
  if (isMockEnabled()) {
    await new Promise((r) => setTimeout(r, 200));
    return 32768;
  }
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), timeoutMs);
  try {
    const res = await fetch(url, { headers: { ...BACKGROUND_HEADERS, ...authHeaders() }, cache: "no-store", signal: ctrl.signal });
    if (!res.ok) throw new ApiError(`HTTP ${res.status}`, res.status);
    return (await res.arrayBuffer()).byteLength;
  } finally {
    clearTimeout(timer);
  }
}

// POST mit JSON-Body (Standard "{}"); gibt die Antwort als Text zurück
// Zeitlimit für Aufträge an die Lampe: Sie antwortet in < 1 s. Ohne Limit hinge eine Anfrage bei weggefallenem WLAN
// je nach Gerät bis zu Minuten — ohne Fehlermeldung, die Änderung sähe gespeichert aus.
const POST_TIMEOUT_MS = 10000;

export async function postJson(url, body = {}) {
  const controller = new AbortController();
  const timeoutId = setTimeout(() => controller.abort(), POST_TIMEOUT_MS);
  let res;
  try {
    res = await request(url, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
      signal: controller.signal,
    });
  } finally {
    clearTimeout(timeoutId);
  }
  try {
    return await res.text();
  } catch {
    return "";
  }
}

// Anmeldung im Heimnetz mit dem Hotspot-Passwort; speichert das Token. Wirft ApiError (401 falsch, 429 gesperrt).
export async function login(password) {
  const res = await request("/login", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ password }),
  });
  const data = await res.json();
  setToken(data.token || "");
  needsLogin.set(false);
}

// Abmelden (nur dieses Gerät, nur im Heimnetz): Token vergessen und die Anmeldung zeigen. Andere Geräte bleiben
// angemeldet — das Token gilt für alle, bis das Hotspot-Passwort geändert wird.
export function logout() {
  setToken("");
  needsLogin.set(true);
}

// Prüft ob die Lampe erreichbar ist (GET /ping, max. 5 s); true/false, wirft nie (401 = erreichbar)
export async function ping(timeoutMs = 5000) {
  const controller = new AbortController();
  const timeoutId = setTimeout(() => controller.abort(), timeoutMs);
  try {
    await request("/ping", { signal: controller.signal, headers: BACKGROUND_HEADERS });
    return true;
  } catch (e) {
    return e.status === 401; // erreichbar, nur nicht angemeldet

  } finally {
    clearTimeout(timeoutId);
  }
}
