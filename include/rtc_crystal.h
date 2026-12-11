#ifndef RTC_CRYSTAL_H
#define RTC_CRYSTAL_H
// RTC-Quarz-Extension: schaltet beim Boot auf einen externen 32.768-kHz-Uhrenquarz um
// (GPIO0 = XTAL_32K_P, GPIO1 = XTAL_32K_N). Prüft via Kalibrierungsmessung ob der
// Quarz tatsächlich schwingt und fällt sicher auf den internen RC-Oszillator zurück.

#include "types.h"
#include <Arduino.h>

// Initialisiert beim Boot: nur wenn enabled, Quarz prüfen und bei Erfolg zur Taktquelle machen; Ergebnis in
// SystemSettings.rtcCrystalAvailable. Deaktiviert → keine Suche. fromDeepSleep: war er beim vorigen Start
// nicht da, wird nach dem Aufwachen nicht erneut gesucht (erst wieder beim Einschalten).
void initRtcCrystal(SystemSettings* settings, bool fromDeepSleep);

// Fordert die Suche nach dem Quarz an (Webserver-Task, Knopf „Quarz suchen“); läuft danach in rtcCrystalLoop().
// false, wenn der Quarz schon Taktquelle ist.
bool requestRtcCrystalSearch();

// Aus loop() aufrufen: führt eine angeforderte Suche nicht blockierend aus (bis zu 2 s, alle 50 ms eine kurze Messung)
void rtcCrystalLoop();

// Liefert true, wenn der externe Quarz erkannt wurde und als RTC-Takt aktiv ist
bool isRtcCrystalActive();

// Liefert Status-JSON für das Frontend: enabled, available, freqHz, searching
String getRtcCrystalStatusJson();

#endif // RTC_CRYSTAL_H
