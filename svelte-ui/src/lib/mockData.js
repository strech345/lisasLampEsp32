// Testdaten für den Mock-Modus der Weboberfläche (nur Dev-Server: http://localhost:5173/?mock=true).
// Stellt Konfiguration, Systemeinstellungen und eine nachgebaute fetch-Funktion für alle API-Aufrufe bereit.

export const mockConfig = {
  sets: [
    { colorMode: 1, animationMode: 0, color: { r: 255, g: 255, b: 255 } },
    { colorMode: 2, animationMode: 1, sound: 1, color: { r: 255, g: 255, b: 255 } },
    { colorMode: 4, animationMode: 2, color: { r: 255, g: 255, b: 255 } },
    { colorMode: 3, animationMode: 0, color: { r: 120, g: 80, b: 200 } },
  ],
  activeSet: 1,
  alarms: [
    { day: 1, hour: 7, minute: 30, active: true },
    { day: 2, hour: 8, minute: 0, active: true },
    { day: 5, hour: 6, minute: 45, active: false },
    { day: 0, hour: 9, minute: 15, active: true, once: true, date: "2026-12-24" },
    { day: 0, hour: 6, minute: 0, active: true, once: true, date: "2026-01-02" },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
    { day: 0, hour: 0, minute: 0, active: false },
  ],
};

export const mockSystemSettings = {
  internalSSID: "Liza_Lamp_Mock",
  internalPW: "******",
  externalSSID: "Home_WiFi_Mock",
  externalPW: "******",
  externalSSID2: "",
  externalPW2: "",
  warningsEnabled: true,
  deepSleepEnabled: true,
  tsfFallbackEnabled: true,
  rdsClockEnabled: false,
  rtcCrystalEnabled: false,
  ledCount: 4,
  speakerOn: true,
  speaker4Ohm: true,
  speakerPower: 3,
  volume: 3,
  voiceBoost: 6,
  alarmCurve: { start: 2, mid: 4, end: 5, midPos: 2 },
  goodNightCurve: { start: 3, mid: 2, end: 0, midPos: 3 },
  alarmLightCurve: { start: 1, mid: 7, end: 7, midPos: 5 },
  getupPct: [25, 50, 75],
  getupEnabled: true,
  getupSayTime: true,
  goodNightLightCurve: { start: 7, mid: 4, end: 0, midPos: 3 },
  alarmDuration: 30,
  goodNightDuration: 30,
  alarmScene: { colorMode: 2, animationMode: 0, sound: 4, color: { r: 255, g: 255, b: 255 } },
  goodNightScene: { colorMode: 4, animationMode: 2, sound: 2, color: { r: 255, g: 255, b: 255 } },
  animationSpeed: 200,
  lampName: "Liza",
  celebrations: [{ month: 1, day: 1 }, { month: 8, day: 8 }, { month: 9, day: 2 }, { month: 12, day: 24 }],
  statusLedEnabled: true,
  serialLogEnabled: true,
  eventLogEnabled: true,
  logToUsb: false,
  apTimeoutMin: 10,
  homeWithHotspot: false,
  syncIntervalMin: 300,
  syncRetryMin: 300,
  ntpServer: "pool.ntp.org",
  rdsIntervalMin: 1440,
  staRetries: 3,
  txPower: 34,
  apBandwidth: 40,
  staBandwidth: 0,
};

// Mock-Modus per URL-Parameter ?mock=true – nur im Dev-Server (npm run dev). Im Produktions-Build ist
// import.meta.env.DEV fest false: Aufrufer prüfen es selbst, damit Vite die Mock-Daten ganz weglässt.
export const isMockEnabled = () => {
  if (import.meta.env.DEV && typeof window !== "undefined") {
    const params = new URLSearchParams(window.location.search);
    return params.get("mock") === "true";
  }
  return false;
};

// Mock fetch function
// Anmeldung im Heimnetz nachstellen: ?mock=true&home=1 → Seite läuft „über das Heimnetz“; mit &login=1 verlangt
// der Mock zusätzlich ein Token (Passwort "geheim123"), sonst antwortet er mit 401 wie die Lampe
const mockParam = (name) =>
  typeof window !== "undefined" && new URLSearchParams(window.location.search).get(name) === "1";
const MOCK_TOKEN = "mocktoken0123456789abcdef01234567";

let mockTestRun = null; // laufender Testlauf im Mock: { mode, at }

export const mockFetch = (url, options) => {
  console.log("🎭 Mock API call:", url, options);
  const headers = (options && options.headers) || {};

  return new Promise((resolve) => {
    setTimeout(() => {
      if (url.includes("/login")) {
        const { password } = JSON.parse((options && options.body) || "{}");
        if (password === "geheim123") {
          resolve({ ok: true, status: 200, json: () => Promise.resolve({ status: "ok", token: MOCK_TOKEN }) });
        } else {
          resolve({ ok: false, status: 401, text: () => Promise.resolve('{"status":"error","message":"Passwort falsch."}') });
        }
      } else if (mockParam("login") && headers["X-Lamp-Token"] !== MOCK_TOKEN) {
        resolve({ ok: false, status: 401, text: () => Promise.resolve('{"status":"auth","message":"Anmeldung nötig."}') });
      } else if (url.includes("/get_net_info")) {
        resolve({ ok: true, json: () => Promise.resolve({
          via: mockParam("home") ? "home" : "hotspot", loginRequired: true,
          ap: { on: true, ip: "4.3.2.1", ch: 6, bw: 40, bwDefault: 20 },
          sta: { on: true, connected: true, ip: "192.168.178.42", ch: 6, bw: 20, bwDefault: 40,
                 home: new URLSearchParams(window.location.search).get("homeState") || "connected", reason: 15 },
        }) });
      } else if (url.includes("/get_config")) {
        resolve({
          ok: true,
          json: () => Promise.resolve(mockConfig),
        });
      } else if (url.includes("/get_system_config")) {
        resolve({
          ok: true,
          json: () => Promise.resolve(mockSystemSettings),
        });
      } else if (url.includes("/get_wifi_scan")) {
        resolve({ ok: true, json: () => Promise.resolve({ status: "done", networks: [
          { ssid: "Home_WiFi_Mock", rssi: -52, secure: true },
          { ssid: "Nachbar", rssi: -71, secure: true },
          { ssid: "Cafe offen", rssi: -84, secure: false },
        ] }) });
      } else if (url.includes("/get_tsf_fallback")) {
        resolve({ ok: true, json: () => Promise.resolve({ enabled: true, storedAps: 16, lastSnapshotMs: 3600000,
          lastCalcResult: "success", lastCalcAps: 5, lastCalcDeviationMs: 4, lastCalcMaxDevMs: 12,
          reachS: 7776000, reachAps: 7, nis: 95,
          storedNtpAps: 12, storedDriftAps: 9, lastCalcGen: 0,
          aps: [{ id: "3a:4f:c1", gen: 0, ch: 1, up: 13140000, drift: 12437, sd: 48 },
                { id: "9e:02:7b", gen: 0, ch: 6, up: 1045000, drift: -8150, sd: 310 },
                { id: "51:aa:10", gen: 1, ch: 1, up: 34600, drift: 3000, sd: 1200 },
                { id: "c4:e9:84", gen: 0, ch: 11, up: 2700 }] }) });
      } else if (url.includes("/get_wifi_tune")) {
        resolve({ ok: true, json: () => Promise.resolve({ status: "done", result: "done", step: 28, total: 28, runs: 2,
          phone: true,
          ch: 6,
          combos: [{ tx: 2, bw: 20, ok: 1, tries: 1, ms: 2315, rssi: -53, reason: 0, loss: 0, ping: 4, best: false },
                   { tx: 2, bw: 40, ok: 1, tries: 1, ms: 1075, rssi: -53, reason: 0, loss: 0, ping: 3, best: false, apOk: 1, apTries: 1, apLoss: 0, apPing: 3, apKbps: 138 },
                   { tx: 11, bw: 20, ok: 1, tries: 1, ms: 1062, rssi: -51, reason: 0, loss: 0, ping: 4, best: false },
                   { tx: 11, bw: 40, ok: 1, tries: 1, ms: 1066, rssi: -53, reason: 0, loss: 0, ping: 3, best: true, apOk: 1, apTries: 1, apLoss: 0, apPing: 2, apKbps: 143 },
                   { tx: 17, bw: 20, ok: 1, tries: 1, ms: 1120, rssi: -51, reason: 0, loss: 10, ping: 8, best: false },
                   { tx: 17, bw: 40, ok: 1, tries: 1, ms: 1199, rssi: -55, reason: 0, loss: 10, ping: 7, best: false, apOk: 1, apTries: 1, apLoss: 10, apPing: 7, apKbps: 55 },
                   { tx: 19, bw: 20, ok: 0, tries: 1, ms: 0, rssi: 0, reason: 2, loss: -1, ping: 0, best: false },
                   { tx: 19, bw: 40, ok: 0, tries: 1, ms: 0, rssi: 0, reason: 202, loss: -1, ping: 0, best: false, apOk: 0, apTries: 1, apLoss: 100, apPing: 0, apKbps: 0 }] }) });
      } else if (url.includes("/get_wifi_test")) {
        resolve({ ok: true, json: () => Promise.resolve({ status: "done", result: "wrong_password", slot: 1 }) });
      } else if (url.includes("/test_run")) {
        // Testlauf wie /test_run der Lampe: 60 s, Stand über GET
        if (options && options.method === "POST") {
          const { mode } = JSON.parse(options.body || "{}");
          mockTestRun = mode === "stop" ? null : { mode, at: Date.now() };
          resolve({ ok: true, text: () => Promise.resolve('{"status":"ok"}') });
        } else {
          const left = mockTestRun ? 60000 - (Date.now() - mockTestRun.at) : 0;
          if (left <= 0) mockTestRun = null;
          resolve({ ok: true, json: () => Promise.resolve({ mode: mockTestRun ? mockTestRun.mode : "none", leftMs: Math.max(left, 0), totalMs: 60000 }) });
        }
      } else if (url.includes("/set_config") && options && options.method === "POST") {
        // Teil-Update wie die Lampe: nur gesendete Felder übernehmen (ohne brightnessMode)
        const { brightnessMode, ...patch } = JSON.parse(options.body || "{}");
        Object.assign(mockConfig, JSON.parse(JSON.stringify(patch)));
        resolve({ ok: true, text: () => Promise.resolve('{"status":"success"}') });
      } else if (options && options.method === "POST") {
        resolve({
          ok: true,
          text: () => Promise.resolve("Mock save successful"),
        });
      } else if (url.includes("/get_speech")) {
        // Inhaltsverzeichnis des Ansage-Pakets wie GET /get_speech der Lampe
        resolve({ ok: true, json: () => Promise.resolve({
          total: 262144, used: 68898, valid: true, busy: false, error: "ok",
          known: [{ id: "aufstehen", parts: 1 }, { id: "aufstehen2", parts: 1 }, { id: "aufstehen3", parts: 1 }, { id: "nacht", parts: 1 }, { id: "uhrzeit", parts: 91 }],
          ids: [
            { id: "aufstehen", parts: 1, clips: [{ n: 1, ms: 920, bytes: 1762 }, { n: 2, ms: 1220, bytes: 2163 }] },
            { id: "uhrzeit", parts: 91, clips: [{ n: 1, ms: 32760, bytes: 62972 }] },
          ],
        }) });
      } else if (url.includes("/get_speaker")) {
        // Lautsprecher-Zustand wie GET /get_speaker der Lampe
        resolve({ ok: true, json: () => Promise.resolve({ on: mockSystemSettings.speakerOn, playing: false, sound: 0, underruns: 0 }) });
      } else if (url.includes("/ping")) {
        resolve({ ok: true, text: () => Promise.resolve("pong") });
      } else if (url.includes("/get_status")) {
        resolve({ ok: true, json: () => Promise.resolve({ clockSynced: true, staConfigValid: false, staActive: false, lastSyncOk: true, everSynced: true, nextSyncInMs: 17880000, timeSinceLastSucceededTestMs: 120000, systemTime: Math.floor(Date.now() / 1000) }) });
      } else if (url.includes("/get_system_info")) {
        // Leicht schwankende Zufallswerte für den Systemmonitor
        const r = (a, b) => a + Math.random() * (b - a);
        resolve({ ok: true, json: () => Promise.resolve({
          fresh: true, uptimeMs: Math.floor(performance.now()) + 90061000, cpuLoad: r(5, 35), cpuMhz: 160,
          heapTotal: 320000, heapFree: Math.floor(r(150000, 190000)), heapMinFree: 120000, heapMaxAlloc: 110000,
          fsTotal: 1441792, fsUsed: Math.floor(r(400000, 420000)),
          sketchSize: 1100000, sketchFree: 900000, flashSize: 4194304,
          // Speicher wie auf der Lampe (partitions.csv)
          mem: {
            ram: { iram: 78000, static: 41000, rtcUsed: 1400, rtcTotal: 8192 },
            flash: [
              { n: "bootloader", k: "boot", off: 0, size: 32768, used: 20800 },
              { n: "partitions", k: "ptable", off: 32768, size: 4096, used: 256 },
              { n: "nvs", k: "nvs", off: 36864, size: 20480, used: 212, cap: 504, unit: "e" },
              { n: "otadata", k: "otadata", off: 57344, size: 8192, used: 32 },
              { n: "app0", k: "app", off: 65536, size: 1835008, used: 1100000, run: true },
              { n: "app1", k: "app", off: 1900544, size: 1835008, used: 1650000 },
              { n: "audio", k: "audio", off: 3735552, size: 262144, used: 231000 },
              { n: "spiffs", k: "fs", off: 3997696, size: 131072, used: 118000 },
              { n: "coredump", k: "coredump", off: 4128768, size: 65536, used: 0 },
            ],
          },
          rssi: Math.floor(r(-70, -55)),
          apClients: [
            { ip: "192.168.4.2", rssi: Math.floor(r(-60, -50)), you: true },
            { ip: "192.168.4.3", rssi: Math.floor(r(-78, -68)), you: false },
          ], tempC: r(38, 44), resetReason: "poweron",
          rtcSrc: "xtal", rtcNomHz: 32768, rtcHz: r(32767.8, 32768.4),
          lastCrash: "task_wdt: task async_tcp pc 0x40384f58 ra 0x40384f48 cause 0",
          audioSound: 1,
          audioUnderruns: 0,
          clock: { now: Math.floor(Date.now() / 1000), ntpAt: Math.floor(Date.now() / 1000) - 1260, rdsAt: 0,
            tsfAt: Math.floor(Date.now() / 1000) - 7400, lastSyncOk: true, staActive: false, nextSyncInMs: 17880000,
            ref: "ntp", refAt: Math.floor(Date.now() / 1000) - 1260, refGen: 0, errMs: 75, rdsNextInS: -2 },
        }) });
      } else if (url.includes("/get_event_log")) {
        // Format: ago = Minuten vor jetzt oder null, ev = Typnummer (include/event_types.h), gap = Zeitlücke davor;
        // ?since=<seq> liefert wie die Lampe nur Einträge mit seq > since
        const since = Number(new URL(url, "http://mock").searchParams.get("since") || 0);
        resolve({ ok: true, json: () => Promise.resolve({ next: 6, lastSeq: 5, entries: [
          { seq: 5, ago: 0, ev: 132 },
          { seq: 4, ago: 3, ev: 98 },
          { seq: 3, ago: 75, ev: 91, gap: true },
          { seq: 2, ago: 1500, ev: 3 },
          { seq: 1, ago: null, ev: 1 },
        ].filter((e) => e.seq > since) }) });
      } else if (/\/(play_sound|play_speech|speaker_test)/.test(url)) {
        resolve({ ok: true, json: () => Promise.resolve({ status: "ok" }) }); // Abspielen: nur „ok“
      } else if (url.includes("/search_rtc_crystal")) {
        resolve({ ok: true, json: () => Promise.resolve({ status: "ok" }) });
      } else if (/\/get_(tsf_fallback|rds_clock|rtc_crystal)/.test(url)) {
        resolve({ ok: true, json: () => Promise.resolve({ enabled: false, present: false, available: false }) });
      } else {
        resolve({
          ok: false,
          status: 404,
          statusText: "Mock endpoint not found",
        });
      }
    }, 200); // Simulate network delay
  });
};
