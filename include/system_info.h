#ifndef SYSTEM_INFO_H
#define SYSTEM_INFO_H
// Live-Systemdaten (Uptime, CPU-Last, Heap, Dateisystem, Flash, Speicherbelegung je RAM-Art und Flash-Partition, WLAN-Signal, Hotspot-Geräte, Temperatur, Reset-Grund,
// Systemzeit und Uhr-Abgleiche als Objekt "clock", siehe clock_sync.h)
// als JSON für den Endpunkt /get_system_info.

#include <Arduino.h>
#include "event_types.h"

// Liefert die Systemdaten als JSON-String (Feldnamen siehe doc/architektur.md).
// Der CPU-Wert ist der Mittelwert seit dem vorigen Aufruf (erster Aufruf: seit Start), -1 wenn nicht messbar.
// "fresh" = false, wenn die Treiberwerte veraltet sind (erste Abfrage nach einer Pause).
// "rtcSrc" (xtal|rc), "rtcNomHz", "rtcHz": Quelle, Nenn- und gemessene Frequenz des RTC-Takts.
// "mem": RAM-Arten (IRAM-Code, statische Variablen, RTC-RAM) und jede Flash-Partition inkl. Bootloader und
// Partitionstabelle mit Größe und Belegung (doc/architektur.md → /get_system_info).
// "apClients" listet die Geräte am Hotspot (IP, RSSI, "you" = IP gleich requesterIp; keine MAC-Adressen).
// requesterIp: IP des Anfragenden (zum Markieren des eigenen Geräts); 0.0.0.0 wenn unbekannt.
String getSystemInfoJson(IPAddress requesterIp);

// Aus loop() aufrufen: liest, solange /get_system_info in den letzten 15 s abgefragt wurde, alle 2 s die Werte, die Treiberaufrufe brauchen (WLAN-Signal, Hotspot-Geräte,
// Temperatur, gemessener RTC-Takt), in einen Zwischenspeicher. getSystemInfoJson() (Webserver-Task) liest nur diesen.
void systemInfoLoop();

// Build-Version der Firmware aus git (z. B. "f77f2bd-dirty"; scripts/version.py)
const char* firmwareVersion();

// Grund des letzten Neustarts als Text (poweron|software|panic|int_wdt|task_wdt|wdt|brownout|deepsleep|ext|unknown)
const char* resetReasonName();

// Dasselbe als Ereignistyp (Ev::RESET_*) für das Ereignisprotokoll
Ev resetReasonEvent();

#endif // SYSTEM_INFO_H
