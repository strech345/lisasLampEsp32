#ifndef TSF_CLOCK_H
#define TSF_CLOCK_H
// TSF-Uhrzeit-Fallback: liest Beacon-TSF-Timestamps per Promiscuous-Scan
// und schätzt daraus die aktuelle Unix-Zeit ohne NTP-Verbindung.

#include "types.h"
#include <Arduino.h>

// Initialisiert das Modul mit Systemeinstellungen und WiFi-Tracker; lädt gespeicherte TSF-Referenzwerte
void initTsfClock(const SystemSettings* settings, WiFiTestTracker* tracker);
// Muss in loop() aufgerufen werden: steuert Scan-Start, Beacon-Erfassung und Zeitberechnung
void tsfClockLoop();
// Löst nach einer erfolgreichen NTP-Synchronisation einen neuen TSF-Snapshot aus
void onNtpSynced();
// Nach einem gescheiterten NTP-Versuch: Uhrzeit aus den Bezugspunkten berechnen (WLAN muss noch an sein)
void requestTsfFallback();
// true, solange ein Snapshot/Fallback angefordert ist (außer während einer Bediensitzung zurückgestellt) oder die
// Beacon-Erfassung läuft (WLAN dann nicht umschalten)
bool isTsfCaptureBusy();
// Bediensitzung beginnt: laufende Erfassung abbrechen, Aufträge von vorher verwerfen (Kanal des Hotspots bleibt)
void tsfCancelCapture();
// Gibt den aktuellen TSF-Modul-Status als JSON-String zurück
String getTsfStatusJson();
// Sicherung für die Befehlszeile (tsf / tsf load): Bezugspunkte und Zusammenfassung genau wie im Flash
// (count × TsfEntry + TsfCheck) als Base64. Nur aus loop() aufrufen.
String tsfExportBase64();
// Spielt eine Sicherung aus tsfExportBase64() ein (ersetzt Liste und Zusammenfassung, speichert im Flash).
// Gibt "" bei Erfolg zurück, sonst den Fehlertext. Nur aus loop() und nicht während einer Erfassung.
String tsfImportBase64(const String& b64);

#endif // TSF_CLOCK_H
