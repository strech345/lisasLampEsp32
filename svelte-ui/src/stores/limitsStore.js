// Grenzwerte der Firmware (Anzahl Wecker/Szenen/LEDs/Party-Tage, Längen, Bereiche).
// Die Lampe liefert sie in /get_config und /get_system_config ("limits", json_utils.cpp: fillLimitsJson);
// die Startwerte gelten nur bis zur ersten Antwort (und im Mock-Modus). So muss bei einer geänderten Grenze
// nur die Firmware angepasst werden.
import { writable } from "svelte/store";

export const limits = writable({
  maxAlarms: 16,
  maxSets: 6,
  maxLeds: 16,
  maxCelebrations: 8,
  lampNameMax: 20,
  durationMax: 1440,
  apTimeoutMax: 1440,
  syncMin: 5,
  syncMax: 720,
  maxBody: 4096,
});

// Übernimmt die Grenzwerte aus einer Antwort der Lampe (fehlende Felder behalten ihren Wert)
export function applyLimits(fromDevice) {
  if (fromDevice && typeof fromDevice === "object") limits.update((l) => ({ ...l, ...fromDevice }));
}
