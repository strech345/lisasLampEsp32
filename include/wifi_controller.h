#ifndef WIFI_CONTROLLER_H
#define WIFI_CONTROLLER_H

#include <ESPAsyncWebServer.h>
#include <WiFi.h> // WiFiEvent_t, WiFiEventInfo_t (kommen seit ESPAsyncWebServer 3.12 nicht mehr über dessen Header)
#include <functional>
#include <vector>
#include "types.h"
#include <DNSServer.h>

static const unsigned long STOP_WIFI_AFTER_MS = 1 * 60 * 1000;    // Sitzung: 1 min ohne Gerät → Hotspot aus
static const unsigned long STA_SYNC_TIMEOUT_MS = 1 * 60 * 1000;   // Heimnetz: Abgleich nach 1 min ohne Erfolg abbrechen

void wifiLoop();                  // Muss in loop() aufgerufen werden
void initWiFiController(const SystemSettings& settings, const std::vector<Route>& routes, WiFiTestTracker& tracker);

// Hotspot und Heimnetz dürfen gleichzeitig laufen (APSTA, dann auf dem Kanal des Routers):
// withAP=true  → Bediensitzung (Drehknopf): Hotspot an (Web-UI erreichbar). Mit eingetragenem Heimnetz und
//                „Heimnetz mit dem Hotspot“ erst den Router suchen, dann den Hotspot auf dessen Kanal starten und
//                höchstens 5 s anmelden; scheitert das, nur Hotspot bis zum nächsten Knopfdruck (Web-UI auch über
//                die Heimnetz-Adresse, auth.h)
//                Bedienung übers Heimnetz mit Anmeldung schließt den Hotspot (Sitzung läuft weiter); ein erneuter
//                Aufruf öffnet ihn wieder
// withAP=false → Heimnetz für den NTP-Abgleich an (nicht während einer Sitzung: wartet bis zu ihrem Ende)
// byButton = langer Knopfdruck: nur dann zeigt die Lampe den blauen Kometen, bis sich zum ersten Mal ein Gerät
// verbindet (Update-Neustart, Befehlszeile, Hotspot-Neustart nach Einstellungen: ohne Komet)
void startWifi(bool withAP = true, bool byButton = false);
bool wifiSessionActive(); // Bediensitzung läuft (TSF-Erfassung und Zeitabgleich warten bis zu ihrem Ende)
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
void homeWithHotspotChanged(); // Einstellung homeWithHotspot geändert: an → in der Sitzung auf ihrem Kanal verbinden,
                               // aus → Heimnetz trennen (außer Abgleich läuft)
void markClockValid();    // Uhr wurde von außen gestellt (z. B. vom Gerät): Zeitpunkt für /get_status merken
void applyNtpServer();    // SNTP auf die NTP-Server-Liste aus den Einstellungen umstellen (Start, nach Änderung)
void requestTimeSync();   // Abgleich von Hand: Heimnetz verbinden (falls aus, nicht in einer Sitzung), sonst NTP neu anfragen

void handleClientRequests();  // DNS-Captive-Portal-Anfragen verarbeiten
void checkWifiStart();        // Zeitabgleich übers Heimnetz nach nextSyncIntervalMs(); wartet während einer Sitzung
unsigned long nextSyncIntervalMs(); // nach Erfolg syncIntervalMin, nach Fehlschlag syncRetryMin (in ms)
bool isStaActive();           // Heimnetz-Schnittstelle an (Abgleich, Test, Suche oder Heimnetz-Zugang der Sitzung)
bool lastSyncOk();            // letzter Abgleich-Versuch erfolgreich
long msUntilNextSync();       // Restzeit bis zum nächsten Abgleich; 0 = läuft gerade, -1 = kein Heimnetz
void checkWifiStop();         // Sitzung (Hotspot) und Heimnetz getrennt nach ihren Regeln abschalten
bool isWiFiActive();
void noteWebActivity();       // echte Bedienung der Weboberfläche: Hotspot-Laufzeit (apTimeoutMin) neu starten
void noteHomeRequest();       // Anfrage über das Heimnetz (auch Polling): zählt für „1 min ohne Gerät“ als Gerät
void noteHomeAuthorizedUse(); // angemeldete Anfrage übers Heimnetz: Hotspot wird überflüssig (geht zu, wenn leer)
bool homeAccessAllowed();     // Bedienung übers Heimnetz erlaubt: Schalter homeWithHotspot an und Sitzung läuft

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
    uint8_t home;         // Heimnetz-Zugang der Sitzung (HomeState) — für die Anzeige in der Weboberfläche
    uint8_t homeReason;   // HOME_ST_FAILED/LOST: Trennungsgrund des WLAN-Treibers (z. B. 15 = Passwort falsch?)
};

// Zustand des Heimnetz-Zugangs einer Bediensitzung (NetInfo::home, /get_net_info sta.home)
enum HomeState : uint8_t {
    HOME_ST_OFF = 0,     // keine Sitzung oder kein Heimnetz-Zugang (Einstellung aus / kein Heimnetz eingetragen)
    HOME_ST_SEARCHING,   // Router wird gesucht (Hotspot startet danach)
    HOME_ST_CONNECTING,  // Anmeldung läuft (höchstens 5 s)
    HOME_ST_CONNECTED,   // verbunden, Weboberfläche auch unter der Heimnetz-Adresse
    HOME_ST_NOT_FOUND,   // Router nicht gefunden → nur Hotspot bis zum nächsten langen Druck
    HOME_ST_FAILED,      // Anmeldung gescheitert (homeReason) → nur Hotspot
    HOME_ST_LOST,        // Verbindung verloren (homeReason) → nur Hotspot
};
const char* homeStateName(uint8_t st); // HomeState → "off" | "searching" | … (für JSON)
NetInfo getNetInfo(); // nur aus loop()
uint8_t wifiStatusBlinkCount(); // Status-LED: 0 = WLAN aus, 1 = Heimnetz, 2 = Hotspot, 3 = beides
bool isApWaitingForClient();  // per Knopf gestartete Sitzung läuft, und noch nie war ein Gerät da (→ blauer Komet)
bool isWifiConfirmActive();   // langer Druck bei laufendem WLAN: kurzer Komet (2,4 s) als Bestätigung
void wifiConfirmDismiss();    // Bestätigungs-Komet vorzeitig beenden (Bedienung), WLAN bleibt an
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
