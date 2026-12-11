#ifndef JSON_UTILS_H
#define JSON_UTILS_H
// JSON-Serialisierung/-Deserialisierung für Licht + Weckzeiten (/get_config, /set_config), SystemSettings und
// WiFiStatus.
// Passwörter werden bei der Ausgabe immer maskiert; beim Einlesen wird die Maske ignoriert.

#include <Arduino.h>
#include <ArduinoJson.h>
#include "types.h"

// Passwörter werden in der API immer als Maske zurückgegeben — nie im Klartext
const char* const PASSWORD_MASK = "******";

// Grenzwerte der Firmware (Anzahl Wecker/Szenen/LEDs/Party-Tage, Längen, Bereiche) als Objekt "limits" in
// /get_config und /get_system_config — die UI liest sie statt eigener Konstanten
void fillLimitsJson(JsonObject obj);

// Serialisiert Licht (Szenen, aktive Szene, Helligkeit) und Weckzeiten als ein JSON (/get_config)
String createConfigJson(const LightConfig& light, const AlarmConfig& alarms);

// Teil-Update aus /set_config in Licht und Weckzeiten (fehlende Felder bleiben erhalten). brightnessMode wird
// ignoriert. Wertebereiche werden geprüft; bei Fehler false + deutsche Meldung in *error, beide unverändert.
bool parseConfigJson(const String& jsonString, LightConfig& light, AlarmConfig& alarms, String* error = nullptr);

// Serialisiert die Systemeinstellungen (SSID, Passwörter maskiert, Flags) als JSON-String
String createSystemConfigJson(const SystemSettings& systemSettings);

// Deserialisiert JSON in SystemSettings; Passwörter werden nur übernommen wenn nicht Maske.
// Prüft SSID-/Passwortlängen; Passwort "******" = unverändert, leer = Passwort entfernen.
// Bei Fehler false + deutsche Meldung in *error.
bool parseSystemConfigJson(const String& jsonString, SystemSettings& systemSettings, String* error = nullptr);

// Serialisiert den WiFi-Status (Sync-Zeit, Verbindungsinfo) als JSON-String
String createWiFiStatusJson(const WiFiStatus& status);

#endif // JSON_UTILS_H
