// WiFi-Controller: verwaltet AP-, STA- und APSTA-Modus, NTP-Synchronisation, die Bediensitzung (langer Druck:
// Router suchen, Hotspot auf dessen Kanal, Heimnetz-Zugang höchstens 5 s anmelden, danach kein Kanalwechsel),
// automatischen Start/Stop und die Reconnect-Logik des Zeitabgleichs mit Fallback-WLAN.
// WiFi-Events und der NTP-Callback laufen in fremden Tasks und legen nur Nachrichten
// in eine Queue; die eigentliche Arbeit passiert in wifiLoop() im Hauptthread.
#include <Arduino.h>
#include <AsyncTCP.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <limits.h>
#include <sys/time.h>
#include <time.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <ArduinoJson.h>
#include "json_utils.h" // PASSWORD_MASK
#include "wifi_controller.h"
#include "captive_portal.h"
#include "debug_utils.h"
#include "route_handlers.h"
#include "types.h"
#include "system_utils.h"
#include "store.h"
#include "event_log.h"
#include "esp_sntp.h"
#include "tsf_clock.h"
#include "clock_sync.h"
#include "ping/ping_sock.h" // Ping für die WLAN-Optimierung (Router und Handy)

#define MAX_CLIENTS 4
// Sendeleistung: EIN Wert für Hotspot und Heimnetz (SystemSettings::txPower, Standard 8,5 dBm) — das Funkteil
// sendet ohnehin nur mit einer Leistung. Mit der Standardleistung des C3 Super Mini (≈ 20 dBm) scheitert die
// Anmeldung am Router oft mit Grund 2 (Anmeldung abgelaufen).
#define DNS_INTERVAL 30             // DNS-Anfragen alle 30ms verarbeiten
#define TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3" // Mitteleuropäische Zeit mit Sommerzeit
#define MIN_VALID_EPOCH 1577836800L // 2020-01-01: alles davor gilt als "Uhrzeit unbekannt"

static int s_wifiChannel = 1; // wird in initWiFiController() per Scan gesetzt
// Zuletzt gewählter Kanal im RTC-Speicher: übersteht Deep Sleep (nicht Reset/Stromausfall).
// Nach dem Aufwachen wird er wiederverwendet → kein 1–3 s blockierender Kanal-Scan beim Start.
RTC_DATA_ATTR static int s_cachedChannel = 0;

static void processWifiEvents();
static void logApClient(bool joined, uint16_t reason);

// Scannt Kanal 1/6/11 und wählt den am wenigsten belasteten.
// Last = Summe der Signalstärken aller Netze auf dem Kanal und seinen Nachbarkanälen
static int bestChannel() {
    serialPrint("WiFi: scanne besten Kanal...");
    WiFi.mode(WIFI_MODE_STA);
    int found = WiFi.scanNetworks(false, true);
    int candidates[] = {1, 6, 11};
    int best = 1, bestLoad = INT_MAX;
    for(int cand : candidates) {
        int load = 0;
        for(int i = 0; i < found; i++) {
            // Kanäle bis 3 Nummern entfernt überlappen noch spürbar
            if(abs((int)WiFi.channel(i) - cand) <= 3) {
                int weight = 100 + (int)WiFi.RSSI(i); // starkes Signal = mehr Last
                if(weight > 0)
                    load += weight;
            }
        }
        serialPrintf("WiFi: Kanal %d Last=%d", cand, load);
        if(load < bestLoad) {
            bestLoad = load;
            best = cand;
        }
    }
    WiFi.scanDelete();
    serialPrintf("WiFi: bester Kanal=%d", best);
    return best;
}

// Feste IP für den eigenen Hotspot (AP-Modus) — Samsung-Geräte brauchen eine öffentliche IP
static const IPAddress localIP(4, 3, 2, 1);
static const IPAddress subnetMask(255, 255, 255, 0);
static const SystemSettings* g_systemSettings = nullptr;
static std::vector<Route> g_routes;
static WiFiTestTracker* g_wifiTracker = nullptr;
static uint8_t s_staIdx = 0; // 0 = primäres WLAN, 1 = Fallback-WLAN
static int s_retryCount = 0; // direkte Wiederholungsversuche nach Verbindungsabbruch

// WLAN-Suche / Verbindungstest (Einstellungen → WLAN): solange aktiv, ruht die normale STA-Logik
static volatile bool s_toolActive = false;
static unsigned long s_toolQuietUntilMs = 0;          // kurz nach Ende noch Trennungs-Events ignorieren
static volatile uint8_t s_lastDisconnectReason = 0;   // aus dem Event-Task (Grund der letzten Trennung)
static void wifiToolsLoop();

// Nach erfolgreichem NTP-Abgleich: Heimnetz-Verbindung trennen, sobald der TSF-Snapshot fertig ist
static bool s_dropStaPending = false;

// Ergebnis des letzten Sync-Versuchs: beim Verbindungsaufbau false, bei NTP-Erfolg true.
// Bestimmt, ob der nächste automatische Abgleich nach syncIntervalMin oder syncRetryMin startet.
static bool s_lastSyncOk = false;
static unsigned long s_staStartMs = 0; // Beginn des aktuellen Verbindungsversuchs (für STA_SYNC_TIMEOUT_MS)
static unsigned long s_syncTimerMs = 0; // Ende der letzten Heimnetz-Phase (Startpunkt des Sync-Intervalls)
static void dropStaAfterSync();

// Nach gescheitertem NTP-Versuch: Heimnetz erst abschalten, wenn der TSF-Fallback gerechnet hat
static bool s_syncFailPending = false;

// Gescheiterte Abgleiche seit dem Einschalten: clockSyncFailsSincePowerOn() (clock_sync.cpp, RTC_NOINIT —
// der Backoff zählt über Deep Sleep und Neustart weiter).
// Wartezeiten (min) nach dem Einschalten, solange die Uhr nur aus dem NVS stammt: Nach einem Stromausfall
// startet meist auch der Router neu (1–3 min), der erste Versuch scheitert dann. Ohne Backoff käme der
// nächste erst nach syncRetryMin (Standard 5 h) — mit falscher Uhrzeit für Wecker und Feier-Modus.
static const uint16_t POWER_ON_BACKOFF_MIN[] = {1, 2, 5, 10, 30};
static void dropStaAfterFail();
static void syncFailed(Ev ev, const char* text);

// Bediensitzung: Ein langer Druck auf den Drehknopf startet sie, sie endet mit dem Hotspot (von Hand, nach der
// Laufzeit oder ohne Gerät). Mit eingetragenem Heimnetz und „Heimnetz mit dem Hotspot“ gehört der Heimnetz-Zugang
// dazu: Die Weboberfläche ist dann zusätzlich unter der Heimnetz-Adresse erreichbar. Ablauf beim Start (homeLoop):
//   1. auf dem zuletzt bekannten Router-Kanal nach Heimnetz/Ersatz-WLAN hören (HOME_PROBE, ≈ 0,15 s),
//   2. nicht gehört (oder Kanal unbekannt): einmal auf allen Kanälen suchen (HOME_SCAN, ≈ 2 s),
//   3. Hotspot starten — auf dem Kanal des gefundenen Routers, sonst auf s_wifiChannel; danach wechselt der Kanal
//      während der Sitzung nicht mehr,
//   4. gezielt anmelden (Kanal + Router-Adresse, keine Suche, keine Wiederholung), höchstens HOME_CONNECT_MS.
// Scheitert etwas (nicht gefunden, Anmeldung abgelehnt, Zeit abgelaufen, später Verbindung verloren), läuft bis zum
// nächsten Knopfdruck nur der Hotspot — kein erneuter Versuch, keine Suche, die den Hotspot-Kanal verlässt.
// Der ESP32 hat nur ein Funkteil: Hotspot und Heimnetz senden auf demselben Kanal. Während der Sitzung warten der
// automatische Zeitabgleich (checkWifiStart) und die TSF-Erfassung (wifiSessionActive) bis zu ihrem Ende.
// Der Hotspot ist Teil der Sitzung (s_sessionAp); wird die Lampe angemeldet übers Heimnetz bedient, geht er zu
// (homeApLoop), die Sitzung läuft dann nur übers Heimnetz weiter.
static volatile bool s_session = false; // Bediensitzung läuft (aus dem async_tcp-Task gelesen: homeAccessAllowed)
static bool s_sessionByButton = false;    // Sitzung per langem Knopfdruck gestartet (nur dann blauer Komet)
static volatile bool s_sessionHadClient = false; // in dieser Sitzung war schon ein Gerät da (Komet danach nie wieder;
                                                 // auch aus dem WLAN-Ereignis-Task gesetzt)
static bool s_sessionAp = false;        // der Hotspot der Sitzung soll laufen (startet nach der Suche)
// Hotspot zu, sobald die Lampe angemeldet über das Heimnetz bedient wird und niemand am Hotspot hängt (homeApLoop).
// Fällt das Heimnetz weg, geht er auf demselben Kanal wieder an und bleibt dann bis zum Ende der Sitzung.
static volatile bool s_homeAuthUse = false; // angemeldete Anfrage übers Heimnetz in dieser Sitzung (async_tcp-Task)
static bool s_apKeep = false;           // Hotspot nicht mehr automatisch schließen (wieder geöffnet)
static uint8_t s_sessionApCh = 0;       // Kanal, auf dem der Hotspot der Sitzung gestartet ist
static void sessionApReopen(const char* why);
// Langer Druck bei schon laufender Sitzung: kurzer Komet als Bestätigung (isWifiConfirmActive)
#define WIFI_CONFIRM_MS 2400            // zwei Durchläufe des Kometen (AP_ANIM_CYCLE_MS in led.cpp)
static bool s_wifiConfirmOn = false;
static unsigned long s_wifiConfirmStartMs = 0;
enum HomePhase : uint8_t { HOME_IDLE, HOME_PROBE, HOME_SCAN, HOME_CONNECT, HOME_UP };
static HomePhase s_homePhase = HOME_IDLE;
static bool s_homeFullScan = false;     // nach erfolgloser Probe auf allen Kanälen suchen (nur vor dem Hotspot-Start)
static unsigned long s_homePhaseMs = 0; // Beginn der aktuellen Phase
#define HOME_PROBE_MS_PER_CHAN 150      // Probe: aktive Suche auf einem Kanal
#define HOME_SCAN_MS_PER_CHAN 120       // Suche auf allen Kanälen: je Kanal (13 Kanäle ≈ 1,6 s)
#define HOME_SCAN_TIMEOUT_MS 5000       // Sicherheitsgrenze für Probe bzw. Suche
#define HOME_CONNECT_MS 5000            // Anmeldung bis zur Adresse vom Router, sonst nur Hotspot
#define HOME_SCAN_RETRY_MS 1000         // Suche lässt sich nicht starten (Treiber beschäftigt): so lange neu versuchen
static uint8_t s_homeScanCh = 0;        // Kanal der laufenden Suche (0 = alle)
static unsigned long s_homeScanTryMs = 0; // letzter Startversuch der Suche
static HomeState s_homeResult = HOME_ST_OFF; // Ausgang des Heimnetz-Zugangs (nach homeStop), für die Anzeige
static uint8_t s_homeResultReason = 0;       // zugehöriger Trennungsgrund (0 = keiner)
static void homeLoop();
static void homeApLoop();
static void sessionApUp(uint8_t ch, bool withSta);
static void homeFindStart(uint8_t ch, bool fullScan);
static void homeStop(Ev ev, const char* text, uint8_t reason);
static void startCaptivePortal();

static bool s_syncInProgress = false;   // Verbindungsversuch mit NTP-Abgleich läuft (beginSta bis Erfolg/Fehlschlag)
// Der laufende NTP-Versuch gehört zur Sitzung (bei GOT_IP der Sitzung gestartet): Er endet mit ihr, statt das
// Heimnetz wie ein vorher begonnener Abgleich noch bis zu STA_SYNC_TIMEOUT_MS anzuhalten
static bool s_syncOfSession = false;
static Ev s_dropEv = Ev::STA_OFF_AFTER_NTP; // Ereignistyp für dropStaAfterSync (nach NTP oder mit dem Hotspot)
// Letzte Anfrage über das Heimnetz (auch automatische Abfragen): Wer die Lampe über das Heimnetz bedient,
// hängt nicht am Hotspot — die Regel „1 min ohne Gerät → Hotspot aus“ zählt ihn trotzdem als Gerät.
// Wird aus dem async_tcp-Task geschrieben (32 Bit, atomar).
static volatile unsigned long s_lastHomeRequestMs = 0;
static bool s_homeRequestSeen = false; // überhaupt schon eine Heimnetz-Anfrage (sonst ist 0 ein gültiger Zeitpunkt)

// Zuletzt bekannte Kanäle/Adresse (NVS, für die Anzeige auch bei ausgeschaltetem WLAN)
static NetLast s_netLast = {};

// Bediensitzung läuft, Heimnetz eingetragen und „Heimnetz mit Hotspot“ eingeschaltet → Heimnetz-Zugang
// (das Heimnetz gehört zur Sitzung: verbunden bleiben, kein Trennen nach NTP)
static bool holdSta() {
    return s_session && g_systemSettings->externalSSID[0] != '\0' && g_systemSettings->homeWithHotspot;
}

// Sitzung läuft (für die TSF-Erfassung: wartet bis zum Ende, damit sie den Hotspot-Kanal nicht verlässt)
bool wifiSessionActive() {
    return s_session;
}

// Aktuellen Funkkanal lesen (0 = WLAN aus)
static uint8_t currentChannel() {
    uint8_t primary = 0;
    wifi_second_chan_t second;
    if(esp_wifi_get_channel(&primary, &second) != ESP_OK)
        return 0;
    return primary;
}

// Bandbreite je Schnittstelle, wie der Treiber sie von sich aus nutzt (vor dem ersten eigenen Setzen gelesen)
static wifi_bandwidth_t s_apDriverBw = (wifi_bandwidth_t)0;
static wifi_bandwidth_t s_staDriverBw = (wifi_bandwidth_t)0;

// Einstellung (0 = Treiber-Standard, 20, 40) → Treiberwert; liest beim ersten Aufruf den Standard der Schnittstelle.
// 0 = Standard noch unbekannt (dann nichts setzen).
static wifi_bandwidth_t driverBw(wifi_interface_t ifx, uint8_t setting) {
    wifi_bandwidth_t& def = ifx == WIFI_IF_AP ? s_apDriverBw : s_staDriverBw;
    if(def == 0 && esp_wifi_get_bandwidth(ifx, &def) != ESP_OK)
        def = (wifi_bandwidth_t)0;
    return setting == 40 ? WIFI_BW_HT40 : setting == 20 ? WIFI_BW_HT20 : def;
}

// Treiberwert → 20/40 (0 = unbekannt) für die Anzeige
static uint8_t bwMhz(wifi_bandwidth_t bw) {
    return bw == WIFI_BW_HT40 ? 40 : bw == WIFI_BW_HT20 ? 20 : 0;
}

// Tatsächlich genutzte Bandbreite des Hotspots: 40, wenn HT40 eingestellt ist UND das Funkteil einen zweiten Kanal
// nutzt, sonst 20; 0 = Hotspot aus
static uint8_t apBwInUse() {
    const wifi_mode_t m = WiFi.getMode();
    if(m != WIFI_MODE_AP && m != WIFI_MODE_APSTA)
        return 0;
    wifi_bandwidth_t bw;
    uint8_t primary;
    wifi_second_chan_t second;
    if(esp_wifi_get_bandwidth(WIFI_IF_AP, &bw) != ESP_OK || esp_wifi_get_channel(&primary, &second) != ESP_OK)
        return 0;
    return (bw == WIFI_BW_HT40 && second != WIFI_SECOND_CHAN_NONE) ? 40 : 20;
}

// Tatsächlich genutzte Bandbreite zum Router (nur verbunden sinnvoll): 40, wenn die Lampe HT40 eingestellt hat
// UND der Router einen zweiten Kanal nutzt, sonst 20; 0 = nicht verbunden
static uint8_t staBwInUse() {
    wifi_ap_record_t ap;
    if(esp_wifi_sta_get_ap_info(&ap) != ESP_OK)
        return 0;
    wifi_bandwidth_t bw;
    if(esp_wifi_get_bandwidth(WIFI_IF_STA, &bw) != ESP_OK)
        return 0;
    return (bw == WIFI_BW_HT40 && ap.second != WIFI_SECOND_CHAN_NONE) ? 40 : 20;
}

// Merkt sich Kanäle und Heimnetz-Adresse und schreibt sie ins NVS, wenn sie sich geändert haben (nur loop())
static void rememberNet() {
    NetLast n = s_netLast;
    wifi_mode_t m = WiFi.getMode();
    uint8_t ch = currentChannel();
    if((m == WIFI_MODE_STA || m == WIFI_MODE_APSTA) && WiFi.status() == WL_CONNECTED) {
        n.staIp = (uint32_t)WiFi.localIP();
        if(ch)
            n.staCh = ch;
        uint8_t bw = staBwInUse();
        if(bw)
            n.staBw = bw;
    }
    if((m == WIFI_MODE_AP || m == WIFI_MODE_APSTA) && ch)
        n.apCh = ch;
    if(memcmp(&n, &s_netLast, sizeof(n)) != 0) {
        s_netLast = n;
        saveNetLast(n);
    }
}

// Verbindet mit dem externen WLAN an Index idx; fällt auf primäres zurück wenn kein Fallback konfiguriert

// Funkparameter fürs Heimnetz setzen (vor WiFi.begin, STA nicht verbunden): Sendeleistung in 0,25 dBm
// (wirkt aufs ganze Funkteil, also auch auf einen laufenden Hotspot) und Bandbreite (0 = Treiber-Standard,
// 20 = HT20, 40 = HT40). Ohne gesetzte Sendeleistung scheiterte die Anmeldung mit Grund 2 (AUTH_EXPIRE).
static void applyStaRadio(int8_t txPower, uint8_t bandwidth) {
    const wifi_bandwidth_t bw = driverBw(WIFI_IF_STA, bandwidth); // Standard vor dem ersten Setzen lesen
    WiFi.setTxPower((wifi_power_t)txPower);
    if(bw != 0)
        esp_wifi_set_bandwidth(WIFI_IF_STA, bw);
}

// Nach dem Heimnetz bzw. einem WLAN-Werkzeug (die Optimierung probiert andere Leistungen) wieder die
// eingestellte Sendeleistung setzen
static void restoreApTxPower() {
    if(WiFi.getMode() != WIFI_MODE_NULL)
        WiFi.setTxPower((wifi_power_t)g_systemSettings->txPower);
}

// Funkwerte nach einer Änderung in den Einstellungen sofort anwenden (nur loop()). Die Sendeleistung wird gleich
// gesetzt (wirkt aufs ganze Funkteil, also Hotspot und Heimnetz, ohne Trennen). Eine Bandbreite gilt dagegen erst
// beim Start des Hotspots bzw. beim Anmelden am Router: Rückgabe = welche laufende Schnittstelle dafür neu starten
// muss (macht der Aufrufer verzögert, damit die Antwort an die Oberfläche noch rausgeht). Läuft gerade ein
// WLAN-Werkzeug (Suche, Test, Optimierung), wird nichts angefasst — es stellt danach selbst die eingestellten
// Werte her (restoreApTxPower(), beginSta()); eine neue Hotspot-Bandbreite gilt dann ab dem nächsten Hotspot-Start.
RadioRestart applyRadioSettings(bool apBwChanged, bool staBwChanged) {
    RadioRestart r = {false, false};
    const wifi_mode_t m = WiFi.getMode();
    if(s_toolActive || m == WIFI_MODE_NULL)
        return r;
    WiFi.setTxPower((wifi_power_t)g_systemSettings->txPower);
    r.ap = apBwChanged && (m == WIFI_MODE_AP || m == WIFI_MODE_APSTA);
    r.sta = staBwChanged && isStaActive();
    serialPrintf("Funkwerte: tx %d (Ziel %d), Bandbreite Hotspot %u, Heimnetz %u%s%s", (int)WiFi.getTxPower(),
                 (int)g_systemSettings->txPower, (unsigned)g_systemSettings->apBandwidth,
                 (unsigned)g_systemSettings->staBandwidth, r.ap ? " -> Hotspot neu starten" : "",
                 r.sta ? " -> Heimnetz neu verbinden" : "");
    return r;
}

static void beginSta(uint8_t idx) {
    bool useFallback = (idx == 1 && strlen(g_systemSettings->externalSSID2) > 0);
    const char* ssid = useFallback ? g_systemSettings->externalSSID2 : g_systemSettings->externalSSID;
    const char* pw = useFallback ? g_systemSettings->externalPW2 : g_systemSettings->externalPW;
    s_staIdx = useFallback ? 1 : 0;
    s_lastSyncOk = false; // neuer Versuch: gilt als fehlgeschlagen, bis NTP antwortet
    s_syncInProgress = true;
    s_syncOfSession = false;
    s_staStartMs = millis();
    logEventf(useFallback ? Ev::STA_CONNECT_FALLBACK : Ev::STA_CONNECT, "STA connect%s: %s",
              useFallback ? " (fallback)" : "", ssid); // SSID nur seriell
    applyStaRadio(g_systemSettings->txPower, g_systemSettings->staBandwidth); // nach WiFi.mode()
    WiFi.setAutoReconnect(true); // Zeitabgleich: Wiederholungen der Bibliothek erlaubt (staRetries zählt sie)
    // Zuletzt bekannter Router-Kanal als Startpunkt: Ist der Router dort, findet der Treiber ihn sofort; sonst
    // sucht er auf den übrigen Kanälen weiter (stört niemanden — beim Zeitabgleich läuft keine Sitzung)
    const uint8_t hint = (s_netLast.staCh >= 1 && s_netLast.staCh <= 13) ? s_netLast.staCh : 0;
    WiFi.begin(ssid, pw, hint);
}

// Startet den eigenen Hotspot auf Kanal ch (WiFi-Modus AP oder APSTA muss schon gesetzt sein). Mit Heimnetz ist ch
// der Kanal des Routers (gesucht bzw. verbunden) — ein späterer Wechsel würde verbundene Geräte trennen.
static bool startAccessPoint(const char* tag, uint8_t ch) {
    const SystemSettings* s = g_systemSettings;
    const wifi_bandwidth_t bw = driverBw(WIFI_IF_AP, s->apBandwidth); // eingestellte Hotspot-Bandbreite
    if(bw != 0)
        esp_wifi_set_bandwidth(WIFI_IF_AP, bw);
    WiFi.setTxPower((wifi_power_t)s->txPower); // eine Leistung für Hotspot und Heimnetz
    delay(100);
    serialPrintf("setTxPower=%d target=%d", (int)WiFi.getTxPower(), (int)s->txPower);
    WiFi.softAPConfig(localIP, localIP, subnetMask);
    const char* pw = strlen(s->internalPW) > 0 ? s->internalPW : nullptr;
    if(ch < 1 || ch > 13)
        ch = s_wifiChannel;
    bool ok = WiFi.softAP(s->internalSSID, pw, ch, 0, MAX_CLIENTS);
    serialPrintf("softAP(%s)=%s ch=%d IP=%s", tag, ok ? "OK" : "FAIL", ch, WiFi.softAPIP().toString().c_str());
    rememberNet();
    return ok;
}

static DNSServer dnsServer;
static AsyncWebServer server(80);
static bool serverStarted = false; // server.begin() darf nur einmal aufgerufen werden

// --- Nachrichten aus fremden Tasks (WiFi-Event-Task, lwIP-Task) an den Hauptthread -------------

// MSG_AP_JOINED / MSG_AP_LEFT: ein Gerät hat sich am Hotspot an- bzw. abgemeldet (nur fürs serielle Log)
enum WifiMsgType : uint8_t { MSG_STA_START, MSG_GOT_IP, MSG_DISCONNECTED, MSG_NTP_SYNCED, MSG_AP_JOINED, MSG_AP_LEFT };

struct WifiMsg {
    WifiMsgType type;
    bool hasDrift;
    int32_t driftMs; // MSG_NTP_SYNCED: Abweichung in ms; MSG_DISCONNECTED / MSG_AP_LEFT: Trennungsgrund (wifi_err_reason_t)
};

static QueueHandle_t s_msgQueue = nullptr;
// 32 Plätze (je 8 Byte): genug, auch wenn loop() einige Sekunden blockiert (Kanal-Scan) und der Treiber
// währenddessen mehrere Trennungs-Events schickt. Ging eine Nachricht verloren (etwa MSG_NTP_SYNCED), galt
// ein erfolgreicher Abgleich als gescheitert — Verluste werden deshalb gezählt und protokolliert.
#define WIFI_MSG_QUEUE_LEN 32
static volatile uint32_t s_msgDropped = 0; // verworfene Nachrichten seit dem Start

// Darf aus jedem Task aufgerufen werden, blockiert nie (bei voller Queue geht die Nachricht verloren)
static void postMsg(WifiMsgType type, bool hasDrift = false, int32_t driftMs = 0) {
    if(s_msgQueue == nullptr)
        return;
    WifiMsg m = {type, hasDrift, driftMs};
    if(xQueueSend(s_msgQueue, &m, 0) != pdTRUE)
        __atomic_fetch_add(&s_msgDropped, 1, __ATOMIC_RELAXED);
}

uint32_t wifiMsgDropped() {
    return s_msgDropped;
}

// Uhrzeit kurz vor sntp_restart() — zum Berechnen des Zeitdrifts nach der Synchronisation
static int64_t s_preSyncMonoUs = 0;  // esp_timer-Zeit (monoton) zum Zeitpunkt der Messung
static int64_t s_preSyncEpochUs = 0; // RTC-Zeit in µs; 0 = keine gültige Referenz

// Callback von der SNTP-Bibliothek (läuft im lwIP-Task): nur Drift berechnen und weiterreichen
static void ntpSyncCallback(struct timeval* tv) {
    if(tv == nullptr)
        return;
    bool hasDrift = false;
    int32_t driftMs = 0;
    if(s_preSyncEpochUs > 0) {
        int64_t newUs = (int64_t)tv->tv_sec * 1000000LL + tv->tv_usec;
        // Soviel Zeit war seit der Messung vergangen: so spät hätte die alte Uhr jetzt gezeigt
        int64_t expectedUs = s_preSyncEpochUs + (esp_timer_get_time() - s_preSyncMonoUs);
        driftMs = (int32_t)((newUs - expectedUs) / 1000);
        hasDrift = true;
    }
    s_preSyncEpochUs = 0;
    postMsg(MSG_NTP_SYNCED, hasDrift, driftMs);
}

// Initialisiert den WiFi-Controller einmalig: Zeitzone, DNS, Webserver, Event-Handler
void initWiFiController(const SystemSettings& settings, const std::vector<Route>& routes, WiFiTestTracker& tracker) {
    serialPrint("Initializing WiFi controller");
    serialPrintf("Internal SSID: %s", settings.internalSSID);
    serialPrintf("External SSID: %s", settings.externalSSID);

    g_systemSettings = &settings;
    g_routes = routes;
    g_wifiTracker = &tracker;

    s_msgQueue = xQueueCreate(WIFI_MSG_QUEUE_LEN, sizeof(WifiMsg));
    loadNetLast(s_netLast);

    // Zeitzone: Mitteleuropäische Zeit mit Sommerzeit; NTP-Server aus den Einstellungen (Komma-Liste)
    applyNtpServer();
    sntp_set_time_sync_notification_cb(ntpSyncCallback);
    WiFi.onEvent(WiFiEvent);
    WiFi.persistent(false); // keine Credentials in NVS speichern
    WiFi.setSleep(false);   // sleep=aus: bessere Empfangsqualität (Testergebnis)
    // Nach Deep Sleep den gemerkten Kanal nehmen, sonst (Einschalten/Reset) neu scannen
    bool fromDeepSleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
    if(fromDeepSleep && (s_cachedChannel == 1 || s_cachedChannel == 6 || s_cachedChannel == 11)) {
        s_wifiChannel = s_cachedChannel;
        serialPrintf("WiFi: Kanal %d aus RTC-Speicher (kein Scan)", s_wifiChannel);
    } else {
        s_wifiChannel = bestChannel();
        s_cachedChannel = s_wifiChannel;
    }
    WiFi.mode(WIFI_MODE_NULL);

    setUpDNSServer(dnsServer, localIP);
    setUpWebserver(server, localIP, g_routes);

    serialPrint("WiFi controller initialized");
}

// Angemeldete Anfrage über das Heimnetz (aus dem async_tcp-Task): Der Hotspot wird dann nicht mehr gebraucht
void noteHomeAuthorizedUse() {
    s_homeAuthUse = true;
}

// Hotspot der Sitzung wieder öffnen (war wegen Bedienung übers Heimnetz zu), auf seinem bisherigen Kanal —
// das Heimnetz bleibt verbunden. Danach schließt er sich in dieser Sitzung nicht mehr von selbst.
// why = Anlass fürs serielle Log
static void sessionApReopen(const char* why) {
    s_sessionAp = true;
    s_apKeep = true;
    const wifi_mode_t m = WiFi.getMode();
    const bool staOn = m == WIFI_MODE_STA || m == WIFI_MODE_APSTA;
    logEventf(Ev::HOTSPOT_BACK, "Hotspot on again (%s)", why);
    sessionApUp(staOn && WiFi.status() == WL_CONNECTED ? currentChannel() : s_sessionApCh, staOn);
}

// Hotspot schließen, sobald er überflüssig ist: Sitzung mit verbundenem Heimnetz, die Lampe wurde angemeldet
// darüber bedient und niemand hängt am Hotspot. Die Sitzung (Heimnetz-Zugang, Abschaltregeln) läuft weiter.
static void homeApLoop() {
    if(!s_session || !s_sessionAp || s_apKeep || !s_homeAuthUse || s_homePhase != HOME_UP || s_toolActive)
        return;
    if(WiFi.getMode() != WIFI_MODE_APSTA || WiFi.status() != WL_CONNECTED || WiFi.softAPgetStationNum() > 0)
        return;
    logEventf(Ev::HOTSPOT_OFF_HOME_USE, "Hotspot off: used via home network");
    s_sessionAp = false;
    dnsServer.stop();
    WiFi.mode(WIFI_MODE_STA);
}

// Läuft in der Hauptschleife: Events, DNS-Anfragen, Auto-Start/Stop, Telemetrie, Reconnect
void wifiLoop() {
    processWifiEvents();
    dropStaAfterSync();
    dropStaAfterFail();
    homeLoop();
    homeApLoop();
    wifiToolsLoop();
    handleClientRequests();
    checkWifiStart();
    checkWifiStop();
    updateTelemetryWiFiStatus();

    // WLAN-Status jede Minute auf Serial (Debug), nur bei laufendem WLAN
    static unsigned long lastStatusMs = 0;
    if(isWiFiActive() && isTimeForAction(&lastStatusMs, 60000)) {
        uint8_t primaryCh = 0;
        wifi_second_chan_t secondCh;
        esp_wifi_get_channel(&primaryCh, &secondCh);
        wifi_country_t country = {};
        esp_wifi_get_country(&country);
        char cc[3] = {country.cc[0], country.cc[1], '\0'}; // cc ist nicht null-terminiert
        serialPrintf("WiFi: mode=%d ch=%u IP=%s clients=%d txpwr=%d country=%s", (int)WiFi.getMode(), (unsigned)primaryCh,
                     WiFi.softAPIP().toString().c_str(), (int)WiFi.softAPgetStationNum(), (int)WiFi.getTxPower(), cc);
    }
}

// Verarbeitet DNS-Anfragen für das Captive-Portal (nur im AP- oder APSTA-Modus)
void handleClientRequests() {
    static unsigned long lastDnsProcessMs = 0;
    if(!isTimeForAction(&lastDnsProcessMs, DNS_INTERVAL))
        return;

    wifi_mode_t currentMode = WiFi.getMode();
    if(currentMode == WIFI_MODE_AP || currentMode == WIFI_MODE_APSTA) {
        dnsServer.processNextRequest();
    }
}

static unsigned long s_wifiStopTimerMs = 0;

// Hotspot-Bedienzeit: letzte echte Web-Anfrage (Seite laden, Einstellungen lesen/speichern).
// Wird aus dem async_tcp-Task geschrieben; 32-Bit-Zugriffe sind auf dem ESP32 atomar.
// Die Laufzeit ohne Bedienung steht in SystemSettings::apTimeoutMin (0 = unbegrenzt).
static volatile unsigned long s_lastWebActivityMs = 0;

// Merkt sich eine echte Bedienung der Weboberfläche (verlängert die Hotspot-Laufzeit)
void noteWebActivity() {
    s_lastWebActivityMs = millis();
}

// Beendet die Bediensitzung und schaltet den Hotspot ab: AP → WLAN aus, APSTA → STA. Das Heimnetz geht mit aus
// (Heimnetz-Zugang endet mit der Sitzung), außer keepSta (Hotspot-Neustart) oder ein Zeitabgleich läuft noch — der
// darf fertig werden und trennt danach selbst. Eine laufende Suche der Sitzung wird abgebrochen. Wartet eine
// TSF-Erfassung (während der Sitzung zurückgestellt), wird nur getrennt (Funkteil bleibt an, Kanalwechsel möglich);
// dropStaAfterSync() schaltet ab, sobald sie bzw. ein WLAN-Werkzeug fertig ist.
// ev = Ereignistyp, text = Meldung fürs serielle Log
static void apOff(Ev ev, const char* text, bool keepSta = false) {
    if(!s_session)
        return;
    logEventf(ev, "%s", text); // Typ ins Ereignisprotokoll, Text seriell
    s_session = false;
    const HomePhase phase = s_homePhase;
    s_homePhase = HOME_IDLE;
    if(phase == HOME_PROBE || phase == HOME_SCAN) {
        esp_wifi_scan_stop();
        WiFi.scanDelete();
    }
    dnsServer.stop();
    const wifi_mode_t mode = WiFi.getMode();
    if(mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA) {
        WiFi.mode(WIFI_MODE_NULL);
        tsfCancelCapture(); // zurückgestellte Erfassung bräuchte das Funkteil — es ist jetzt aus
        return;
    }
    WiFi.mode(WIFI_MODE_STA);
    if(s_syncInProgress && s_syncOfSession && !keepSta)
        s_syncInProgress = false; // NTP-Versuch der Sitzung endet mit ihr (nächster Abgleich nach dem Intervall)
    if(keepSta || s_syncInProgress || s_syncFailPending || !g_systemSettings->homeWithHotspot)
        return;
    if(phase == HOME_PROBE || phase == HOME_SCAN) { // nur gesucht, nichts verbunden
        WiFi.mode(WIFI_MODE_NULL);
        tsfCancelCapture();
        return;
    }
    s_dropEv = Ev::STA_OFF_WITH_HOTSPOT;
    s_dropStaPending = true; // dropStaAfterSync() trennt, sobald TSF-Erfassung/Werkzeug fertig sind
    if(isTsfCaptureBusy())
        WiFi.disconnect(false); // verbunden dürfte die Erfassung den Kanal nicht wechseln
}

// Schaltet nur das Heimnetz ab: APSTA → AP (Hotspot bleibt), STA → WLAN aus. Ohne STA nichts.
// ev = Ereignistyp, text = Meldung fürs serielle Log
static void staOff(Ev ev, const char* text) {
    wifi_mode_t mode = WiFi.getMode();
    if(mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA)
        return;
    logEventf(ev, "%s", text);
    g_wifiTracker->staConfigValid = false;
    s_syncInProgress = false;
    if(s_homePhase == HOME_PROBE || s_homePhase == HOME_SCAN) {
        esp_wifi_scan_stop();
        WiFi.scanDelete();
    }
    s_homePhase = HOME_IDLE;
    WiFi.mode(mode == WIFI_MODE_APSTA ? WIFI_MODE_AP : WIFI_MODE_NULL);
    restoreApTxPower();
}

// Darf die Lampe über das Heimnetz bedient werden? Nur mit eingeschaltetem „Heimnetz mit dem Hotspot“ und
// solange die Bediensitzung läuft (aus jedem Task erlaubt: zwei bool)
bool homeAccessAllowed() {
    return g_systemSettings != nullptr && g_systemSettings->homeWithHotspot && s_session;
}

// Merkt sich eine Anfrage über das Heimnetz (auch automatische Abfragen der offenen Seite)
void noteHomeRequest() {
    s_lastHomeRequestMs = millis();
    s_homeRequestSeen = true;
}

// Gab es in der letzten Minute eine Anfrage über das Heimnetz? Erst den Zeitstempel lesen, dann millis()
// (wird aus dem async_tcp-Task geschrieben — andersherum könnte die Differenz unter 0 laufen)
static bool homeClientActive() {
    unsigned long lastHomeMs = s_lastHomeRequestMs;
    return s_homeRequestSeen && millis() - lastHomeMs < STOP_WIFI_AFTER_MS;
}

// Automatisches Abschalten — Bediensitzung und Heimnetz getrennt, jeweils nach eigenen Regeln:
// Sitzung (Hotspot samt Heimnetz-Zugang): nach apTimeoutMin ohne Bedienung oder STOP_WIFI_AFTER_MS (1 min) ohne Gerät (am Hotspot oder mit
//          Anfragen über das Heimnetz); apTimeoutMin = 0 → bleibt an, bis er von Hand ausgeschaltet wird.
//          Mit ihm geht das Heimnetz aus (apOff).
// Heimnetz: nach STA_SYNC_TIMEOUT_MS ohne abgeschlossenen Abgleich (Erfolg trennt dropStaAfterSync(), beim
//          Heimnetz-Zugang bleibt es verbunden).
void checkWifiStop() {
    wifi_mode_t mode = WiFi.getMode();
    bool apOn = s_session; // Bediensitzung (zählt auch während der Suche vor dem Hotspot-Start)
    bool staOn = (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA);

    // --- Hotspot ---
    unsigned long apTimeoutMs = (unsigned long)g_systemSettings->apTimeoutMin * 60UL * 1000UL;
    bool homeClient = homeClientActive();
    // Während Suche/Test/Optimierung nie: das Gerät, das sie gestartet hat, kann dabei kurz getrennt sein
    // (Hotspot folgt dem Kanal des Heimnetzes) und holt das Ergebnis danach ab
    if(apOn && (hasWifiClients() || homeClient))
        s_sessionHadClient = true; // ab jetzt kein Komet mehr, auch wenn das Gerät geht (die 1 min läuft dunkel)
    if(!apOn || apTimeoutMs == 0 || hasWifiClients() || homeClient || s_toolActive) {
        s_wifiStopTimerMs = millis();
    } else if(isTimeForAction(&s_wifiStopTimerMs, STOP_WIFI_AFTER_MS)) {
        apOff(Ev::HOTSPOT_OFF_NO_CLIENT, "Hotspot off: no client");
    }
    // Ohne Bedienung → aus, auch wenn noch ein Gerät verbunden ist (Handys bleiben oft im Hintergrund
    // verbunden; sonst liefe der Hotspot ewig und verhinderte den Deep Sleep)
    // Erst den Zeitstempel lesen, dann millis(): noteWebActivity() schreibt ihn aus dem async_tcp-Task (beim
    // Upload alle 64 KB). Andersherum könnte er zwischen beiden Lesezugriffen neuer als „jetzt“ werden — die
    // Differenz liefe unter 0, als unsigned riesig, und der Hotspot ginge mitten im Upload aus.
    unsigned long lastActivityMs = s_lastWebActivityMs;
    if(apOn && apTimeoutMs > 0 && !s_toolActive && millis() - lastActivityMs >= apTimeoutMs) {
        apOff(Ev::HOTSPOT_OFF_IDLE, "Hotspot off: idle timeout");
    }

    // --- Heimnetz: Zeitlimit eines laufenden Abgleichs ---
    // Nicht während WLAN-Suche/-Test und nicht, solange nach Erfolg noch der TSF-Snapshot läuft
    if(staOn && s_syncInProgress && !s_toolActive && !s_dropStaPending && !s_syncFailPending && !isTsfCaptureBusy()
       && millis() - s_staStartMs >= STA_SYNC_TIMEOUT_MS) {
        syncFailed(Ev::STA_FAILED_SYNC_TIMEOUT, "STA failed: sync timeout");
    }
}

// Läuft gerade eine Suche oder Anmeldung der Sitzung? (WLAN-Werkzeuge warten dann)
static bool homeBusy() {
    return s_homePhase == HOME_PROBE || s_homePhase == HOME_SCAN || s_homePhase == HOME_CONNECT;
}

// Hotspot der Sitzung starten, falls er noch nicht läuft (ch = Kanal; mit Heimnetz der des Routers).
// withSta = Heimnetz-Schnittstelle bleibt an (APSTA). Ohne Hotspot in der Sitzung nur den Modus setzen.
static void sessionApUp(uint8_t ch, bool withSta) {
    const wifi_mode_t m = WiFi.getMode();
    const bool apOn = m == WIFI_MODE_AP || m == WIFI_MODE_APSTA;
    if(!s_sessionAp) {
        WiFi.mode(withSta ? WIFI_MODE_STA : WIFI_MODE_NULL);
        return;
    }
    WiFi.mode(withSta ? WIFI_MODE_APSTA : WIFI_MODE_AP);
    if(apOn)
        return;
    startAccessPoint(withSta ? "APSTA" : "AP", ch);
    s_sessionApCh = ch;
    startCaptivePortal();
    serialPrintf("AP aktiv — SSID: '%s'  IP: %s  mode=%d  ch=%u", g_systemSettings->internalSSID,
                 WiFi.softAPIP().toString().c_str(), (int)WiFi.getMode(), (unsigned)currentChannel());
}

// Sucht in den Scan-Ergebnissen (found Einträge) das Heimnetz, sonst das Ersatz-WLAN — je das stärkste Signal.
// Rückgabe: Index in den Ergebnissen (-1 = keins); idx = 0 Heimnetz, 1 Ersatz-WLAN
static int pickHomeNetwork(int found, uint8_t& idx) {
    const char* names[2] = {g_systemSettings->externalSSID, g_systemSettings->externalSSID2};
    for(uint8_t k = 0; k < 2; k++) {
        if(names[k][0] == '\0')
            continue;
        int best = -1;
        for(int i = 0; i < found; i++)
            if(WiFi.SSID(i) == names[k] && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)))
                best = i;
        if(best >= 0) {
            idx = k;
            return best;
        }
    }
    return -1;
}

// Startet die Suche der Sitzung: ch = Kanal für die Probe (0 = unbekannt), fullScan = danach (bzw. ohne Kanal
// gleich) auf allen Kanälen suchen — nur vor dem Hotspot-Start, danach darf der Kanal nicht mehr wechseln
static void homeFindStart(uint8_t ch, bool fullScan) {
    s_homeFullScan = fullScan;
    s_homePhaseMs = millis();
    s_homeScanTryMs = millis();
    if(ch >= 1 && ch <= 13) {
        serialPrintf("Heimnetz: Probe auf Kanal %u", (unsigned)ch);
        s_homeScanCh = ch;
        WiFi.scanNetworks(true, false, false, HOME_PROBE_MS_PER_CHAN, ch);
        s_homePhase = HOME_PROBE;
    } else if(fullScan) {
        serialPrint("Heimnetz: Suche auf allen Kanälen");
        s_homeScanCh = 0;
        WiFi.scanNetworks(true, false, false, HOME_SCAN_MS_PER_CHAN);
        s_homePhase = HOME_SCAN;
    } else {
        homeStop(Ev::STA_HOME_NOT_FOUND, "STA home not found, hotspot only", 0);
    }
}

// Gefunden: Hotspot auf dem Kanal des Routers starten (falls noch nicht) und gezielt anmelden — mit Kanal und
// Router-Adresse, ohne Suche und ohne Wiederholungen der Bibliothek
static void homeConnect(uint8_t idx, uint8_t ch, const uint8_t* bssid) {
    sessionApUp(ch, true);
    const bool fb = idx == 1;
    const char* ssid = fb ? g_systemSettings->externalSSID2 : g_systemSettings->externalSSID;
    const char* pw = fb ? g_systemSettings->externalPW2 : g_systemSettings->externalPW;
    s_staIdx = idx;
    logEventf(fb ? Ev::STA_CONNECT_FALLBACK : Ev::STA_CONNECT, "STA connect%s: %s (ch %u)", fb ? " (fallback)" : "",
              ssid, (unsigned)ch); // SSID nur seriell
    applyStaRadio(g_systemSettings->txPower, g_systemSettings->staBandwidth);
    WiFi.setAutoReconnect(false);
    s_lastDisconnectReason = 0;
    WiFi.begin(ssid, pw[0] ? pw : nullptr, ch, bssid);
    s_homePhase = HOME_CONNECT;
    s_homePhaseMs = millis();
}

// Heimnetz der Sitzung aufgeben: bis zum nächsten Knopfdruck nur der Hotspot (bzw. dessen Start, falls die Suche
// nichts fand: dann auf s_wifiChannel). reason = Trennungsgrund fürs serielle Log (0 = keiner)
static void homeStop(Ev ev, const char* text, uint8_t reason) {
    if(s_homePhase == HOME_PROBE || s_homePhase == HOME_SCAN) {
        esp_wifi_scan_stop();
        WiFi.scanDelete();
    }
    s_homePhase = HOME_IDLE;
    s_syncInProgress = false;
    g_wifiTracker->staConfigValid = false;
    s_homeResult = ev == Ev::STA_HOME_NOT_FOUND ? HOME_ST_NOT_FOUND
                   : ev == Ev::STA_HOME_FAILED  ? HOME_ST_FAILED
                   : ev == Ev::STA_HOME_LOST    ? HOME_ST_LOST
                                                : HOME_ST_OFF;
    s_homeResultReason = reason;
    logEventf(ev, text, (unsigned)reason);
    if(s_session && !s_sessionAp) {
        // Hotspot war wegen Bedienung übers Heimnetz zu: wieder an, sonst wäre die Lampe nicht mehr erreichbar
        s_sessionAp = true;
        s_apKeep = true;
        logEventf(Ev::HOTSPOT_BACK, "Hotspot on again (home gone)");
        sessionApUp(s_sessionApCh ? s_sessionApCh : s_wifiChannel, false);
        restoreApTxPower();
        return;
    }
    sessionApUp(s_wifiChannel, false); // Heimnetz-Schnittstelle aus: unverbunden störte sie die Anmeldung am Hotspot
    restoreApTxPower();
}

// Schrittweise Suche und Anmeldung der Sitzung (blockiert nie). Während eines WLAN-Werkzeugs ruht sie.
static void homeLoop() {
    if(!homeBusy() || s_toolActive)
        return;
    const unsigned long elapsed = millis() - s_homePhaseMs;
    if(s_homePhase == HOME_CONNECT) {
        // Erfolg meldet MSG_GOT_IP (→ HOME_UP); Ablehnungen kommen als Trennung (handleStaDisconnected)
        if(elapsed >= HOME_CONNECT_MS)
            homeStop(Ev::STA_HOME_FAILED, "STA home failed (reason %u), hotspot only", s_lastDisconnectReason);
        return;
    }
    const int n = WiFi.scanComplete();
    if(n == WIFI_SCAN_RUNNING && elapsed < HOME_SCAN_TIMEOUT_MS)
        return;
    // Suche ließ sich nicht starten (Treiber kurz beschäftigt, etwa nach abgebrochenem Verbinden): erneut versuchen
    if(n == WIFI_SCAN_FAILED && elapsed < HOME_SCAN_RETRY_MS) {
        if(millis() - s_homeScanTryMs >= 100) {
            s_homeScanTryMs = millis();
            WiFi.scanNetworks(true, false, false,
                              s_homeScanCh ? HOME_PROBE_MS_PER_CHAN : HOME_SCAN_MS_PER_CHAN, s_homeScanCh);
        }
        return;
    }
    uint8_t idx = 0, ch = 0, bssid[6] = {};
    const int hit = n > 0 ? pickHomeNetwork(n, idx) : -1;
    if(hit >= 0) {
        ch = (uint8_t)WiFi.channel(hit);
        memcpy(bssid, WiFi.BSSID(hit), 6);
    }
    serialPrintf("Heimnetz: %s %d Netze, %s", s_homePhase == HOME_PROBE ? "Probe" : "Suche", n,
                 hit >= 0 ? "gefunden" : "nicht gefunden");
    if(n == WIFI_SCAN_RUNNING)
        esp_wifi_scan_stop();
    WiFi.scanDelete();
    if(hit >= 0)
        homeConnect(idx, ch, bssid);
    else if(s_homePhase == HOME_PROBE && s_homeFullScan)
        homeFindStart(0, true);
    else
        homeStop(Ev::STA_HOME_NOT_FOUND, "STA home not found, hotspot only", 0);
}

// Heimnetz-Verbindung gerade aktiv (STA oder APSTA) — während eines Zeitabgleichs, Tests oder solange der Hotspot läuft
bool isStaActive() {
    wifi_mode_t mode = WiFi.getMode();
    return mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA;
}

// Ergebnis des letzten Abgleich-Versuchs (true = NTP hat geantwortet)
bool lastSyncOk() {
    return s_lastSyncOk;
}

// Restzeit bis zum nächsten automatischen Abgleich in ms (für die Statusanzeige):
// 0 = läuft gerade, -1 = kein Heimnetz eingetragen
long msUntilNextSync() {
    // g_systemSettings == nullptr: vor initWiFiController()
    if(g_systemSettings == nullptr || strlen(g_systemSettings->externalSSID) == 0)
        return -1;
    if(isStaActive())
        return 0;
    unsigned long elapsed = millis() - s_syncTimerMs;
    unsigned long interval = nextSyncIntervalMs();
    return elapsed >= interval ? 0 : (long)(interval - elapsed);
}

// Wartezeit bis zum nächsten automatischen Zeitabgleich: nach Erfolg syncIntervalMin, nach einem
// Fehlschlag syncRetryMin. Ohne eingetragenes Heimnetz gibt es nichts zu wiederholen → syncIntervalMin.
// Auch der Deep Sleep schläft höchstens so lange (sleep_manager.cpp).
// Nach dem Einschalten ohne erfolgreichen Abgleich (Uhr nur aus dem NVS): gestaffelt 1, 2, 5, 10, 30 min
// (höchstens syncRetryMin), damit ein gleichzeitig neu startender Router die Uhr bald stellen kann.
unsigned long nextSyncIntervalMs() {
    if(g_systemSettings == nullptr) // vor initWiFiController
        return (unsigned long)DEFAULT_SYNC_INTERVAL_MIN * 60UL * 1000UL;
    bool retry = !s_lastSyncOk && strlen(g_systemSettings->externalSSID) > 0;
    uint16_t minutes = retry ? g_systemSettings->syncRetryMin : g_systemSettings->syncIntervalMin;
    if(retry && !clockSyncedSincePowerOn()) {
        const uint8_t steps = sizeof(POWER_ON_BACKOFF_MIN) / sizeof(POWER_ON_BACKOFF_MIN[0]);
        const uint8_t fails = clockSyncFailsSincePowerOn();
        uint8_t idx = fails == 0 ? 0 : fails - 1;
        if(idx >= steps)
            idx = steps - 1;
        if(POWER_ON_BACKOFF_MIN[idx] < minutes)
            minutes = POWER_ON_BACKOFF_MIN[idx];
    }
    return (unsigned long)minutes * 60UL * 1000UL;
}

// Einziger Zeitgeber für den Zeitabgleich übers Heimnetz — unabhängig vom Hotspot. Gezählt wird ab
// dem Ende der letzten Heimnetz-Phase (STA aus); nach nextSyncIntervalMs() folgt ein neuer Versuch:
// WLAN aus → nur STA starten, Hotspot läuft → STA dazuschalten (APSTA). Während WLAN-Suche/-Test ruht er.
void checkWifiStart() {
    // Bediensitzung: Abgleich wartet bis zu ihrem Ende — eine Suche verließe den Hotspot-Kanal. Der Zeitgeber läuft
    // weiter, ein überfälliger Abgleich startet gleich danach. Mit Heimnetz-Zugang fragt GOT_IP NTP ohnehin.
    if(s_session)
        return;
    if(isStaActive() || s_toolActive || strlen(g_systemSettings->externalSSID) == 0) {
        s_syncTimerMs = millis();
        return;
    }
    if(!isTimeForAction(&s_syncTimerMs, nextSyncIntervalMs()))
        return;

    startWifi(false); // nur Heimnetz; ein laufender Hotspot bleibt unberührt
}

// Zeitpunkt (millis) des letzten erfolgreichen NTP-Syncs; nur im Hauptthread (processWifiEvents) gesetzt.
// Eigenes Flag, weil sntp_get_sync_status() COMPLETED nur einmal meldet und danach auf RESET fällt.
static unsigned long s_lastNtpSyncMs = 0;

#define NTP_STALE_AFTER_MS (24UL * 60UL * 60UL * 1000UL)   // älter als 24 h → NTP-Zeit gilt als veraltet
#define NTP_SAVE_INTERVAL_MS (30UL * 60UL * 1000UL)        // NVS-Zeitstempel nur alle 30 min (schont den Flash)

// Prüft einmal pro Minute, ob der letzte NTP-Sync noch frisch ist (< 24 h), und sichert
// alle 30 Minuten die aktuelle Zeit in NVS. clockSynced wird sonst nur im NTP-Callback-Zweig gesetzt.
void updateTelemetryWiFiStatus() {
    static unsigned long lastRunMs = 0;
    static unsigned long lastSaveMs = 0;
    if(!isTimeForAction(&lastRunMs, 1 * 60 * 1000))
        return;

    g_wifiTracker->lastTestTime = millis();
    if(g_wifiTracker->clockSynced) {
        if(millis() - s_lastNtpSyncMs >= NTP_STALE_AFTER_MS) {
            // Kein Sync seit 24 h: NTP-Status zurücknehmen (TSF-/RDS-Fallback darf wieder greifen)
            g_wifiTracker->clockSynced = false;
            logEventf(Ev::NTP_STALE, "NTP stale");
        } else if(isTimeForAction(&lastSaveMs, NTP_SAVE_INTERVAL_MS)) {
            saveLastKnownTime(time(NULL)); // Zeitstempel für Neustart-Restore sichern
        }
    }
}

// Startet den DNS-Server fürs Captive-Portal und den 1-min-Abschalttimer (nach dem AP-Start aufrufen)
static void startCaptivePortal() {
    dnsServer.start(53, "*", localIP);
    s_wifiStopTimerMs = millis();
    s_lastWebActivityMs = millis(); // Hotspot-Laufzeit (apTimeoutMin) beginnt mit dem Hotspot-Start
}

// withAP=true  → Hotspot (Weboberfläche erreichbar). Mit eingetragenem Heimnetz wird es gleich mit verbunden
//                (APSTA, Heimnetz-Zugang); läuft es schon, bleibt es.
// withAP=false → Heimnetz für den NTP-Abgleich (nur mit eingetragenem WLAN); läuft der Hotspot, wird es APSTA.
// Läuft der gewünschte Modus schon, passiert nichts.
void startWifi(bool withAP, bool byButton) {
    const SystemSettings* s = g_systemSettings;
    wifi_mode_t mode = WiFi.getMode();
    bool apOn = (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA);
    bool staOn = (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA);

    if(withAP) {
        if(s_session) {
            s_sessionByButton = s_sessionByButton || byButton; // Knopf in laufender Sitzung: Komet, falls noch niemand da war
            if(byButton) {
                // Langer Druck bei laufendem WLAN: kurzer Komet als Bestätigung (sonst sähe man nichts),
                // Hotspot-Laufzeit und „1 min ohne Gerät“ beginnen neu
                s_wifiConfirmStartMs = millis();
                s_wifiConfirmOn = true;
                s_wifiStopTimerMs = millis();
                s_lastWebActivityMs = millis();
                serialPrint("WLAN läuft schon: kurzer Komet");
            }
            // Hotspot zu (Bedienung übers Heimnetz): wer ihn ausdrücklich startet, will ihn (bleibt bis zum Ende an)
            if(!s_sessionAp)
                sessionApReopen(byButton ? "long press" : "request");
            return;
        }
        // Neue Bediensitzung. Eine Beacon-Erfassung von vorher (Kanalwechsel!) abbrechen, ihre Aufträge verwerfen.
        tsfCancelCapture();
        s_session = true;
        s_sessionAp = true;
        s_homeAuthUse = false;
        s_apKeep = false;
        s_sessionByButton = byButton;
        s_sessionHadClient = false;
        s_homePhase = HOME_IDLE;
        s_homeResult = HOME_ST_OFF;
        s_homeResultReason = 0;
        s_homeRequestSeen = false;
        s_wifiStopTimerMs = millis();   // „1 min ohne Gerät“ und Laufzeit zählen ab dem Knopfdruck
        s_lastWebActivityMs = millis();
        const bool homeAccess = s->homeWithHotspot && s->externalSSID[0] != '\0' && !s_toolActive;
        const bool staConnected = staOn && WiFi.status() == WL_CONNECTED;
        if(!homeAccess) {
            // Ohne Heimnetz-Zugang: Hotspot sofort. Ein verbundener Abgleich darf fertig werden und trennt danach;
            // einer im Verbindungsaufbau wird abgebrochen (seine Suche verließe den Hotspot-Kanal)
            if(staOn && !staConnected && !s_toolActive) {
                WiFi.disconnect(false);
                s_syncInProgress = false;
                staOn = false;
            }
            logEventf(staOn ? Ev::HOTSPOT_STARTED_STA_STAYS : Ev::HOTSPOT_STARTED, "Hotspot started%s",
                      staOn ? " (STA stays)" : "");
            sessionApUp(staConnected ? currentChannel() : s_wifiChannel, staOn);
        } else if(staConnected) {
            // Ein Abgleich ist gerade verbunden: Sitzung übernimmt die Verbindung, Hotspot auf deren Kanal
            logEventf(Ev::HOTSPOT_STARTED_STA_STAYS, "Hotspot started (STA stays)");
            s_dropStaPending = false;
            s_syncFailPending = false;
            sessionApUp(currentChannel(), true);
            s_homePhase = HOME_UP;
        } else {
            // Erst den Router suchen, dann den Hotspot auf dessen Kanal starten (homeLoop)
            logEventf(Ev::HOTSPOT_STARTED_WITH_STA, "Hotspot + STA started");
            s_dropStaPending = false;
            s_syncFailPending = false;
            if(staOn) {
                // Laufender Abgleich-Versuch: die Sitzung übernimmt (nach ihr neuer Versuch). Nur trennen reicht
                // nicht — der Treiber bleibt kurz „im Verbindungsaufbau“ und lehnt jede Suche ab; also neu starten.
                WiFi.disconnect(false);
                WiFi.mode(WIFI_MODE_NULL);
                s_syncInProgress = false;
            }
            WiFi.mode(WIFI_MODE_STA);
            homeFindStart(s_netLast.staCh, true);
        }
    } else {
        if(staOn || s_session || strlen(s->externalSSID) == 0)
            return; // läuft schon, Sitzung (Abgleich wartet bis zu ihrem Ende) bzw. kein Heimnetz eingetragen
        if(apOn)
            logEventf(Ev::STA_STARTED_HOTSPOT_STAYS, "STA started (sync, hotspot stays)");
        else
            logEventf(Ev::WIFI_STARTED_STA, "WiFi started (STA sync)");
        WiFi.mode(apOn ? WIFI_MODE_APSTA : WIFI_MODE_STA);
        beginSta(0); // Fallback-WLAN übernimmt handleStaDisconnected() nach staRetries Wiederholungen
    }

    // server.begin() nur beim ersten Mal aufrufen — AsyncWebServer unterstützt kein Neustart
    if(!serverStarted) {
        server.begin();
        serverStarted = true;
    }
}

// Schaltet den Hotspot ab (Drehknopf); das Heimnetz geht mit aus, außer ein Zeitabgleich läuft noch
void stopAccessPoint() {
    apOff(Ev::HOTSPOT_OFF_USER, "Hotspot off (user action)");
}

// Startet den Hotspot neu (z. B. nach geändertem Hotspot-Namen/-Passwort), nur wenn er gerade läuft;
// das Heimnetz bleibt verbunden
void restartAccessPoint() {
    if(!s_session)
        return;
    apOff(Ev::HOTSPOT_RESTART_SETTINGS, "Hotspot restart (settings)", true);
    startWifi(true);
}

// Uhr wurde ohne NTP gültig gestellt (Uhrzeit vom Gerät): wie bei RDS/TSF den Erfolgszeitpunkt merken
void markClockValid() {
    g_wifiTracker->lastSucceededTestTime = millis();
}

// Abgleich von Hand („Jetzt synchronisieren → von NTP“): Heimnetz verbinden, falls es nicht schon läuft —
// NTP startet dann bei GOT_IP. Ist es schon verbunden, nur die NTP-Abfrage neu starten. Scheitert NTP, läuft
// wie immer der TSF-Fallback. Der Hotspot bleibt an; die Oberfläche fragt das Ergebnis über
// /get_system_info (clock) ab.
void requestTimeSync() {
    if(g_wifiTracker->staConfigValid) {
        syncTimeWithNTP();
    } else if(s_session) {
        // Sitzung ohne Heimnetz: Verbinden hieße suchen (Hotspot-Kanal!) — Abgleich erst nach der Sitzung
        serialPrint("NTP: kein Heimnetz in der Sitzung, Abgleich nach dem Hotspot");
    } else {
        startWifi(false); // Heimnetz verbinden, NTP startet bei GOT_IP (ohne eingetragenes Heimnetz: nichts)
    }
}

// Heimnetz in der laufenden Sitzung (neu) verbinden: nur auf dem Kanal, auf dem der Hotspot schon sendet
// (Probe, keine Suche auf allen Kanälen — der Hotspot-Kanal darf sich nicht ändern)
static void homeReconnectOnApChannel() {
    if(!holdSta() || s_toolActive || homeBusy() || s_homePhase == HOME_UP)
        return;
    homeFindStart(currentChannel(), false);
}

// Einstellung „Heimnetz mit Hotspot“ geändert. Eingeschaltet während einer Sitzung: Heimnetz auf dem Kanal des
// Hotspots verbinden (falls dort zu hören). Ausgeschaltet: ein bestehendes Heimnetz neben dem Hotspot trennen —
// außer ein Abgleich läuft (der trennt danach selbst), sonst über dropStaAfterSync() (wartet auf
// TSF-Erfassung/Werkzeug).
void homeWithHotspotChanged() {
    if(g_systemSettings->homeWithHotspot) {
        homeReconnectOnApChannel();
        return;
    }
    if(homeBusy()) { // Suche oder Anmeldung läuft gerade: abbrechen
        homeStop(Ev::STA_OFF_SETTING, "STA off (setting)", 0);
        return;
    }
    if(s_session && !s_sessionAp)
        sessionApReopen("setting"); // ohne Heimnetz-Zugang ginge die Sitzung sonst nur noch übers Heimnetz — gesperrt
    if(WiFi.getMode() != WIFI_MODE_APSTA)
        return;
    if(s_syncInProgress || s_syncFailPending || s_dropStaPending)
        return;
    s_dropEv = Ev::STA_OFF_SETTING;
    s_dropStaPending = true;
}

// Startet einen neuen Abgleich mit den (geänderten) Heimnetz-Daten; der Hotspot bleibt unberührt. Während einer
// Sitzung wird stattdessen nur auf dem Kanal des Hotspots neu verbunden (Abgleich folgt bei GOT_IP) — läuft ihr
// Hotspot noch nicht (Suche nach dem Knopfdruck), beginnt die Suche mit den neuen Daten von vorn.
void restartStaSync() {
    const wifi_mode_t m = WiFi.getMode();
    const bool apUp = m == WIFI_MODE_AP || m == WIFI_MODE_APSTA;
    staOff(Ev::STA_RESTART_SETTINGS, "STA restart (settings)");
    if(!s_session) {
        startWifi(false);
        return;
    }
    if(apUp) {
        homeReconnectOnApChannel();
    } else if(holdSta()) {
        WiFi.mode(WIFI_MODE_STA);
        homeFindStart(s_netLast.staCh, true);
    } else {
        sessionApUp(s_wifiChannel, false);
    }
}

// Stoppt alle WiFi-Dienste (AP, STA, DNS)
void stopWifi() {
    serialPrint("stopWifi: Stopping all WiFi services");
    if(!isWiFiActive()) {
        serialPrint("WiFi is not active. Nothing to stop.");
        return;
    }
    logEventf(Ev::WIFI_STOPPED, "WiFi stopped");

    dnsServer.stop();
    if(s_homePhase == HOME_PROBE || s_homePhase == HOME_SCAN)
        esp_wifi_scan_stop();
    WiFi.mode(WIFI_MODE_NULL);
    s_session = false;
    s_homePhase = HOME_IDLE;
    s_syncInProgress = false;
    s_dropStaPending = false;

    serialPrint("stopWifi: All WiFi services stopped");
}

// Blinkmuster der Status-LED je WLAN-Zustand: 0 = WLAN aus (langsam blinken), 1 = nur Heimnetz (STA),
// 2 = nur Hotspot (AP), 3 = Heimnetz und Hotspot (APSTA)
uint8_t wifiStatusBlinkCount() {
    switch(WiFi.getMode()) {
    case WIFI_MODE_STA:
        return 1;
    case WIFI_MODE_AP:
        return 2;
    case WIFI_MODE_APSTA:
        return 3;
    default:
        return 0;
    }
}

// Per langem Knopfdruck gestartete Sitzung, und in ihr war noch nie ein Gerät da — weder am Hotspot noch über das
// Heimnetz (Lampe zeigt dann die Warte-Animation; Drehen/Drücken bricht sie ab und schaltet den Hotspot samt
// Heimnetz-Zugang aus). Geht ein Gerät wieder, bleibt der Hotspot noch 1 min an (checkWifiStop), aber ohne Komet.
bool isApWaitingForClient() {
    return s_session && s_sessionByButton && !s_sessionHadClient && WiFi.softAPgetStationNum() == 0
           && !homeClientActive();
}

// Bestätigungs-Komet nach langem Druck bei laufendem WLAN: läuft WIFI_CONFIRM_MS lang (endet auch mit der Sitzung
// oder per wifiConfirmDismiss). Anders als die Warte-Animation schaltet Bedienung dabei den Hotspot nicht aus.
bool isWifiConfirmActive() {
    if(s_wifiConfirmOn && (!s_session || millis() - s_wifiConfirmStartMs >= WIFI_CONFIRM_MS))
        s_wifiConfirmOn = false;
    return s_wifiConfirmOn;
}

void wifiConfirmDismiss() {
    s_wifiConfirmOn = false;
}

// Gibt true zurück wenn WiFi in irgendeinem Modus aktiv ist
bool isWiFiActive() {
    wifi_mode_t m = WiFi.getMode();
    return m == WIFI_MODE_AP || m == WIFI_MODE_APSTA || m == WIFI_MODE_STA;
}

// Kanal und Adresse von Hotspot und Heimnetz für die Anzeige (nur aus loop(): fragt den Treiber).
// Aus ist ein Netz → zuletzt bekannte Werte (last = true).
NetInfo getNetInfo() {
    NetInfo n = {};
    wifi_mode_t m = WiFi.getMode();
    uint8_t ch = currentChannel();
    n.apOn = m == WIFI_MODE_AP || m == WIFI_MODE_APSTA;
    n.apIp = (uint32_t)localIP;
    n.apCh = n.apOn && ch ? ch : s_netLast.apCh;
    n.staOn = m == WIFI_MODE_STA || m == WIFI_MODE_APSTA;
    n.staConnected = n.staOn && WiFi.status() == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0;
    n.staIp = n.staConnected ? (uint32_t)WiFi.localIP() : s_netLast.staIp;
    n.staCh = n.staConnected && ch ? ch : s_netLast.staCh;
    n.apBw = apBwInUse();
    n.apBwDefault = bwMhz(s_apDriverBw);
    uint8_t bw = n.staConnected ? staBwInUse() : 0;
    n.staBw = bw ? bw : s_netLast.staBw;
    n.staBwDefault = bwMhz(s_staDriverBw);
    // Heimnetz-Zugang der Sitzung: laufende Phase, sonst ihr Ausgang
    n.home = HOME_ST_OFF;
    if(holdSta()) {
        switch(s_homePhase) {
        case HOME_PROBE:
        case HOME_SCAN:
            n.home = HOME_ST_SEARCHING;
            break;
        case HOME_CONNECT:
            n.home = HOME_ST_CONNECTING;
            break;
        case HOME_UP:
            n.home = n.staConnected ? HOME_ST_CONNECTED : HOME_ST_CONNECTING; // GOT_IP vor der Adresse
            break;
        default:
            n.home = s_homeResult;
            n.homeReason = s_homeResultReason;
            break;
        }
    }
    return n;
}

// HomeState als Text für /get_net_info (sta.home)
const char* homeStateName(uint8_t st) {
    switch(st) {
    case HOME_ST_SEARCHING:
        return "searching";
    case HOME_ST_CONNECTING:
        return "connecting";
    case HOME_ST_CONNECTED:
        return "connected";
    case HOME_ST_NOT_FOUND:
        return "not_found";
    case HOME_ST_FAILED:
        return "failed";
    case HOME_ST_LOST:
        return "lost";
    default:
        return "off";
    }
}

// Gibt true zurück wenn mindestens ein Gerät mit dem eigenen Hotspot verbunden ist
bool hasWifiClients() {
    return WiFi.softAPgetStationNum() > 0;
}

// Setzt Zeitzone und — falls die Uhr noch leer ist (Einschalten/Reset) — die Systemzeit aus dem NVS.
// Nach Deep Sleep läuft die Uhr weiter und bleibt unverändert. Früh in setup() aufrufen, vor Weckern
// und WLAN, damit Weckzeiten von Anfang an in Ortszeit berechnet werden.
void initClock() {
    setenv("TZ", TIMEZONE, 1);
    tzset();
    if(time(nullptr) >= MIN_VALID_EPOCH) {
        return; // Uhr läuft bereits (z. B. nach Deep Sleep)
    }
    time_t saved = loadLastKnownTime();
    if(saved > 0) {
        struct timeval tv = {.tv_sec = saved, .tv_usec = 0};
        settimeofday(&tv, nullptr);
        serialPrintf("Uhrzeit aus NVS wiederhergestellt: %lu", (unsigned long)saved);
    } else {
        serialPrint("Keine Uhrzeit bekannt (noch nie synchronisiert)");
    }
}

// Merkt sich die aktuelle RTC-Zeit und startet SNTP-Sync neu (Drift wird im Callback berechnet)
// Stellt SNTP auf die (geänderte) Server-Liste aus den Einstellungen um ("a, b, c", 1–3 Einträge, schon
// geprüft). SNTP merkt sich nur Zeiger auf die Namen → eigene, dauerhafte Puffer je Eintrag. Nur aus loop().
void applyNtpServer() {
    static char names[NTP_SERVER_MAX_COUNT][NTP_SERVER_MAX_LEN + 1];
    const char* ptr[NTP_SERVER_MAX_COUNT] = {nullptr, nullptr, nullptr};
    uint8_t n = 0;
    const char* p = g_systemSettings->ntpServer;
    while(*p && n < NTP_SERVER_MAX_COUNT) {
        while(*p == ' ' || *p == ',')
            p++;
        size_t len = strcspn(p, ", ");
        if(len == 0)
            break;
        if(len > NTP_SERVER_MAX_LEN)
            len = NTP_SERVER_MAX_LEN;
        memcpy(names[n], p, len);
        names[n][len] = '\0';
        ptr[n] = names[n];
        n++;
        p += len;
    }
    if(n == 0) { // sollte nicht vorkommen (Einstellung wird geprüft): Standard nehmen
        strlcpy(names[0], DEFAULT_NTP_SERVER, sizeof(names[0]));
        ptr[0] = names[0];
    }
    configTzTime(TIMEZONE, ptr[0], ptr[1], ptr[2]);
}

void syncTimeWithNTP() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    s_preSyncMonoUs = esp_timer_get_time();
    // Nur eine plausible Uhrzeit taugt als Referenz für die Drift-Messung
    s_preSyncEpochUs = (tv.tv_sec >= MIN_VALID_EPOCH) ? ((int64_t)tv.tv_sec * 1000000LL + tv.tv_usec) : 0;
    sntp_restart();
}

// Verbindung verloren (läuft im Hauptthread): Wiederholungen, Fallback-WLAN, dann STA aufgeben.
// reason = Trennungsgrund des WLAN-Treibers (z. B. 201 = Netz nicht gefunden, 15 = Passwort falsch);
// steht im Protokoll, die Weboberfläche übersetzt ihn (logTranslations.js).
static void handleStaDisconnected(uint8_t reason) {
    // Während (und kurz nach) Suche/Test gehören Trennungen zum Test, nicht zur normalen Verbindung
    if(s_toolActive || (long)(millis() - s_toolQuietUntilMs) < 0)
        return;
    // Gescheiterter Versuch wird schon abgewickelt (TSF lauscht, danach Heimnetz aus) bzw. nach NTP bewusst
    // getrennt (TSF-Snapshot über mehrere Kanäle, danach Heimnetz aus): kein Neuverbinden
    if(s_syncFailPending || s_dropStaPending)
        return;
    wifi_mode_t curMode = WiFi.getMode();
    if(curMode != WIFI_MODE_APSTA && curMode != WIFI_MODE_STA)
        return;
    // Bediensitzung: kein Neuverbinden mit Suche. Bei der Anmeldung (höchstens HOME_CONNECT_MS) darf auf demselben
    // Kanal neu versucht werden (schwaches Signal lehnt oft einmal ab) — außer der Router ist weg (201, dann suchte
    // der Treiber auf allen Kanälen). Verbindung verloren: bis zum nächsten Knopfdruck nur Hotspot.
    // Andere Trennungen (abgebrochener Abgleich, eigenes Trennen) kommen als Nachzügler: ignorieren.
    if(s_session) {
        // Selbst ausgelöst (8/36: die Bibliothek trennt vor jedem Verbinden) — kein Fehlschlag
        if(reason == WIFI_REASON_ASSOC_LEAVE || reason == WIFI_REASON_STA_LEAVING)
            return;
        if(s_homePhase == HOME_CONNECT) {
            if(reason != WIFI_REASON_NO_AP_FOUND && millis() - s_homePhaseMs + 1000 < HOME_CONNECT_MS) {
                serialPrintf("Heimnetz: Anmeldung abgelehnt (Grund %u), neuer Versuch", (unsigned)reason);
                esp_wifi_connect(); // gleiche Konfiguration: Kanal + Router-Adresse
            } else {
                homeStop(Ev::STA_HOME_FAILED, "STA home failed (reason %u), hotspot only", reason);
            }
        } else if(s_homePhase == HOME_UP) {
            homeStop(Ev::STA_HOME_LOST, "STA lost (reason %u), hotspot only", reason);
        } else if(s_homePhase == HOME_IDLE && s_syncInProgress) {
            // Abgleich ohne Heimnetz-Zugang (Sitzung ohne „Heimnetz mit dem Hotspot“) verloren: nicht neu
            // verbinden (Suche), Heimnetz aus; der nächste Abgleich folgt nach der Sitzung
            logEventf(Ev::STA_DISCONNECTED, "STA disconnected: reason %u", (unsigned)reason);
            s_syncInProgress = false;
            staOff(Ev::STA_OFF_AFTER_FAILED_SYNC, "STA off after failed sync");
        }
        return;
    }
    // Kein Telemetrie-Update nötig: der NTP-Status hängt nicht mehr an der Verbindung
    logEventf(Ev::STA_DISCONNECTED, "STA disconnected: reason %u", (unsigned)reason); // Grund nur seriell

    g_wifiTracker->staConfigValid = false;
    if(s_retryCount < g_systemSettings->staRetries) {
        // Bis zu staRetries direkte Wiederholungsversuche (Einstellung; der WiFi-Stack verbindet selbst neu)
        serialPrintf("Retrying STA connection, attempt %d", s_retryCount + 1);
        s_retryCount++;
        return;
    }
    s_retryCount = 0;

    // Nach staRetries Wiederholungen auf Fallback-WLAN wechseln (falls konfiguriert)
    if(s_staIdx == 0 && strlen(g_systemSettings->externalSSID2) > 0) {
        serialPrint("Primary failed, trying fallback WiFi.");
        beginSta(1);
        return;
    }

    s_staIdx = 0;
    syncFailed(Ev::STA_FAILED_MAX_RETRIES, "STA failed: max retries"); // erst TSF-Fallback, dann Heimnetz aus (Hotspot bleibt)
}

// NTP-Versuch gescheitert (Fehlversuche oder Zeitlimit): Verbindungsversuch beenden, Funkteil aber
// anlassen, TSF-Fallback beauftragen (Uhrzeit aus den Bezugspunkten, neu gestartete APs neu basieren)
// und das Heimnetz erst danach abschalten (dropStaAfterFail). Ohne TSF geht es sofort aus.
// Meldet einen gescheiterten Abgleich (ev = Ereignistyp, text = Meldung fürs serielle Log)
// Heimnetz-Zugang mit bestehender Verbindung (nur NTP antwortet nicht): verbunden bleiben, die TSF-Erfassung
// lauscht dann nur auf dem aktuellen Kanal.
static void syncFailed(Ev ev, const char* text) {
    logEventf(ev, "%s", text);
    s_lastSyncOk = false;
    s_syncInProgress = false;
    noteClockSyncFailed(); // Backoff nach dem Einschalten (nextSyncIntervalMs)
    if(holdSta() && WiFi.status() == WL_CONNECTED) {
        requestTsfFallback();
        return;
    }
    g_wifiTracker->staConfigValid = false;
    s_syncFailPending = true;
    WiFi.disconnect(false); // kein weiteres Verbinden, STA-Modus (Funkteil) bleibt für die Beacon-Erfassung
    requestTsfFallback();
}

// Schaltet nach gescheitertem Versuch das Heimnetz ab, sobald der TSF-Fallback fertig ist. Läuft der Hotspot
// (Sitzung), wird das Heimnetz trotzdem abgeschaltet — ein neuer Versuch folgt erst mit dem nächsten Knopfdruck.
static void dropStaAfterFail() {
    if(!s_syncFailPending || isTsfCaptureBusy())
        return;
    s_syncFailPending = false;
    // Auch neben einem Hotspot ganz abschalten: Eine eingeschaltete, aber unverbundene Heimnetz-Schnittstelle
    // störte die Anmeldung am Hotspot (gemessen: 5 von 8 Einwahlen statt 8 von 8)
    staOff(Ev::STA_OFF_AFTER_FAILED_SYNC, "STA off after failed sync");
}

// Trennt nach dem NTP-Abgleich die Heimnetz-Verbindung: APSTA → nur Hotspot, STA-only → WLAN aus.
// Wartet, bis der TSF-Snapshot (Beacon-Erfassung, mit Kanalwechsel ≈ 4 s) und eine WLAN-Suche/-Test
// fertig sind, damit diesen nicht das Funkteil weggeschaltet wird.
// Läuft inzwischen eine Sitzung mit Heimnetz-Zugang, bleibt es verbunden.
// Auch nach dem Abschalten des Hotspots (apOff) läuft das Trennen hierüber (s_dropEv).
static void dropStaAfterSync() {
    if(!s_dropStaPending || s_toolActive || isTsfCaptureBusy())
        return;
    s_dropStaPending = false;
    Ev ev = s_dropEv;
    s_dropEv = Ev::STA_OFF_AFTER_NTP;
    if(holdSta())
        return;
    if(ev == Ev::STA_OFF_WITH_HOTSPOT)
        staOff(ev, "STA off with hotspot");
    else if(ev == Ev::STA_OFF_SETTING)
        staOff(ev, "STA off (setting)");
    else if(WiFi.getMode() == WIFI_MODE_APSTA)
        staOff(Ev::STA_OFF_AFTER_NTP_HOTSPOT_STAYS, "STA off after NTP, hotspot stays");
    else
        staOff(Ev::STA_OFF_AFTER_NTP, "STA off after NTP");
}

// Arbeitet die Nachrichten aus den Event-Handlern im Hauptthread ab
static void processWifiEvents() {
    // Neu verworfene Nachrichten melden (sollte nie vorkommen; dann Queue vergrößern)
    static uint32_t reportedDropped = 0;
    uint32_t dropped = s_msgDropped;
    if(dropped != reportedDropped) {
        logEventf(Ev::WIFI_MSGS_DROPPED, "WiFi msgs dropped: %lu", (unsigned long)dropped);
        reportedDropped = dropped;
    }
    WifiMsg m;
    while(s_msgQueue != nullptr && xQueueReceive(s_msgQueue, &m, 0) == pdTRUE) {
        switch(m.type) {
        case MSG_STA_START:
            s_retryCount = 0;
            break;
        case MSG_GOT_IP:
            if(s_toolActive)
                break; // Verbindung des Tests, nicht die gespeicherte
            // Verbindung erfolgreich → NTP-Sync sofort starten
            s_retryCount = 0;
            serialPrintf("STA IP: %s", WiFi.localIP().toString().c_str()); // Heimnetz-Adresse
            logEventf(Ev::STA_CONNECTED, "STA connected, NTP sync");
            g_wifiTracker->staConfigValid = true;
            g_wifiTracker->lastStaConnectionTime = millis();
            if(s_session) {
                // Heimnetz der Sitzung steht: NTP-Abgleich mit Zeitlimit (STA_SYNC_TIMEOUT_MS) über diese Verbindung
                s_homePhase = HOME_UP;
                s_syncInProgress = true;
                s_syncOfSession = true;
                s_staStartMs = millis();
            }
            rememberNet(); // Adresse und Kanal für die Anzeige (Hotspot folgt jetzt dem Kanal des Routers)
            syncTimeWithNTP();
            break;
        case MSG_DISCONNECTED:
            handleStaDisconnected((uint8_t)m.driftMs);
            break;
        case MSG_AP_JOINED:
        case MSG_AP_LEFT:
            logApClient(m.type == MSG_AP_JOINED, (uint16_t)m.driftMs);
            break;
        case MSG_NTP_SYNCED:
            if(m.hasDrift) {
                logEventf(Ev::NTP_SYNC_DRIFT, "NTP sync: drift %+ldms", (long)m.driftMs); // Wert nur seriell
            } else {
                logEventf(Ev::NTP_SYNC_NO_REF, "NTP sync: no reference time");
            }
            // NTP-Status hier setzen (nicht per Polling): Zeitpunkt merken, Tracker aktualisieren, Zeit sichern
            s_lastNtpSyncMs = millis();
            if(!g_wifiTracker->clockSynced)
                logEventf(Ev::NTP_SYNC_OK, "NTP sync successful");
            g_wifiTracker->clockSynced = true;
            s_lastSyncOk = true; // nächster Abgleich nach syncIntervalMin
            s_syncInProgress = false;
            noteClockSync(CLOCK_SYNC_NTP, CLOCK_BASE_ERR_NTP_MS); // Systemmonitor + Zeit im NVS sichern, Fehlerzähler auf 0
            g_wifiTracker->lastSucceededTestTime = millis();
            // Während Suche/Test/Optimierung (SNTP kann über deren Verbindung antworten): kein TSF-Snapshot und
            // kein Trennen — das Werkzeug stellt den Zustand danach selbst wieder her (endTool)
            if(s_toolActive)
                break;
            onNtpSynced();
            // Heimnetz-Zugang: verbunden bleiben; der TSF-Snapshot lauscht dann nur auf dem aktuellen Kanal
            if(holdSta())
                break;
            s_dropEv = Ev::STA_OFF_AFTER_NTP;
            s_dropStaPending = true; // Heimnetz nach dem TSF-Snapshot trennen (dropStaAfterSync)
            // Für den Snapshot gleich trennen (Funkteil bleibt an): verbunden darf die Erfassung den Kanal
            // nicht wechseln und hörte nur die Router auf dem Kanal des Heimnetzes
            if(isTsfCaptureBusy())
                WiFi.disconnect(false);
            break;
        }
    }
}

// WiFi-Event-Handler (läuft im Event-Task!): nur feste Texte seriell ausgeben (ohne String/Heap) und
// Nachricht einreihen — keine WiFi-Aufrufe, kein Ereignisprotokoll (logEvent), keine Flash-Zugriffe
void WiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
    switch(event) {
    case ARDUINO_EVENT_WIFI_STA_STOP:
        serialPrint("STA Stop");
        break;
    case ARDUINO_EVENT_WIFI_STA_START:
        serialPrint("STA Start");
        postMsg(MSG_STA_START);
        break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
        serialPrint("STA Connected");
        break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
        serialPrint("STA Got IP");
        postMsg(MSG_GOT_IP);
        break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
        serialPrint("STA Disconnected");
        // Selbst ausgelöstes Trennen (8 = ASSOC_LEAVE, 36 = STA_LEAVING: die Arduino-Bibliothek trennt vor jedem
        // Neuversuch) überschreibt nicht den eigentlichen Grund — sonst meldete der WLAN-Test bei unbekanntem
        // Netz „failed“ statt „not_found“ (201 kommt immer zusammen mit 36)
        if(info.wifi_sta_disconnected.reason != WIFI_REASON_ASSOC_LEAVE
           && info.wifi_sta_disconnected.reason != WIFI_REASON_STA_LEAVING)
            s_lastDisconnectReason = info.wifi_sta_disconnected.reason;
        postMsg(MSG_DISCONNECTED, false, info.wifi_sta_disconnected.reason);
        break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
        postMsg(MSG_AP_JOINED);
        break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
        postMsg(MSG_AP_LEFT, false, info.wifi_ap_stadisconnected.reason);
        break;
    default:
        break;
    }
}
// ================================================================================================
// WLAN-Suche und Verbindungstest (Einstellungen → WLAN, Knöpfe „Finden“ und „Testen“)
// Webhandler legen nur einen Auftrag ab (request…), ausgeführt wird in wifiToolsLoop() im
// Hauptthread. Ergebnisse liegen unter Mutex und werden als JSON abgeholt (get…Json).
// Suche und Test brauchen die STA-Schnittstelle: im reinen Hotspot-Modus wird kurz auf AP+STA
// geschaltet und danach der vorherige Zustand (inkl. Heimnetz-Verbindung) wiederhergestellt.
// ================================================================================================

#define SCAN_MAX_RESULTS 20
#define SCAN_TIMEOUT_MS 15000
#define WIFI_TEST_TIMEOUT_MS 15000

enum ToolState : uint8_t { TOOL_IDLE, TOOL_REQUESTED, TOOL_RUNNING, TOOL_DONE };

struct ScanEntry {
    char ssid[33];
    int8_t rssi;
    bool secure;
};

static StaticSemaphore_t s_toolMutexBuf;
static SemaphoreHandle_t s_toolMutex = xSemaphoreCreateMutexStatic(&s_toolMutexBuf);

static ToolState s_scanState = TOOL_IDLE;
static bool s_scanFailed = false;
static ScanEntry s_scanResults[SCAN_MAX_RESULTS];
static uint8_t s_scanCount = 0;

static ToolState s_testState = TOOL_IDLE;
static char s_testSsid[33];
static char s_testPw[64];
static uint8_t s_testSlot = 1;          // 1 = externes WLAN, 2 = Fallback (für die Maske "******")
static const char* s_testResult = "none"; // ok | wrong_password | not_found | timeout | failed

// WLAN-Optimierung (Messhilfe): je Lauf jede Kombination aus Sendeleistung (TX_LEVELS) und Bandbreite
// (HT20, HT40) einmal verbinden; die Ergebnisse werden über alle Läufe summiert und im NVS gesichert, bis der
// Benutzer sie löscht (z. B. nach einem Standortwechsel). Übernommen wird nichts — die Werte wählt der Benutzer.
#define TUNE_ATTEMPT_TIMEOUT_MS 10000 // je Versuch bis zur IP-Adresse
#define TUNE_PAUSE_MS 500             // Pause nach dem Trennen, bevor der nächste Versuch beginnt
static const uint8_t TUNE_BW[WIFI_TUNE_BW_COUNT] = {20, 40};

// Ping (Router nach dem Verbinden, Handy in der Handy-Phase): TUNE_PING_COUNT Pings im Abstand von
// TUNE_PING_INTERVAL_MS, je höchstens TUNE_PING_TIMEOUT_MS auf die Antwort warten (also ≈ 1–3 s je Messung).
// Davor ein Ping, der nicht zählt (löst die Adresse des Ziels auf, ARP — direkt nach dem Verbinden).
// Gemessen (Gastnetz des Routers): Der Router beantwortet auch so meist nur 9 von 10, bei jeder
// Sendeleistung gleich — liegt also am Router, der Vergleich zwischen den Stufen bleibt aussagekräftig.
#define TUNE_PING_COUNT 10
#define TUNE_PING_INTERVAL_MS 100
#define TUNE_PING_TIMEOUT_MS 300

// Handy-Phase: Nach dem HT40-Versuch jeder Sendeleistung (der Hotspot sendet dabei mit seiner eingestellten
// Bandbreite apBandwidth, die Lauf-Bandbreite gilt nur fürs Heimnetz) wird das Heimnetz getrennt, die Sendeleistung bleibt; TUNE_AP_PHASE_MS
// lang zählt die Lampe, wie viele Testdaten die Weboberfläche über den Hotspot abholt (GET /wifi_speedtest, die
// Seite lädt während des Laufs ununterbrochen), und pingt das Handy an (Adresse = wer die Testdaten abholt).
// Gezählt wird beim Füllen des TCP-Sendepuffers, nicht beim Empfang — ohne Empfang bleibt höchstens ein Puffer
// (≈ 6 KB) hängen, deshalb gilt eine Phase erst ab TUNE_AP_MIN_BYTES und mit Gerät am Hotspot als Erfolg.
// Nur wenn beim Start des Laufs ein Gerät am Hotspot war.
#define TUNE_AP_PHASE_MS 3000
#define TUNE_AP_MIN_BYTES 16384

// Ablauf je Kombination: Pause → Verbinden → (bei Erfolg) Router-Ping → (HT40 mit Handy) Handy-Phase → nächste
enum TunePhase : uint8_t { TP_PAUSE, TP_CONNECT, TP_PING, TP_AP };

static ToolState s_tuneState = TOOL_IDLE;
static WifiTuneStats s_tuneStats;         // summierte Messwerte (geladen beim ersten Zugriff)
static bool s_tuneLoaded = false;
static volatile bool s_tuneClearRequested = false; // Auftrag „Tabelle löschen“ (aus dem Webserver-Task)
static uint8_t s_tuneIdx = 0, s_tuneStep = 0;
static TunePhase s_tunePhase = TP_PAUSE;
static unsigned long s_tunePhaseMs = 0;
static const char* s_tuneResult = "none"; // done | no_network
static bool s_tunePhone = false;           // dieser Lauf misst auch das Handy (Gerät am Hotspot beim Start)
static volatile bool s_tuneApCounting = false; // Webserver-Task darf Testdaten zählen
static volatile uint32_t s_tuneApBytes = 0;    // in der laufenden Handy-Phase gesendet (atomar addiert)
static volatile uint32_t s_tuneApIp = 0;       // Adresse des Geräts, das zuletzt Testdaten abholte (= Handy)

static unsigned long s_toolStartMs = 0;
static wifi_mode_t s_modeBeforeTool = WIFI_MODE_NULL;
static bool s_staWasConnected = false;
static bool s_scanNeedsReconnect = false; // Heimnetz-Aufbau wurde für den Scan angehalten

// Serielles Log, wenn sich ein Gerät am Hotspot an- oder abmeldet (Hauptthread, aus processWifiEvents):
// Trennungsgrund (wifi_err_reason_t, z. B. 4 = Inaktivität, 8 = Gerät ging selbst, 200 = Beacons verpasst),
// Geräte am Hotspot, aktuelle Sendeleistung (0,25 dBm), Kanal und – während der WLAN-Optimierung – der
// Messschritt. Damit lässt sich messen, bei welcher Stufe das Handy den Hotspot verliert.
static void logApClient(bool joined, uint16_t reason) {
    int8_t q = 0;
    esp_wifi_get_max_tx_power(&q);
    char step[24] = ""; // Messschritt nur während der Optimierung anhängen
    if(s_tuneState == TOOL_RUNNING)
        snprintf(step, sizeof(step), ", tune Schritt %u", (unsigned)s_tuneIdx);
    if(joined)
        s_sessionHadClient = true;
    if(joined)
        serialPrintf("AP: Geraet verbunden, %d am Hotspot, tx %.2f dBm, ch %u%s", (int)WiFi.softAPgetStationNum(),
                     q / 4.0, (unsigned)currentChannel(), step);
    else
        serialPrintf("AP: Geraet getrennt, Grund %u, %d am Hotspot, tx %.2f dBm, ch %u%s", (unsigned)reason,
                     (int)WiFi.softAPgetStationNum(), q / 4.0, (unsigned)currentChannel(), step);
}

// Läuft gerade Suche, Test oder Optimierung (oder ist beauftragt)? Nur unter s_toolMutex aufrufen.
static bool toolsBusy() {
    return s_scanState == TOOL_REQUESTED || s_scanState == TOOL_RUNNING || s_testState == TOOL_REQUESTED
           || s_testState == TOOL_RUNNING || s_tuneState == TOOL_REQUESTED || s_tuneState == TOOL_RUNNING;
}

// Auftrag: WLAN-Optimierung mit dem gespeicherten Heimnetz. false = beschäftigt
bool requestWifiTune() {
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    bool busy = toolsBusy();
    if(!busy) {
        s_tuneResult = "none";
        s_tuneStep = 0;
        s_tuneState = TOOL_REQUESTED;
    }
    xSemaphoreGive(s_toolMutex);
    return !busy;
}

// Auftrag: gesammelte Messwerte löschen (neuer Standort). false = Optimierung läuft gerade
bool requestWifiTuneClear() {
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    bool busy = s_tuneState == TOOL_REQUESTED || s_tuneState == TOOL_RUNNING;
    if(!busy)
        s_tuneClearRequested = true;
    xSemaphoreGive(s_toolMutex);
    return !busy;
}

// Handy-Werte einer Kombination: Der Hotspot sendet mit seiner eingestellten Bandbreite (unabhängig von der
// Lauf-Bandbreite), gemessen wird deshalb nur einmal je Sendeleistung (in der HT40-Kombination); die
// HT20-Kombination teilt sie sich (für die Empfehlung)
static const WifiTuneStat& tuneApOf(int i) {
    return s_tuneStats.c[(i / WIFI_TUNE_BW_COUNT) * WIFI_TUNE_BW_COUNT + 1];
}

// Quote x1/n1 besser (größer) als x2/n2? Ohne Division; 0 = gleich bzw. nicht vergleichbar
static int tuneCmpRate(uint32_t x1, uint32_t n1, uint32_t x2, uint32_t n2) {
    if(n1 == 0 || n2 == 0)
        return 0;
    const uint32_t a = x1 * n2, b = x2 * n1;
    return a > b ? 1 : a < b ? -1 : 0;
}

// Kennzahl fürs Sortieren (Kombination i besser als j?): Erfolgsquote Router, dann Erfolgsquote Handy, dann
// weniger Verlust Router, dann weniger Verlust Handy, dann Zeit bis zur IP, dann weniger Leistung.
// Vergleiche ohne Messwerte auf einer Seite (z. B. kein Handy) werden übersprungen.
static bool tuneBetter(int i, int j) {
    const WifiTuneStat &a = s_tuneStats.c[i], &b = s_tuneStats.c[j];
    const WifiTuneStat &pa = tuneApOf(i), &pb = tuneApOf(j);
    int r = tuneCmpRate(a.ok, a.tries, b.ok, b.tries);
    if(r == 0)
        r = tuneCmpRate(pa.apOk, pa.apTries, pb.apOk, pb.apTries);
    if(r == 0)
        r = tuneCmpRate(a.pingRecv, a.pingSent, b.pingRecv, b.pingSent);
    if(r == 0)
        r = tuneCmpRate(pa.apPingRecv, pa.apPingSent, pb.apPingRecv, pb.apPingSent);
    if(r != 0)
        return r > 0;
    if(a.ok && b.ok) {
        const uint32_t ma = a.msSum / a.ok, mb = b.msSum / b.ok;
        if(ma != mb)
            return ma < mb;
    }
    return TX_LEVELS[i / WIFI_TUNE_BW_COUNT] < TX_LEVELS[j / WIFI_TUNE_BW_COUNT];
}

// Verlust in Prozent (gerundet) aus gesendeten/beantworteten Pings; -1 = nicht gepingt
static int tuneLossPct(uint16_t sent, uint16_t recv) {
    return sent ? (int)(((uint32_t)(sent - recv) * 100 + sent / 2) / sent) : -1;
}

// {"status":"idle|running|done","result":"none|done|no_network","step","total","runs","ch" (Router-Kanal des
//  letzten bzw. laufenden Laufs, 0 = unbekannt),"phone" (laufender bzw.
//  letzter Lauf misst auch das Handy),
//  "combos":[{"tx" (dBm),"bw" (20|40),"ok","tries","ms" (Mittel bis zur IP, 0 = nie),"rssi" (Router, Mittel,
//  0 = nie),"reason" (letzter Fehlergrund),"loss" (Ping-Verlust Router in %, -1 = nie gepingt),"ping" (Mittel ms,
//  0 = keine Antwort),"best" (Empfehlung, siehe tuneBetter), nur HT40 mit Handy-Phasen: "apOk","apTries",
//  "apLoss" (%, -1 = nie gepingt),"apPing" (ms),"apKbps" (Durchsatz Lampe → Handy, KB/s)}]}
// Nur Kombinationen mit mindestens einem Versuch. Messwerte werden erst im Hauptthread geladen (initWifiTune…).
String getWifiTuneJson() {
    JsonDocument doc;
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    doc["status"] = s_tuneState == TOOL_DONE ? "done" : s_tuneState == TOOL_IDLE ? "idle" : "running";
    doc["result"] = s_tuneResult;
    doc["step"] = s_tuneStep;
    doc["total"] = WIFI_TUNE_COMBOS;
    doc["runs"] = s_tuneStats.runs;
    doc["ch"] = s_tuneStats.ch; // Router-Kanal des letzten bzw. laufenden Laufs (0 = unbekannt)
    doc["phone"] = s_tunePhone;
    int best = -1;
    for(int i = 0; i < WIFI_TUNE_COMBOS; i++) {
        if(s_tuneStats.c[i].ok == 0)
            continue;
        if(best < 0 || tuneBetter(i, best))
            best = i;
    }
    JsonArray arr = doc["combos"].to<JsonArray>();
    for(int i = 0; i < WIFI_TUNE_COMBOS; i++) {
        const WifiTuneStat& c = s_tuneStats.c[i];
        if(c.tries == 0)
            continue;
        JsonObject o = arr.add<JsonObject>();
        o["tx"] = TX_LEVELS[i / WIFI_TUNE_BW_COUNT] / 4.0f;
        o["bw"] = TUNE_BW[i % WIFI_TUNE_BW_COUNT];
        o["ok"] = c.ok;
        o["tries"] = c.tries;
        o["ms"] = c.ok ? c.msSum / c.ok : 0;
        o["rssi"] = c.ok ? (int)(c.rssiSum / (int32_t)c.ok) : 0;
        o["reason"] = c.lastReason;
        o["loss"] = tuneLossPct(c.pingSent, c.pingRecv);
        o["ping"] = c.pingRecv ? c.pingRttSum / c.pingRecv : 0;
        o["best"] = i == best;
        if(c.apTries) {
            o["apOk"] = c.apOk;
            o["apTries"] = c.apTries;
            o["apLoss"] = tuneLossPct(c.apPingSent, c.apPingRecv);
            o["apPing"] = c.apPingRecv ? c.apPingRttSum / c.apPingRecv : 0;
            o["apKbps"] = c.apMs ? (uint32_t)((uint64_t)c.apBytes * 1000 / 1024 / c.apMs) : 0;
        }
    }
    xSemaphoreGive(s_toolMutex);
    String out;
    serializeJson(doc, out);
    return out;
}

// Auftrag: WLAN-Suche. false = gerade beschäftigt (Suche, Test oder Optimierung läuft)
bool requestWifiScan() {
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    bool busy = toolsBusy();
    if(!busy)
        s_scanState = TOOL_REQUESTED;
    xSemaphoreGive(s_toolMutex);
    return !busy;
}

// Auftrag: Verbindungstest mit ssid/password; password "******" = gespeichertes Passwort von slot (1/2).
// false = gerade beschäftigt
bool requestWifiTest(uint8_t slot, const char* ssid, const char* password) {
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    bool busy = toolsBusy();
    if(!busy) {
        strlcpy(s_testSsid, ssid, sizeof(s_testSsid));
        strlcpy(s_testPw, password, sizeof(s_testPw));
        s_testSlot = slot;
        s_testResult = "none";
        s_testState = TOOL_REQUESTED;
    }
    xSemaphoreGive(s_toolMutex);
    return !busy;
}

// {"status":"idle|running|done|failed","networks":[{"ssid","rssi","secure"}]} (stärkstes zuerst)
String getWifiScanJson() {
    JsonDocument doc;
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    const char* st = s_scanState == TOOL_DONE ? (s_scanFailed ? "failed" : "done")
                     : s_scanState == TOOL_IDLE ? "idle" : "running";
    doc["status"] = st;
    JsonArray arr = doc["networks"].to<JsonArray>();
    if(s_scanState == TOOL_DONE) {
        for(uint8_t i = 0; i < s_scanCount; i++) {
            JsonObject o = arr.add<JsonObject>();
            o["ssid"] = (const char*)s_scanResults[i].ssid;
            o["rssi"] = s_scanResults[i].rssi;
            o["secure"] = s_scanResults[i].secure;
        }
    }
    xSemaphoreGive(s_toolMutex);
    String out;
    serializeJson(doc, out);
    return out;
}

// {"status":"idle|running|done","result":"none|ok|wrong_password|not_found|timeout|failed","slot":1|2}
String getWifiTestJson() {
    JsonDocument doc;
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    doc["status"] = s_testState == TOOL_DONE ? "done" : s_testState == TOOL_IDLE ? "idle" : "running";
    doc["result"] = s_testResult;
    doc["slot"] = s_testSlot;
    xSemaphoreGive(s_toolMutex);
    String out;
    serializeJson(doc, out);
    return out;
}

// Vor Suche/Test: Zustand merken, normale STA-Logik pausieren, STA-Schnittstelle bereitstellen
static void beginTool() {
    s_toolActive = true;
    s_toolStartMs = millis();
    s_modeBeforeTool = WiFi.getMode();
    s_staWasConnected = WiFi.status() == WL_CONNECTED;
    WiFi.setAutoReconnect(true); // Test/Optimierung: Wiederholungen der Bibliothek wie immer (Sitzung schaltet sie ab)
    if(s_modeBeforeTool == WIFI_MODE_AP)
        WiFi.mode(WIFI_MODE_APSTA);
    else if(s_modeBeforeTool == WIFI_MODE_NULL)
        WiFi.mode(WIFI_MODE_STA);
}

// Nach Suche/Test: vorherigen Zustand wiederherstellen; war das Heimnetz verbunden (oder im Aufbau),
// wird neu verbunden — in einer Sitzung nur auf dem Kanal des Hotspots (keine Suche)
static void endTool(bool staTouched) {
    if(staTouched)
        WiFi.disconnect(false); // nur STA trennen, Hotspot bleibt
    if(s_modeBeforeTool == WIFI_MODE_AP || s_modeBeforeTool == WIFI_MODE_NULL) {
        WiFi.mode(s_modeBeforeTool);
    } else if(staTouched && strlen(g_systemSettings->externalSSID) > 0) {
        g_wifiTracker->staConfigValid = false;
        s_retryCount = 0;
        if(s_session) {
            s_homePhase = HOME_IDLE;
            s_toolActive = false; // homeReconnectOnApChannel() startet nicht während eines Werkzeugs
            WiFi.mode(s_sessionAp ? WIFI_MODE_AP : WIFI_MODE_STA); // Hotspot zu (Heimnetz-Bedienung): bleibt zu
            homeReconnectOnApChannel();
        } else {
            beginSta(s_staIdx); // gespeichertes Netz wieder verbinden (GOT_IP setzt den Status)
        }
    }
    restoreApTxPower(); // falls das Heimnetz jetzt aus ist
    s_toolQuietUntilMs = millis() + 1500;
    s_toolActive = false;
    // Ende eines Werkzeugs zählt als Bedienung: Wer über das Heimnetz einen Messlauf (Minuten) abgewartet hat, soll
    // das Ergebnis noch abholen können, bevor die Hotspot-Laufzeit ohne Bedienung abläuft
    s_lastWebActivityMs = millis();
}

// Übernimmt die Scan-Ergebnisse: ohne leere SSIDs, doppelte Namen nur mit dem stärksten Signal,
// sortiert nach Signalstärke
static void collectScanResults(int found) {
    ScanEntry tmp[SCAN_MAX_RESULTS];
    uint8_t n = 0;
    for(int i = 0; i < found; i++) {
        String ssid = WiFi.SSID(i);
        if(ssid.isEmpty())
            continue;
        int8_t rssi = (int8_t)WiFi.RSSI(i);
        bool secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        int idx = -1;
        for(uint8_t k = 0; k < n; k++)
            if(strcmp(tmp[k].ssid, ssid.c_str()) == 0)
                idx = k;
        if(idx >= 0) {
            if(rssi > tmp[idx].rssi)
                tmp[idx].rssi = rssi;
            continue;
        }
        if(n < SCAN_MAX_RESULTS) {
            strlcpy(tmp[n].ssid, ssid.c_str(), sizeof(tmp[n].ssid));
            tmp[n].rssi = rssi;
            tmp[n].secure = secure;
            n++;
        } else {
            // Liste voll: schwächsten Eintrag ersetzen, falls dieses Netz stärker ist
            uint8_t weakest = 0;
            for(uint8_t k = 1; k < n; k++)
                if(tmp[k].rssi < tmp[weakest].rssi)
                    weakest = k;
            if(rssi > tmp[weakest].rssi) {
                strlcpy(tmp[weakest].ssid, ssid.c_str(), sizeof(tmp[weakest].ssid));
                tmp[weakest].rssi = rssi;
                tmp[weakest].secure = secure;
            }
        }
    }
    // Einfügesortierung absteigend nach RSSI (höchstens 20 Einträge)
    for(uint8_t i = 1; i < n; i++) {
        ScanEntry e = tmp[i];
        int j = i - 1;
        while(j >= 0 && tmp[j].rssi < e.rssi) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = e;
    }
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    memcpy(s_scanResults, tmp, sizeof(tmp));
    s_scanCount = n;
    s_scanFailed = false;
    s_scanState = TOOL_DONE;
    xSemaphoreGive(s_toolMutex);
}

// Setzt das Testergebnis und beendet den Test
static void finishTest(const char* result) {
    endTool(true);
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    s_testResult = result;
    s_testState = TOOL_DONE;
    xSemaphoreGive(s_toolMutex);
    // Ereignistyp je Ergebnis; unbekannte Ergebnisse zählen als "failed"
    Ev ev = Ev::WIFI_TEST_FAILED;
    if(strcmp(result, "ok") == 0)
        ev = Ev::WIFI_TEST_OK;
    else if(strcmp(result, "wrong_password") == 0)
        ev = Ev::WIFI_TEST_WRONG_PASSWORD;
    else if(strcmp(result, "not_found") == 0)
        ev = Ev::WIFI_TEST_NOT_FOUND;
    else if(strcmp(result, "timeout") == 0)
        ev = Ev::WIFI_TEST_TIMEOUT;
    logEventf(ev, "WiFi test: %s", result);
}

// --- Ping für die WLAN-Optimierung (ESP-IDF ping_sock: eigener Task, Ergebnisse per Rückruf) ---------------
// Immer höchstens eine Sitzung; der Hauptthread startet sie, fragt tunePingDone() ab und räumt mit
// tunePingTake() auf (löschen darf man die Sitzung nicht im Rückruf).
static esp_ping_handle_t s_pingHdl = nullptr;
static volatile uint16_t s_pingRecv = 0;
static volatile uint32_t s_pingRttSum = 0;
static volatile bool s_pingDone = false;

static void onPingSuccess(esp_ping_handle_t hdl, void*) {
    uint16_t seq = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof(seq));
    if(seq <= 1)
        return; // Vorweg-Ping zählt nicht
    uint32_t gap = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &gap, sizeof(gap));
    s_pingRecv = s_pingRecv + 1;
    s_pingRttSum = s_pingRttSum + gap;
}

static void onPingEnd(esp_ping_handle_t, void*) {
    s_pingDone = true;
}

// Ping an ip (IPv4 wie IPAddress, Netzwerk-Byte-Reihenfolge) starten; false = keine Adresse bzw. Fehler
static bool tunePingStart(uint32_t ip) {
    s_pingRecv = 0;
    s_pingRttSum = 0;
    s_pingDone = false;
    if(ip == 0)
        return false;
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.count = TUNE_PING_COUNT + 1; // + Vorweg-Ping
    cfg.interval_ms = TUNE_PING_INTERVAL_MS;
    cfg.timeout_ms = TUNE_PING_TIMEOUT_MS;
    cfg.target_addr.type = IPADDR_TYPE_V4;
    cfg.target_addr.u_addr.ip4.addr = ip;
    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = onPingSuccess;
    cbs.on_ping_end = onPingEnd;
    if(esp_ping_new_session(&cfg, &cbs, &s_pingHdl) != ESP_OK) {
        s_pingHdl = nullptr;
        return false;
    }
    if(esp_ping_start(s_pingHdl) != ESP_OK) {
        esp_ping_delete_session(s_pingHdl);
        s_pingHdl = nullptr;
        return false;
    }
    return true;
}

// Läuft keine Sitzung (mehr)?
static bool tunePingDone() {
    return s_pingHdl == nullptr || s_pingDone;
}

// Sitzung beenden und Ergebnis abholen: gesendete Pings (0 = keine Sitzung), Antworten, Summe der Antwortzeiten
static void tunePingTake(uint16_t& sent, uint16_t& recv, uint32_t& rttSum) {
    sent = recv = 0;
    rttSum = 0;
    if(s_pingHdl == nullptr)
        return;
    esp_ping_stop(s_pingHdl);
    uint32_t req = 0;
    esp_ping_get_profile(s_pingHdl, ESP_PING_PROF_REQUEST, &req, sizeof(req));
    esp_ping_delete_session(s_pingHdl);
    s_pingHdl = nullptr;
    sent = req > 1 ? (uint16_t)(req - 1) : 0; // ohne Vorweg-Ping
    recv = s_pingRecv;
    rttSum = s_pingRttSum;
}

// Lauf beenden: Messwerte sichern, Heimnetz-Zustand wiederherstellen. Übernommen wird nichts.
static void finishTune() {
    WiFi.disconnect(false);
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    s_tuneStats.runs++;
    xSemaphoreGive(s_toolMutex);
    saveWifiTuneStats(s_tuneStats);
    endTool(true); // Heimnetz ggf. mit den gewählten Werten wieder verbinden
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    s_tuneResult = "done";
    s_tuneState = TOOL_DONE;
    xSemaphoreGive(s_toolMutex);
    logEventf(Ev::WIFI_TUNE_DONE, "WiFi tune done, run %u", (unsigned)s_tuneStats.runs);
}

// Nächster Versuch: jede Kombination einmal je Lauf
static void tuneNext() {
    WiFi.disconnect(false);
    s_tunePhase = TP_PAUSE;
    s_tunePhaseMs = millis();
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    s_tuneStep++;
    xSemaphoreGive(s_toolMutex);
    if(++s_tuneIdx >= WIFI_TUNE_COMBOS)
        finishTune();
}

// Webserver-Task: gesendete Testdaten der Handy-Phase mitzählen und merken, wer sie abholt (das Handy, das
// gepingt wird). Außerhalb eines Laufs ohne Wirkung.
void noteTuneApBytes(size_t n, uint32_t clientIp) {
    if(s_tuneState != TOOL_RUNNING)
        return;
    if(clientIp)
        s_tuneApIp = clientIp;
    if(s_tuneApCounting)
        __atomic_fetch_add(&s_tuneApBytes, (uint32_t)n, __ATOMIC_RELAXED);
}

// Läuft gerade eine Handy-Phase? (Webserver-Task: nur dann gibt es Testdaten)
bool tuneApPhaseActive() {
    return s_tuneApCounting;
}

// Nach dem Router-Versuch (und ggf. -Ping): beim HT40-Versuch mit Handy Heimnetz trennen und die Handy-Phase
// beginnen (Sendeleistung bleibt, Handy anpingen), sonst gleich zur nächsten Kombination
static void tuneAfterRouter() {
    if(!s_tunePhone || TUNE_BW[s_tuneIdx % WIFI_TUNE_BW_COUNT] != 40) {
        tuneNext();
        return;
    }
    WiFi.disconnect(false);
    __atomic_store_n(&s_tuneApBytes, 0, __ATOMIC_RELAXED);
    s_tuneApCounting = true;
    tunePingStart(s_tuneApIp);
    s_tunePhase = TP_AP;
    s_tunePhaseMs = millis();
}

// Ende der Handy-Phase: Testdaten, Gerät am Hotspot und Ping übernehmen
static void tuneFinishApPhase(int8_t tx, WifiTuneStat& c) {
    s_tuneApCounting = false;
    const uint32_t ms = millis() - s_tunePhaseMs;
    const uint32_t bytes = __atomic_exchange_n(&s_tuneApBytes, 0, __ATOMIC_RELAXED);
    uint16_t sent, recv;
    uint32_t rtt;
    tunePingTake(sent, recv, rtt);
    const int stations = WiFi.softAPgetStationNum();
    const bool ok = stations > 0 && bytes >= TUNE_AP_MIN_BYTES;
    xSemaphoreTake(s_toolMutex, portMAX_DELAY);
    c.apTries++;
    if(ok)
        c.apOk++;
    c.apBytes += bytes;
    c.apMs += ms;
    c.apPingSent += sent;
    c.apPingRecv += recv;
    c.apPingRttSum += rtt;
    xSemaphoreGive(s_toolMutex);
    serialPrintf("WiFi tune: %.2f dBm Handy %s %lu B in %lu ms (%lu KB/s), ping %u/%u %lu ms, %d am Hotspot",
                 tx / 4.0, ok ? "ok" : "failed", (unsigned long)bytes, (unsigned long)ms,
                 (unsigned long)(ms ? (uint64_t)bytes * 1000 / 1024 / ms : 0), (unsigned)recv, (unsigned)sent,
                 (unsigned long)(recv ? rtt / recv : 0), stations);
    tuneNext();
}

// WLAN-Optimierung schrittweise (blockiert nie). Je Kombination: Funkparameter setzen, verbinden, auf die
// IP-Adresse warten (höchstens TUNE_ATTEMPT_TIMEOUT_MS), Zeit und Signal aufsummieren; bei Erfolg den Router
// (Gateway) anpingen; beim HT40-Versuch mit Handy die Handy-Phase (TUNE_AP_PHASE_MS, siehe tuneAfterRouter).
// Anmeldefehler (202/15) brechen nicht ab: bei schwachem Funk kommen sie trotz richtigem Passwort vor (gemessen).
static void tuneLoop() {
    if(!s_tuneLoaded) {
        WifiTuneStats st;
        loadWifiTuneStats(st);
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        s_tuneStats = st;
        xSemaphoreGive(s_toolMutex);
        s_tuneLoaded = true;
    }
    if(s_tuneClearRequested) {
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        memset(&s_tuneStats, 0, sizeof(s_tuneStats));
        s_tuneResult = "none";
        s_tuneStep = 0;
        if(s_tuneState == TOOL_DONE)
            s_tuneState = TOOL_IDLE;
        s_tuneClearRequested = false;
        xSemaphoreGive(s_toolMutex);
        saveWifiTuneStats(s_tuneStats);
        logEventf(Ev::WIFI_TUNE_CLEARED, "WiFi tune cleared");
    }
    if(s_tuneState == TOOL_REQUESTED) {
        if(isTsfCaptureBusy())
            return; // Beacon-Erfassung erst fertig werden lassen (sie stellt den Kanal um)
        if(g_systemSettings->externalSSID[0] == '\0') {
            xSemaphoreTake(s_toolMutex, portMAX_DELAY);
            s_tuneResult = "no_network";
            s_tuneState = TOOL_DONE;
            xSemaphoreGive(s_toolMutex);
            logEventf(Ev::WIFI_TUNE_FAILED, "WiFi tune failed: no_network");
            return;
        }
        beginTool();
        WiFi.disconnect(false);
        s_tuneIdx = 0;
        s_tunePhase = TP_PAUSE;
        s_tunePhaseMs = millis();
        s_tuneApCounting = false;
        s_tuneApIp = 0;
        s_tunePhone = WiFi.softAPgetStationNum() > 0; // Handy-Phasen nur, wenn jemand am Hotspot misst
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        s_tuneStats.ch = s_netLast.staCh; // zuletzt bekannter Router-Kanal; nach der ersten Verbindung der echte
        s_tuneStep = 0;
        s_tuneState = TOOL_RUNNING;
        xSemaphoreGive(s_toolMutex);
        logEventf(Ev::WIFI_TUNE_STARTED, "WiFi tune started: %u combos%s", (unsigned)WIFI_TUNE_COMBOS,
                  s_tunePhone ? ", with hotspot client" : "");
        return;
    }
    if(s_tuneState != TOOL_RUNNING)
        return;

    const int8_t tx = TX_LEVELS[s_tuneIdx / WIFI_TUNE_BW_COUNT];
    const uint8_t bw = TUNE_BW[s_tuneIdx % WIFI_TUNE_BW_COUNT];
    WifiTuneStat& c = s_tuneStats.c[s_tuneIdx];
    const unsigned long elapsed = millis() - s_tunePhaseMs;

    switch(s_tunePhase) {
    case TP_PAUSE:
        if(elapsed < TUNE_PAUSE_MS)
            return;
        applyStaRadio(tx, bw);
        serialPrintf("WiFi tune: Schritt %u, %.2f dBm bw %u", (unsigned)s_tuneIdx, tx / 4.0, (unsigned)bw);
        s_lastDisconnectReason = 0;
        WiFi.begin(g_systemSettings->externalSSID, g_systemSettings->externalPW[0] ? g_systemSettings->externalPW : nullptr);
        s_tunePhase = TP_CONNECT;
        s_tunePhaseMs = millis();
        return;

    case TP_CONNECT:
        if(WiFi.status() == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0) {
            const int rssi = WiFi.RSSI();
            xSemaphoreTake(s_toolMutex, portMAX_DELAY);
            c.ok++;
            c.tries++;
            c.msSum += elapsed;
            c.rssiSum += rssi;
            if(currentChannel())
                s_tuneStats.ch = currentChannel(); // Kanal, auf dem dieser Lauf tatsächlich misst
            xSemaphoreGive(s_toolMutex);
            serialPrintf("WiFi tune: %.2f dBm bw %u ok %lu ms rssi %d, ch %u, %d am Hotspot", tx / 4.0, (unsigned)bw,
                         elapsed, rssi, (unsigned)currentChannel(), (int)WiFi.softAPgetStationNum());
            tunePingStart((uint32_t)WiFi.gatewayIP()); // Router anpingen, solange verbunden
            s_tunePhase = TP_PING;
            s_tunePhaseMs = millis();
        } else if(elapsed >= TUNE_ATTEMPT_TIMEOUT_MS) {
            xSemaphoreTake(s_toolMutex, portMAX_DELAY);
            c.tries++;
            c.lastReason = s_lastDisconnectReason;
            xSemaphoreGive(s_toolMutex);
            serialPrintf("WiFi tune: %.2f dBm bw %u failed reason %u, %d am Hotspot", tx / 4.0, (unsigned)bw,
                         (unsigned)c.lastReason, (int)WiFi.softAPgetStationNum());
            tuneAfterRouter();
        }
        return;

    case TP_PING: {
        // Fertig, sobald alle Pings beantwortet bzw. abgelaufen sind (Sicherheitsgrenze 5 s)
        if(!tunePingDone() && elapsed < 5000)
            return;
        uint16_t sent, recv;
        uint32_t rtt;
        tunePingTake(sent, recv, rtt);
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        c.pingSent += sent;
        c.pingRecv += recv;
        c.pingRttSum += rtt;
        xSemaphoreGive(s_toolMutex);
        serialPrintf("WiFi tune: %.2f dBm bw %u Router-Ping %u/%u %lu ms", tx / 4.0, (unsigned)bw, (unsigned)recv,
                     (unsigned)sent, (unsigned long)(recv ? rtt / recv : 0));
        tuneAfterRouter();
        return;
    }

    case TP_AP:
        // Mindestens TUNE_AP_PHASE_MS, und bis der Ping ans Handy fertig ist (Sicherheitsgrenze + 3 s)
        if(elapsed < TUNE_AP_PHASE_MS || (!tunePingDone() && elapsed < TUNE_AP_PHASE_MS + 3000))
            return;
        tuneFinishApPhase(tx, c);
        return;
    }
}

// Hauptthread: führt Suche und Test schrittweise aus (blockiert nie)
static void wifiToolsLoop() {
    // Suche/Anmeldung der Sitzung läuft (höchstens wenige Sekunden): neue Aufträge warten
    if(!s_toolActive && homeBusy())
        return;
    // --- Suche ---
    if(s_scanState == TOOL_REQUESTED) {
        beginTool();
        // Läuft gerade nur ein Verbindungsaufbau (nicht verbunden), schlägt der Scan fehl →
        // STA-Versuch anhalten und nach dem Scan neu verbinden
        s_scanNeedsReconnect = !s_staWasConnected && s_modeBeforeTool != WIFI_MODE_AP
                               && s_modeBeforeTool != WIFI_MODE_NULL;
        if(s_scanNeedsReconnect)
            WiFi.disconnect(false);
        int r = WiFi.scanNetworks(true, false); // asynchron, ohne versteckte Netze
        s_toolStartMs = millis();
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        s_scanState = TOOL_RUNNING;
        xSemaphoreGive(s_toolMutex);
        if(r == WIFI_SCAN_FAILED)
            s_toolStartMs -= SCAN_TIMEOUT_MS; // im nächsten Durchlauf als fehlgeschlagen behandeln
        logEventf(Ev::WIFI_SCAN_STARTED, "WiFi scan started");
    } else if(s_scanState == TOOL_RUNNING) {
        int n = WiFi.scanComplete();
        if(n >= 0) {
            collectScanResults(n);
            WiFi.scanDelete();
            endTool(s_scanNeedsReconnect);
        } else if(n == WIFI_SCAN_FAILED || millis() - s_toolStartMs >= SCAN_TIMEOUT_MS) {
            WiFi.scanDelete();
            endTool(s_scanNeedsReconnect);
            xSemaphoreTake(s_toolMutex, portMAX_DELAY);
            s_scanCount = 0;
            s_scanFailed = true;
            s_scanState = TOOL_DONE;
            xSemaphoreGive(s_toolMutex);
            logEventf(Ev::WIFI_SCAN_FAIL, "WiFi scan failed");
        }
    }

    // --- Verbindungstest ---
    if(s_testState == TOOL_REQUESTED) {
        beginTool();
        // Maske = gespeichertes Passwort des Feldes
        const char* pw = s_testPw;
        if(strcmp(s_testPw, PASSWORD_MASK) == 0)
            pw = s_testSlot == 2 ? g_systemSettings->externalPW2 : g_systemSettings->externalPW;
        WiFi.disconnect(false);
        s_lastDisconnectReason = 0;
        applyStaRadio(g_systemSettings->txPower, g_systemSettings->staBandwidth);
        WiFi.begin(s_testSsid, pw[0] ? pw : nullptr);
        s_toolStartMs = millis();
        xSemaphoreTake(s_toolMutex, portMAX_DELAY);
        s_testState = TOOL_RUNNING;
        xSemaphoreGive(s_toolMutex);
        logEventf(Ev::WIFI_TEST_STARTED, "WiFi test: %s", s_testSsid); // SSID nur seriell
    } else if(s_testState == TOOL_RUNNING) {
        uint8_t reason = s_lastDisconnectReason;
        unsigned long elapsed = millis() - s_toolStartMs;
        if(WiFi.status() == WL_CONNECTED) {
            finishTest("ok");
        } else if(reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT
                  || reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_MIC_FAILURE) {
            finishTest("wrong_password");
        } else if(reason == WIFI_REASON_NO_AP_FOUND && elapsed >= 5000) {
            // Netz nicht gefunden: dem Stack ein paar Sekunden für weitere Versuche lassen
            finishTest("not_found");
        } else if(elapsed >= WIFI_TEST_TIMEOUT_MS) {
            finishTest(reason == WIFI_REASON_NO_AP_FOUND ? "not_found" : (reason ? "failed" : "timeout"));
        }
    }

    tuneLoop();
}
