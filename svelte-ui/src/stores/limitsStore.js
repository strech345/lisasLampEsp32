// Grenzwerte der Firmware (Anzahl Wecker/Szenen/LEDs/Party-Tage, Längen, Bereiche).
// Die Lampe liefert sie in /get_config und /get_system_config ("limits", json_utils.cpp: fillLimitsJson);
// die Startwerte gelten nur bis zur ersten Antwort (und im Mock-Modus). So muss bei einer geänderten Grenze
// nur die Firmware angepasst werden.
import { writable } from "svelte/store";

export const limits = writable({
  maxAlarms: 16,
  maxSets: 6,
  soundCount: 9, // Klänge 0 … soundCount − 1 (Namen sound.<nr> im Wörterbuch)
  maxLeds: 16,
  maxCelebrations: 8,
  lampNameMax: 20,
  durationMax: 1440,
  apTimeoutMax: 1440,
  syncMin: 5,
  syncMax: 720,
  rdsMin: 60,
  rdsMax: 1440,
  ntpServerMax: 63,
  staRetriesMax: 10,
  // Sendeleistungen des WLAN-Treibers in 0,25 dBm (Auswahl „Sendeleistung“)
  txLevels: [8, 20, 28, 34, 44, 52, 60, 68, 74, 76, 78, 80, 82, 84],
  ntpServerCount: 3,
  // Standardwerte (nach dem Zurücksetzen), werden bei den Feldern angezeigt
  defaults: {
    ntpServer: "pool.ntp.org",
    syncIntervalMin: 300,
    syncRetryMin: 300,
    staRetries: 3,
    rdsIntervalMin: 1440,
    apTimeoutMin: 10,
    ledCount: 4,
    durationMin: 30,
    animationSpeed: 200, // ms je Durchlauf
    txPower: 34, // 0,25 dBm → 8,5 dBm
    apBandwidth: 40,
    staBandwidth: 0,
    speaker4Ohm: true, // Töne: 4 Ω (sichere Grenze, store.cpp)
    speakerPower: 3,    // Stufe 3 = 1 W
    volume: 3,          // Lautstärke-Stufe 0–7 (Szenen)
    voiceBoost: 6,      // Ansagen: Stufe 0–8 = −12 … +12 dB (4 = gleich laut)
  },
  maxBody: 4096,
});

// Übernimmt die Grenzwerte aus einer Antwort der Lampe (fehlende Felder behalten ihren Wert, auch in defaults)
export function applyLimits(fromDevice) {
  if (fromDevice && typeof fromDevice === "object")
    limits.update((l) => ({ ...l, ...fromDevice, defaults: { ...l.defaults, ...(fromDevice.defaults || {}) } }));
}
