#ifndef CLOCK_SYNC_H
#define CLOCK_SYNC_H
// Zeitpunkte der letzten Uhr-Abgleiche je Quelle (für den Systemmonitor).
// Absolut: NTP (Internet) und RDS (UKW-Radio) liefern die echte Uhrzeit.
// Relativ: TSF rechnet die Uhrzeit aus den Beacon-Zählern bekannter WLANs hoch.
// Die Zeitpunkte liegen im RTC_NOINIT-Speicher: Sie überstehen Deep Sleep, Neustart, Watchdog und Absturz
// (die Systemzeit läuft dabei weiter), nicht aber einen Stromausfall.

#include <Arduino.h>
#include <ArduinoJson.h>

enum ClockSyncSource : uint8_t { CLOCK_SYNC_NTP = 0, CLOCK_SYNC_RDS = 1, CLOCK_SYNC_TSF = 2 };

// In setup() direkt nach initClock(): nach dem Einschalten (oder wenn die Uhr zurückgesprungen ist) alle
// Zeitpunkte und den Fehlerzähler auf 0 setzen, sonst die Werte der vorigen Laufzeit übernehmen
void initClockSync();

// Gescheiterte Abgleiche seit dem Einschalten, solange noch keine Quelle die Uhr gestellt hat
// (Backoff in nextSyncIntervalMs); ein erfolgreicher Abgleich setzt den Zähler zurück
uint8_t clockSyncFailsSincePowerOn();
void noteClockSyncFailed();

// Direkt nach settimeofday() aufrufen: merkt sich die (neue) Uhrzeit als Zeitpunkt des Abgleichs
void noteClockSync(ClockSyncSource source);
// Zeitpunkt (Unix-Sekunden) des letzten Abgleichs dieser Quelle; 0 = seit dem Einschalten noch nie
time_t lastClockSyncAt(ClockSyncSource source);
// true, wenn seit dem Einschalten mindestens eine Quelle die Uhr gestellt hat. false = die Uhrzeit stammt
// nur aus dem NVS (Stand vor dem Stromausfall) oder ist unbekannt → Zeitabgleich bald wiederholen.
bool clockSyncedSincePowerOn();

// Füllt das "clock"-Objekt für /get_system_info: now, ntpAt, rdsAt, tsfAt (Unix-Sekunden, 0 = noch nie),
// lastSyncOk, staActive, nextSyncInMs (0 = läuft gerade, -1 = kein Heimnetz)
void fillClockSyncJson(JsonObject obj);

#endif // CLOCK_SYNC_H
