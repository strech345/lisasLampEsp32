#ifndef WIFI_CONTROLLER_H
#define WIFI_CONTROLLER_H

#include <ESPAsyncWebServer.h>
#include <functional>
#include <vector>
#include "types.h"
#include <DNSServer.h>

static const unsigned long STOP_WIFI_AFTER_MS = 1 * 60 * 1000;    // Hotspot: 1 min ohne Gerät → Hotspot aus
static const unsigned long STA_SYNC_TIMEOUT_MS = 1 * 60 * 1000;   // Heimnetz: Abgleich nach 1 min ohne Erfolg abbrechen

void wifiLoop();                  // Muss in loop() aufgerufen werden
void initWiFiController(const SystemSettings& settings, const std::vector<Route>& routes, WiFiTestTracker& tracker);

// Hotspot und Heimnetz dürfen gleichzeitig laufen (APSTA, dann auf dem Kanal des Routers):
// withAP=true  → Hotspot an (Web-UI erreichbar); mit eingetragenem Heimnetz wird es dazu verbunden und bleibt
//                es, solange der Hotspot läuft (Web-UI auch über die Heimnetz-Adresse, auth.h)
// withAP=false → Heimnetz für den NTP-Abgleich an, Hotspot bleibt wie er ist
void startWifi(bool withAP = true);
void stopWifi();          // beides aus
void stopAccessPoint();   // Hotspot aus, Heimnetz mit (ein laufender Zeitabgleich darf fertig werden)
void restartAccessPoint(); // Hotspot neu starten (nur wenn er läuft), Heimnetz unberührt
void restartStaSync();    // Heimnetz mit neuen Daten neu verbinden, Hotspot unberührt
// Funkwerte geändert: Sendeleistung gilt sofort; zurück, welche laufende Schnittstelle für ihre neue Bandbreite
// neu starten muss (der Aufrufer macht das verzögert)
struct RadioRestart {
    bool ap;
    bool sta;
};
RadioRestart applyRadioSettings(bool apBwChanged, bool staBwChanged);
void homeWithHotspotChanged(); // Einstellung homeWithHotspot geändert: aus → Heimnetz trennen (außer Abgleich läuft)
void markClockValid();    // Uhr wurde von außen gestellt (z. B. vom Gerät): Zeitpunkt für /get_status merken
void applyNtpServer();    // SNTP auf die NTP-Server-Liste aus den Einstellungen umstellen (Start, nach Änderung)
void requestTimeSync();   // Abgleich von Hand: Heimnetz verbinden (falls aus), sonst NTP neu anfragen

void handleClientRequests();  // DNS-Captive-Portal-Anfragen verarbeiten
void checkWifiStart();        // Zeitabgleich übers Heimnetz nach nextSyncIntervalMs(), unabhängig vom Hotspot
unsigned long nextSyncIntervalMs(); // nach Erfolg syncIntervalMin, nach Fehlschlag syncRetryMin (in ms)
bool isStaActive();           // Heimnetz gerade verbunden/im Aufbau (Abgleich, Test oder solange der Hotspot läuft)
bool lastSyncOk();            // letzter Abgleich-Versuch erfolgreich
long msUntilNextSync();       // Restzeit bis zum nächsten Abgleich; 0 = läuft gerade, -1 = kein Heimnetz
void checkWifiStop();         // Hotspot und Heimnetz getrennt nach ihren Regeln abschalten
bool isWiFiActive();
void noteWebActivity();       // echte Bedienung der Weboberfläche: Hotspot-Laufzeit (apTimeoutMin) neu starten
void noteHomeRequest();       // Anfrage über das Heimnetz (auch Polling): zählt für „1 min ohne Gerät“ als Gerät
bool homeAccessAllowed();     // Bedienung übers Heimnetz erlaubt: Schalter homeWithHotspot an und Hotspot läuft

// Kanal und Adresse von Hotspot und Heimnetz (für /get_net_info). Ist ein Netz aus, stehen die zuletzt
// bekannten Werte drin (0 = unbekannt). IPs als uint32_t wie IPAddress.
struct NetInfo {
    bool apOn;
    uint32_t apIp;
    uint8_t apCh;
    uint8_t apBw;         // genutzte Bandbreite des Hotspots 20/40 (0 = Hotspot aus)
    uint8_t apBwDefault;  // was „Standard“ beim Treiber für den Hotspot bedeutet: 20/40 (0 = noch nicht ermittelt)
    bool staOn;        // Heimnetz-Schnittstelle an (verbunden oder im Aufbau)
    bool staConnected; // verbunden mit IP-Adresse
    uint32_t staIp;
    uint8_t staCh;
    uint8_t staBw;        // genutzte Bandbreite zum Router 20/40 (verbunden: aktuell, sonst zuletzt; 0 = unbekannt)
    uint8_t staBwDefault; // was „Standard“ beim Treiber bedeutet: 20/40 (0 = noch nicht ermittelt)
};
NetInfo getNetInfo(); // nur aus loop()
uint8_t wifiStatusBlinkCount(); // Status-LED: 0 = WLAN aus, 1 = Heimnetz, 2 = Hotspot, 3 = beides
bool isApWaitingForClient();  // Hotspot an, aber noch kein Gerät verbunden
bool hasWifiClients();        // Gibt true zurück wenn mindestens ein Gerät verbunden ist
uint32_t wifiMsgDropped();    // verworfene WLAN-Nachrichten (Queue voll) seit dem Start; sollte 0 sein

void WiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info); // Intern: reagiert auf STA-Verbindungsereignisse
void initClock();             // Zeitzone setzen, Uhr aus NVS falls leer (früh in setup())
void syncTimeWithNTP();       // SNTP-Sync neu starten; Drift wird im Callback berechnet
void updateTelemetryWiFiStatus(); // minütlich: NTP-Alter (24 h) prüfen, alle 30 min Zeit in NVS sichern

// WLAN-Suche und Verbindungstest (Einstellungen → WLAN). request… legt nur einen Auftrag ab (aus dem
// Webserver-Task erlaubt), false = beschäftigt; ausgeführt wird in wifiLoop().
bool requestWifiScan();
bool requestWifiTest(uint8_t slot, const char* ssid, const char* password); // "******" = gespeichertes PW
String getWifiScanJson(); // {"status":"idle|running|done|failed","networks":[{ssid,rssi,secure}]}
String getWifiTestJson(); // {"status":"idle|running|done","result":"ok|wrong_password|not_found|timeout|failed"}
// WLAN-Optimierung (Messhilfe): alle Sendeleistungen × HT20/HT40 je einmal verbinden, Ergebnisse über alle Läufe
// summiert im NVS; übernommen wird nichts (der Benutzer wählt txPower/apBandwidth/staBandwidth selbst)
bool requestWifiTune();
bool requestWifiTuneClear(); // Messwerte löschen (neuer Standort); false = Lauf aktiv
// Webserver-Task (GET /wifi_speedtest): n Byte Testdaten wurden an clientIp (IPv4 wie IPAddress) gesendet.
// Merkt sich das Gerät (es wird in der Handy-Phase gepingt) und zählt während einer Handy-Phase der
// WLAN-Optimierung mit; außerhalb eines Laufs ohne Wirkung.
void noteTuneApBytes(size_t n, uint32_t clientIp);
bool tuneApPhaseActive(); // läuft gerade eine Handy-Phase (nur dann liefert /wifi_speedtest Testdaten)?
String getWifiTuneJson();    // {"status","result":"none|done|no_network","step","total","runs","combos":[…]}

#endif // WIFI_CONTROLLER_H
