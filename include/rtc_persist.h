#ifndef RTC_PERSIST_H
#define RTC_PERSIST_H
// Zentrale Gültigkeit der RTC_NOINIT-Daten (Wecker, Feier, Uhr-Abgleich, Ereignisprotokoll).
// Der RTC-Speicher übersteht Deep Sleep, Neustart, Watchdog und Panic, ist nach dem Einschalten aber
// zufällig — und nach einem Firmware-Update kann sich der Aufbau der Strukturen geändert haben.
// Die Kennung ist darum die Firmware selbst (erste 4 Byte der Image-SHA256): Die Daten gelten nur,
// wenn es kein Einschalten war und dieselbe Firmware schon vorher lief.

#include <stdbool.h>

// Muss ganz am Anfang von setup() stehen, vor jedem Modul, das RTC-Daten liest
void rtcPersistInit();

// true, wenn die RTC-Daten aus derselben Firmware stammen und kein Einschalten war
bool rtcDataValid();

// true, wenn die Firmware seit dem letzten Start (ohne Einschalten) eine andere ist
bool rtcFirmwareChanged();

// Erklärt alle RTC-Daten für ungültig: Nach dem nächsten Neustart beginnen Protokoll, Wecker-/Feierstand und
// Uhr-Abgleich wie nach dem Einschalten (vollständiger Werksreset, serial_console.cpp)
void rtcPersistInvalidate();

#endif
