#ifndef STORE_H
#define STORE_H
// Persistenzschicht: liest und schreibt Licht (LightConfig), Weckzeiten (AlarmConfig), SystemSettings, TSF-Daten
// und den letzten bekannten Zeitstempel
// in den Flash-Speicher des ESP32 über die Preferences-Bibliothek (NVS).

#include "types.h" // LightConfig, AlarmConfig, SystemSettings

// Speichert das Licht (NVS "lightConfig"); debounce=true verzögert den Schreibvorgang um 5 s (Drehknopf)
bool saveLightConfig(const LightConfig& config, bool debounce = false);
// Speichert die Weckzeiten (NVS "alarmConfig") sofort
bool saveAlarmConfig(const AlarmConfig& config);
// Führt den verzögerten Schreibvorgang aus (aus der Hauptschleife aufrufen)
void checkToSave();
// Schreibt ein ausstehendes (debounced) Licht sofort; no-op wenn nichts aussteht.
// Vor Deep Sleep und vor ESP.restart() aufrufen.
void flushPendingSave();

// Standardwerte
LightConfig getDefaultLightConfig();
AlarmConfig getDefaultAlarmConfig();

// Setzen den Eintrag in NVS auf Standardwerte zurück
bool resetLightConfig();
bool resetAlarmConfig();

// Speichert SystemSettings sofort in NVS
bool saveSystemSettings(const SystemSettings& settings);

// Liefert SystemSettings mit Standardwerten
SystemSettings getDefaultSystemSettings();

// Setzt SystemSettings in NVS auf Standardwerte zurück
bool resetSystemSettings();

// Laden mit Fallback: fehlt der Eintrag oder passt die Größe nicht, werden Standardwerte gespeichert
void loadLightConfigOrDefault(LightConfig& config);
void loadAlarmConfigOrDefault(AlarmConfig& config);
void loadSystemSettingsOrDefault(SystemSettings& settings);

// Speichert letzten bekannten Unix-Timestamp für Wiederherstellung nach Neustart
void saveLastKnownTime(time_t t);
time_t loadLastKnownTime();

// Zusammenfassung des letzten Absturzes (Text, wird nur bei einem Absturz geschrieben); "" = keiner
void saveCrashText(const char* text);
void loadCrashText(char* buf, size_t len);

// Messwerte der WLAN-Optimierung (NVS-Schlüssel "wifiTune1"): summiert über alle Läufe bis zum Löschen
bool saveWifiTuneStats(const WifiTuneStats& stats);
void loadWifiTuneStats(WifiTuneStats& stats);

// TSF-Bezugspunkte (NVS-Schlüssel "tsfData7"): count Einträge, dahinter die Zusammenfassung des letzten
// Snapshots (TsfCheck: Reichweite, Ehrlichkeit des Modells) — beides übersteht so Deep Sleep und Stromausfall
bool saveTsfEntries(const TsfEntry* entries, uint8_t count, const TsfCheck& check);
// Lädt bis zu maxCount Einträge (Rückgabe: Anzahl) und die Zusammenfassung (fehlt sie: aps = 0)
uint8_t loadTsfEntries(TsfEntry* entries, uint8_t maxCount, TsfCheck& check);

// Löscht die komplette NVS-Partition (alle Namensräume: Einstellungen, Konfiguration, Token, TSF, Messwerte,
// OTA-Merker, letzte Uhrzeit, Kalibrierdaten des WLAN-Treibers). Danach sofort neu starten — bis dahin darf
// niemand mehr auf NVS zugreifen (WLAN vorher aus). Beim Start legt store.cpp die Standardwerte neu an.
bool eraseAllStoredData();

// Zuletzt bekannte Netzwerkdaten (NVS-Schlüssel "netLast1"); fehlen sie, ist alles 0
bool saveNetLast(const NetLast& net);
void loadNetLast(NetLast& net);

// Anmelde-Token fürs Heimnetz (NVS-Schlüssel "authTok1"): Token (Text) und Prüfsumme des Hotspot-Passworts,
// zu dem es gehört. false/leer = keins gespeichert.
bool saveAuthToken(const char* token, const uint8_t pwHash[32]);
bool loadAuthToken(char* token, size_t tokenLen, uint8_t pwHash[32]);

#endif // STORE_H
