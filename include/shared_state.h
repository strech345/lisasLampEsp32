#ifndef SHARED_STATE_H
#define SHARED_STATE_H
// Schnappschüsse des globalen Zustands für den Webserver-Task.
// loop() ändert Licht, Weckzeiten, SystemSettings und den WLAN-/Uhr-Status; die HTTP-Handler laufen im async_tcp-Task.
// Läsen die Handler die Strukturen direkt, könnten sie einen halb geschriebenen Stand erwischen (z. B. eine
// SSID ohne Endnull mitten im memcpy). Deshalb veröffentlicht loop() nach jeder Änderung eine Kopie unter
// einem Mutex, und die Handler lesen nur diese Kopien (read…Snapshot()).

#include <Arduino.h>
#include "types.h"
#include "clock_sync.h"
#include "wifi_controller.h" // NetInfo

// Status für /get_status und /get_system_info (alle 250 ms aus loop() aktualisiert)
struct StatusSnapshot {
    WiFiTestTracker tracker; // Kopie des WLAN-/NTP-Trackers
    bool staActive;          // Heimnetz gerade an (Verbindung oder Aufbau)
    bool lastSyncOk;         // letzter Abgleich-Versuch erfolgreich
    long nextSyncInMs;       // Restzeit bis zum nächsten Abgleich; 0 = läuft gerade, -1 = kein Heimnetz
    time_t ntpAt, rdsAt, tsfAt, clientAt; // letzte Abgleiche je Quelle (Unix-Sekunden, 0 = noch nie)
    ClockState clock;        // Bezug der Uhr, seit wann, geschätzte Abweichung
    long rdsNextInS;         // nächster RDS-Versuch (siehe rdsNextAttemptInS)
    NetInfo net;             // Kanal/Adresse von Hotspot und Heimnetz (aktuell oder zuletzt bekannt)
    uint8_t testRun;         // laufender Testlauf (TestRun, lamp_state.h), 0 = keiner
    uint32_t testRunLeftMs;  // dessen Restzeit
};

// Merkt sich die Quellen (globaler Zustand aus main.cpp) und veröffentlicht sofort den ersten Stand.
// In setup() vor dem Start des Webservers aufrufen.
void initSharedState(const LightConfig* light, const AlarmConfig* alarms, const SystemSettings* settings,
                     const WiFiTestTracker* tracker);

// Aus loop() aufrufen (am Ende eines Durchlaufs): veröffentlicht Config und Einstellungen, sobald sie sich
// geändert haben, den Status alle 250 ms
void sharedStateLoop();

// Sofort veröffentlichen (z. B. direkt nach dem Übernehmen eines Web-Auftrags), nur aus loop()
void publishSharedStateNow();

// Kopien für den Webserver-Task (aus jedem Task erlaubt)
LightConfig readLightSnapshot();
AlarmConfig readAlarmSnapshot();
// Wie readLightSnapshot() bzw. readAlarmSnapshot(), aber als Rohkopie (memcpy, auch die Füllbytes) — für memcmp
void copyLightSnapshot(LightConfig& out);
void copyAlarmSnapshot(AlarmConfig& out);
SystemSettings readSystemSettingsSnapshot();
StatusSnapshot readStatusSnapshot();

#endif // SHARED_STATE_H
