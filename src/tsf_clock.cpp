// TSF-Uhrzeit-Fallback — Implementierung
// Erfasst Beacon-Frames per Promiscuous-Modus, berechnet mittels Medianfilter
// und Ausreißerelimination einen Unix-Zeitstempel und setzt damit die Systemzeit.
// Gemerkt wird je Router ein Eintrag: Mehrere WLANs eines Routers teilen sich einen TSF-Zähler und werden
// zusammengefasst (tsfSameRouter). Neue Router werden per Quality-Score (RSSI + Laufzeit) gegen schwächere
// Einträge ausgetauscht, nur ab MIN_NEW_RSSI.
// Darf die Lampe den Kanal wechseln (kein Heimnetz verbunden, kein Gerät am Hotspot), hört sie nacheinander
// mehrere Kanäle ab: beim Snapshot alle, im Fallback zuerst die der gespeicherten Router (siehe doc/tsf-uhrzeit.md).
// Jeder Beacon bekommt beim Empfang einen monotonen esp_timer-Zeitstempel, damit die Unix-Zeit
// exakt zum Empfangszeitpunkt (und nicht zum Scan-Start oder -Ende) berechnet wird.
// Gang je Router: Kalman-Filter mit Prüfungen auf Ausrutscher, Zählersprünge und Gangänderungen (tsfKalmanStep,
// doc/plan-gangmessung.md); jeder NTP-Snapshot ist ein Messpunkt. Einträge mit unplausiblem Gang (> 200 ppm)
// werden gelöscht, damit andere Router ihren Platz bekommen.
#include "tsf_clock.h"
#include "wifi_controller.h" // wifiSessionActive: während der Bediensitzung nicht erfassen
#include "store.h"
#include "debug_utils.h"
#include "system_utils.h"
#include "event_log.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_timer.h>
#include <sys/time.h>
#include <algorithm>
#include <atomic>
#include <ArduinoJson.h>
#include "clock_sync.h"
#include "tsf_math.h"
#include <climits>
#include <mbedtls/base64.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#define MIN_VALID_EPOCH_US (1577836800ULL * 1000000ULL) // 2020-01-01: alles davor gilt als "Uhrzeit unbekannt"
#define MAX_DEVIATION_US 30000000ULL // Schätzungen weiter als 30 s vom Median entfernt sind Ausreißer
#define MIN_NEW_RSSI (-85)           // neue Router erst ab dieser Signalstärke aufnehmen (schwächere hört man unzuverlässig)
#define DWELL_SINGLE_MS 2000         // ohne Kanalwechsel: so lange auf dem aktuellen Kanal lauschen
#define DWELL_HOP_MS 300             // mit Kanalwechsel: je Kanal (Beacons kommen alle ~102 ms → 2–3 je Router)
#define FALLBACK_ENOUGH 5            // Fallback: ab so vielen gehörten gespeicherten Routern nicht weitersuchen
#define WAIT_STA_OFF_MS 1500         // Snapshot: so lange auf das Trennen des Heimnetzes warten (sonst kein Kanalwechsel)

static const SystemSettings* g_settings = nullptr;
static WiFiTestTracker* g_tracker = nullptr;

static TsfEntry g_storedEntries[MAX_TSF_ENTRIES];
static uint8_t g_storedCount = 0;

// Veröffentlichte Kopie der Bezugspunkte für getTsfStatusJson() (Webserver-Task): loop() ändert
// g_storedEntries beim Snapshot/Rebase; der Handler liest nur diese Kopie unter dem Mutex.
static TsfEntry s_pubEntries[MAX_TSF_ENTRIES];
static uint8_t s_pubCount = 0;
static TsfCheck s_pubCheck = {};
static StaticSemaphore_t s_pubMutexBuf;
static SemaphoreHandle_t s_pubMutex = xSemaphoreCreateMutexStatic(&s_pubMutexBuf);

// Zusammenfassung des letzten Snapshots (summarizeSnapshot): Reichweite ohne NTP und Ehrlichkeit des Modells.
// Wird mit den Bezugspunkten im Flash gespeichert (übersteht Deep Sleep und Stromausfall); aps = 0: noch keine.
static TsfCheck g_check = {};

// Kopiert Bezugspunkte und Zusammenfassung für den Webserver (nach jeder Änderung in loop() aufrufen)
static void publishEntries() {
    xSemaphoreTake(s_pubMutex, portMAX_DELAY);
    memcpy(s_pubEntries, g_storedEntries, sizeof(s_pubEntries));
    s_pubCount = g_storedCount;
    s_pubCheck = g_check;
    xSemaphoreGive(s_pubMutex);
}

struct CapturedBeacon {
    uint8_t bssid[6];
    uint64_t tsf_us;
    int64_t monoUs; // esp_timer-Zeit beim Empfang des Beacons
    int8_t rssi;
    uint8_t channel; // Kanal laut Beacon (sonst der, auf dem empfangen wurde)
};

#define MAX_CAPTURE 64 // alle BSSIDs (auch mehrere WLANs je Router) über alle Kanäle
static CapturedBeacon g_capturedBeacons[MAX_CAPTURE];
static volatile uint8_t g_capturedBeaconCount = 0;

static uint64_t g_captureUnixUs = 0; // Unix-Zeit beim Scan-Start ...
static int64_t g_captureMonoUs = 0;  // ... und die zugehörige esp_timer-Zeit
static volatile bool g_captureRunning = false;

// Kanalplan der laufenden Erfassung: der Reihe nach je g_dwellMs lauschen
static uint8_t g_plan[TSF_MAX_CHANNEL];
static uint8_t g_planCount = 0;
static uint8_t g_planIdx = 0;
static uint8_t g_planKnown = 0;      // Fallback: so viele Kanäle vorn stammen von gespeicherten Routern
static uint16_t g_dwellMs = DWELL_SINGLE_MS;
static unsigned long g_dwellStartMs = 0;
static uint8_t g_origChannel = 0;    // Kanal vor der Erfassung (danach wiederherstellen)
static wifi_second_chan_t g_origSecond = WIFI_SECOND_CHAN_NONE;
static bool g_channelChanged = false;
static uint8_t g_lastPlanCount = 0; // für den Status: Kanäle der letzten Erfassung
static unsigned long g_ntpSyncedAtMs = 0;

static volatile bool g_ntpSyncedTrigger = false;
static bool g_snapshotScheduled = false;
static volatile bool g_fallbackTrigger = false; // Auftrag nach gescheitertem NTP-Versuch (requestTsfFallback)
static bool g_fallbackScheduled = false;

static const char* g_lastCalcResult = "none"; // nur String-Literale zuweisen (wird aus dem Web-Task gelesen)
static uint8_t g_lastCalcAps = 0;
static uint32_t g_lastCalcDeviationMs = 0; // mittlere Abweichung der AP-Schätzungen vom Median
static uint32_t g_lastCalcMaxDevMs = 0;    // größte Abweichung einer AP-Schätzung vom Median (schlechtester Fall)
static uint8_t g_lastCalcGen = 0;          // Generation der verwendeten Bezüge (0 = nur NTP-Anker)

// Läuft im WiFi-Task (nicht in einer ISR) für jedes empfangene Management-Frame; filtert auf
// Beacon-Frames und speichert pro AP (BSSID) genau einen TSF-Wert, RSSI und Empfangszeitpunkt
static void IRAM_ATTR beaconRxCallback(void* buf, wifi_promiscuous_pkt_type_t type) {
    if(!g_captureRunning)
        return;
    if(type != WIFI_PKT_MGMT)
        return;
    if(g_capturedBeaconCount >= MAX_CAPTURE)
        return;

    wifi_promiscuous_pkt_t* pkt = (wifi_promiscuous_pkt_t*)buf;
    uint8_t* payload = pkt->payload;
    uint16_t len = pkt->rx_ctrl.sig_len;

    if(len < 36)
        return;
    if(payload[0] != 0x80 || payload[1] != 0x00)
        return;

    uint8_t bssid[6];
    memcpy(bssid, payload + 16, 6);

    for(uint8_t i = 0; i < g_capturedBeaconCount; i++) {
        if(memcmp(g_capturedBeacons[i].bssid, bssid, 6) == 0)
            return;
    }

    uint64_t tsf;
    memcpy(&tsf, payload + 24, 8);
    if(tsf > TSF_MAX_US)
        return; // passt nicht in den Speicher (48 Bit ≈ 8,9 Jahre): unplausibler Zähler, Router auslassen
    const int64_t monoUs = esp_timer_get_time();
    // Kanal aus dem Beacon: auf dem Nachbarkanal empfangene Router stehen dort richtig drin
    uint8_t ch = tsfBeaconChannel(payload, len > 4 ? len - 4 : len); // ohne Prüfsumme
    if(ch == 0)
        ch = pkt->rx_ctrl.channel;

    uint8_t idx = g_capturedBeaconCount;
    memcpy(g_capturedBeacons[idx].bssid, bssid, 6);
    g_capturedBeacons[idx].tsf_us = tsf;
    g_capturedBeacons[idx].monoUs = monoUs;
    g_capturedBeacons[idx].rssi = pkt->rx_ctrl.rssi;
    g_capturedBeacons[idx].channel = ch;
    // Barriere: der Eintrag muss vollständig geschrieben sein, bevor der Zähler ihn sichtbar macht
    // (der Hauptthread liest nur Einträge < g_capturedBeaconCount)
    std::atomic_thread_fence(std::memory_order_release);
    g_capturedBeaconCount = idx + 1; // kein ++ auf volatile (C++20 deprecated)
}

// Darf die Erfassung den Funkkanal wechseln? Nicht, solange das Heimnetz verbunden ist (der Treiber lässt es
// nicht zu) oder ein Gerät am Hotspot hängt (es würde getrennt)
static bool channelSwitchAllowed() {
    wifi_ap_record_t info;
    if(esp_wifi_sta_get_ap_info(&info) == ESP_OK)
        return false;
    return WiFi.softAPgetStationNum() == 0;
}

// Erlaubter Kanalbereich laut Ländereinstellung des WLAN-Treibers
static void channelRange(uint8_t* first, uint8_t* last) {
    wifi_country_t c = {};
    esp_wifi_get_country(&c);
    *first = c.schan >= 1 ? c.schan : 1;
    uint16_t l = (uint16_t)*first + (c.nchan > 0 ? c.nchan : 11) - 1;
    *last = l > TSF_MAX_CHANNEL ? TSF_MAX_CHANNEL : (uint8_t)l;
}

// Kanalplan festlegen: ohne Kanalwechsel nur der aktuelle Kanal (2 s); beim Snapshot der aktuelle und dann
// alle übrigen; im Fallback zuerst die Kanäle der gespeicherten Router, danach der Rest (je 300 ms)
static void buildPlan(bool snapshot) {
    g_planCount = 0;
    g_planKnown = 0;
    g_planIdx = 0;
    g_channelChanged = false;
    g_origChannel = 0;
    g_origSecond = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&g_origChannel, &g_origSecond);
    if(!channelSwitchAllowed()) {
        g_plan[g_planCount++] = g_origChannel;
        g_planKnown = 1;
        g_dwellMs = DWELL_SINGLE_MS;
        return;
    }
    g_dwellMs = DWELL_HOP_MS;
    uint8_t first, last;
    channelRange(&first, &last);
    if(snapshot) {
        g_plan[g_planCount++] = g_origChannel;
        for(uint8_t ch = first; ch <= last; ch++)
            if(ch != g_origChannel)
                g_plan[g_planCount++] = ch;
        g_planKnown = g_planCount;
    } else {
        g_planCount = tsfFallbackChannels(g_storedEntries, g_storedCount, first, last, g_plan, &g_planKnown);
        if(g_planCount == 0)
            g_plan[g_planCount++] = g_origChannel;
    }
}

// Auf Kanal ch umschalten (falls nötig); false = abgelehnt (z. B. außerhalb der Ländereinstellung)
static bool tuneTo(uint8_t ch) {
    uint8_t cur = 0;
    wifi_second_chan_t sec;
    esp_wifi_get_channel(&cur, &sec);
    if(cur == ch)
        return true;
    if(esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE) != ESP_OK)
        return false;
    g_channelChanged = true;
    return true;
}

// Zum nächsten Kanal des Plans ab g_planIdx gehen, der sich einstellen lässt; false = keiner mehr
static bool tuneToPlan() {
    while(g_planIdx < g_planCount) {
        if(tuneTo(g_plan[g_planIdx])) {
            g_dwellStartMs = millis();
            return true;
        }
        g_planIdx++;
    }
    return false;
}

// Aktiviert den Promiscuous-Modus und startet die Beacon-Erfassung nach dem Kanalplan;
// speichert Unix- und Monotonzeit als gemeinsame Referenz für spätere Berechnungen.
// Gibt false zurück wenn der Promiscuous-Modus nicht gestartet werden konnte.
static bool startCapture(bool snapshot) {
    g_capturedBeaconCount = 0;
    buildPlan(snapshot);
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    g_captureUnixUs = (uint64_t)tv.tv_sec * 1000000ULL + tv.tv_usec;
    g_captureMonoUs = esp_timer_get_time();

    wifi_promiscuous_filter_t filter = {};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(beaconRxCallback);
    g_captureRunning = true;
    if(esp_wifi_set_promiscuous(true) != ESP_OK) {
        g_captureRunning = false;
        esp_wifi_set_promiscuous_rx_cb(nullptr);
        return false;
    }
    if(!tuneToPlan()) { // kein Kanal einstellbar: auf dem aktuellen bleiben
        g_plan[0] = g_origChannel;
        g_planCount = 1;
        g_planIdx = 0;
        g_dwellStartMs = millis();
    }
    return true;
}

// Beendet den Promiscuous-Modus, deregistriert den Beacon-Callback und stellt den Kanal wieder ein: läuft der
// Hotspot, seinen eigenen (er kann während der Erfassung gestartet worden sein), sonst den vorigen
static void stopCapture() {
    g_captureRunning = false; // zuerst: der Callback ignoriert danach alle Pakete
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    if(g_channelChanged) {
        uint8_t ch = g_origChannel;
        wifi_second_chan_t sec = g_origSecond;
        wifi_mode_t mode = WIFI_MODE_NULL;
        wifi_config_t ap = {};
        if(esp_wifi_get_mode(&mode) == ESP_OK && (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA) &&
           esp_wifi_get_config(WIFI_IF_AP, &ap) == ESP_OK && ap.ap.channel != 0 && ap.ap.channel != g_origChannel) {
            ch = ap.ap.channel;
            sec = WIFI_SECOND_CHAN_NONE;
        }
        if(ch != 0)
            esp_wifi_set_channel(ch, sec);
    }
    g_channelChanged = false;
    g_lastPlanCount = g_planIdx < g_planCount ? g_planIdx + 1 : g_planCount;
}

// Fallback: wie viele gespeicherte Router sind schon gehört worden?
static uint8_t heardStoredCount() {
    const uint8_t count = g_capturedBeaconCount;
    std::atomic_thread_fence(std::memory_order_acquire);
    uint8_t heard = 0;
    for(uint8_t s = 0; s < g_storedCount; s++)
        for(uint8_t n = 0; n < count; n++)
            if(g_storedEntries[s].bssid_id == tsfBssidId(g_capturedBeacons[n].bssid)) {
                heard++;
                break;
            }
    return heard;
}

// Berechnet den Quality-Score eines Eintrags:
// score = (rssi + 100) + min(tsf_tage, 365) [+ 365 mit bekanntem Gang, siehe keepScore]
// Lange Laufzeit (stabiler AP) wird stark gewichtet, RSSI ist sekundär.
static int calcScore(int8_t rssi, uint64_t tsf_us) {
    int rssi_score = (int)rssi + 100;
    if(rssi_score < 0)
        rssi_score = 0;
    uint64_t days = tsf_us / (86400ULL * 1000000ULL);
    if(days > 365)
        days = 365;
    return rssi_score + (int)days;
}

// Index des gespeicherten Eintrags mit dieser BSSID (verglichen werden die letzten 3 Bytes), -1 = keiner
static int findStored(const uint8_t* bssid) {
    const uint32_t id = tsfBssidId(bssid);
    for(uint8_t s = 0; s < g_storedCount; s++)
        if(g_storedEntries[s].bssid_id == id)
            return s;
    return -1;
}

// Unix-Zeit beim Empfang eines erfassten Beacons (Systemzeit beim Scan-Start + Abstand auf der esp_timer-Uhr)
static uint64_t beaconUnixUs(const CapturedBeacon& b) {
    return g_captureUnixUs + (uint64_t)(b.monoUs - g_captureMonoUs);
}

// Bester erfasster Beacon für den gespeicherten Eintrag s (-1 = keiner gehört). Mehrere WLANs können dieselbe
// Kennung haben (Haupt- und Gastnetz: nur das erste BSSID-Byte unterscheidet sich). Meist teilen sie sich den
// Zähler; laufen sie getrennt, gilt der Beacon, dessen Zähler zum gespeicherten Bezug passt
// (tsfCounterMismatchUs) — sonst spränge der Eintrag je nach Empfangsreihenfolge zwischen zwei Uhren.
// Im Fallback ist die Systemzeit evtl. falsch; der Vergleich zwischen den Kandidaten bleibt brauchbar, solange
// sich ihre Zähler um mehr unterscheiden als die Uhr danebenliegt.
static int bestBeaconFor(uint8_t s, uint8_t count) {
    const TsfEntry& e = g_storedEntries[s];
    int best = -1;
    uint64_t bestMis = UINT64_MAX;
    for(uint8_t n = 0; n < count; n++) {
        const CapturedBeacon& b = g_capturedBeacons[n];
        if(tsfBssidId(b.bssid) != e.bssid_id)
            continue;
        const uint64_t mis = tsfCounterMismatchUs(e, b.tsf_us, beaconUnixUs(b));
        if(mis < bestMis) {
            bestMis = mis;
            best = n;
        }
    }
    return best;
}

// Score eines gespeicherten Eintrags beim Verdrängen: Ein bekannter Gang ist mehr wert als jede Laufzeit
// (er braucht mehrere Snapshots) — sonst verdrängten lang laufende fremde Router ihn ständig.
static int keepScore(const TsfEntry& e) {
    return calcScore(e.rssi, e.tsf_us) + (tsfDriftKnown(e) ? 365 : 0);
}

// Wurde bei der letzten Erfassung auf dem Kanal dieses Eintrags gelauscht? (Nur dann sagt "nicht gehört" etwas)
static bool channelListened(const TsfEntry& e) {
    if(e.channel == 0)
        return true;
    for(uint8_t i = 0; i < g_lastPlanCount && i < g_planCount; i++)
        if(g_plan[i] == e.channel)
            return true;
    return false;
}

// Ergebnisse der Kalman-Schritte eines Snapshots (für Zusammenfassung und Ehrlichkeitsprüfung)
struct KfStats {
    uint8_t n[5] = {}; // je TSF_KF_UPDATED … TSF_KF_RESTART
    uint8_t changes = 0;
    float nisSum = 0;
};

// Kalman-Schritt für einen gespeicherten Router mit dem passenden Beacon b (Rechnung in lib/lamp_logic/tsf_math.cpp,
// getestet in test/native, Verfahren in doc/plan-gangmessung.md). Alles außer einem normalen Update wird
// protokolliert, z. B. "TSF: kf 3a:4f:c1 verworfen +812ms" oder "TSF: kf 3a:4f:c1 Gang neu -12.18ppm".
static void kalmanStep(TsfEntry& e, const CapturedBeacon& b, KfStats& st) {
    float nis = 0;
    const int32_t before = e.drift_cppb;
    const uint8_t r = tsfKalmanStep(e, b.tsf_us, beaconUnixUs(b), &nis);
    const uint8_t kind = r & 0x0f;
    if(kind < 5)
        st.n[kind]++;
    e.rssi = b.rssi; // aktuellere Messwerte; Kanal: dort sucht der nächste Fallback zuerst
    if(b.channel >= 1 && b.channel <= TSF_MAX_CHANNEL)
        e.channel = b.channel;
    if(kind != TSF_KF_REJECTED)
        e.gen = 0; // Bezug kommt jetzt (gefiltert) aus NTP
    if(kind == TSF_KF_UPDATED)
        st.nisSum += nis;
    const uint32_t id = e.bssid_id;
    char what[28] = "";
    if(kind == TSF_KF_REJECTED)
        snprintf(what, sizeof(what), "verworfen (%u.)", (unsigned)e.rej_n);
    else if(kind == TSF_KF_PHASE_RESET)
        snprintf(what, sizeof(what), "Zaehlersprung");
    else if(kind == TSF_KF_DRIFT_RESET)
        snprintf(what, sizeof(what), "Gang neu %+.2fppm", e.drift_cppb * 1e-5);
    else if(kind == TSF_KF_RESTART)
        snprintf(what, sizeof(what), "Neustart");
    else if(r & TSF_KF_CHANGE)
        snprintf(what, sizeof(what), "Gangaenderung %+.2fppm", (e.drift_cppb - before) * 1e-5);
    if(r & TSF_KF_CHANGE)
        st.changes++;
    if(what[0] == '\0')
        return;
    serialPrintf("TSF: kf %02x:%02x:%02x %s", (unsigned)(id >> 16) & 0xff, (unsigned)(id >> 8) & 0xff,
                 (unsigned)id & 0xff, what);
    logEvent(Ev::TSF_DRIFT); // Werte nur seriell
}

// Zusammenfassung nach dem Snapshot (g_check, wird mit der Liste gespeichert): Ehrlichkeit des Modells (geglättetes
// Mittel von ν²/S, ≈ 1 = Annahmen stimmen) und Reichweite = Median der Router mit bekanntem Gang (gen 0); ist das
// Modell zu optimistisch (Mittel > 1), wird die Unsicherheit entsprechend hochskaliert.
static void summarizeSnapshot(const KfStats& st) {
    float nis = g_check.nisX100 > 0 ? g_check.nisX100 / 100.0f : 1.0f;
    if(st.n[TSF_KF_UPDATED] > 0)
        nis = 0.9f * nis + 0.1f * (st.nisSum / st.n[TSF_KF_UPDATED]);
    g_check.nisX100 = (uint16_t)(nis * 100 > 65535 ? 65535 : nis * 100 + 0.5f);
    uint32_t reach[MAX_TSF_ENTRIES];
    uint8_t n = 0;
    for(uint8_t s = 0; s < g_storedCount; s++)
        if(g_storedEntries[s].gen == 0 && tsfDriftKnown(g_storedEntries[s]))
            reach[n++] = tsfReachS(g_storedEntries[s], nis);
    if(n >= 3) {
        std::sort(reach, reach + n);
        g_check.reachS = reach[n / 2];
        g_check.aps = n;
    }
    serialPrintf("TSF: kf %u ok, %u verworfen, %u Sprung, %u Gang neu, %u Neustart, %u Aenderung; nis %.2f, "
                 "Reichweite %lu d (%u APs)",
                 st.n[TSF_KF_UPDATED], st.n[TSF_KF_REJECTED], st.n[TSF_KF_PHASE_RESET], st.n[TSF_KF_DRIFT_RESET],
                 st.n[TSF_KF_RESTART], st.changes, nis, (unsigned long)(g_check.reachS / 86400), g_check.aps);
    logEvent(Ev::TSF_CHECK); // Werte nur seriell
}

// Router-Gruppen der Erfassung: group[n] = Index des ersten Beacons desselben Routers (gleicher TSF-Zähler)
static void groupByRouter(uint8_t count, uint8_t* group) {
    for(uint8_t n = 0; n < count; n++) {
        group[n] = n;
        const CapturedBeacon& b = g_capturedBeacons[n];
        for(uint8_t m = 0; m < n; m++) {
            if(group[m] != m)
                continue;
            const CapturedBeacon& r = g_capturedBeacons[m];
            if(tsfSameRouter(b.tsf_us, b.monoUs, r.tsf_us, r.monoUs)) {
                group[n] = m;
                break;
            }
        }
    }
}

// Verarbeitet einen NTP-Snapshot: je Router (mehrere WLANs zusammengefasst) einen Bezugspunkt.
// Bekannte Router werden aktualisiert (frischer NTP-Bezug, Gangmessung); weitere gespeicherte Einträge
// desselben Routers fliegen raus. Unbekannte Router (ab MIN_NEW_RSSI) kommen dazu oder verdrängen bei voller
// Liste den schwächsten nicht gehörten Eintrag (auf einem abgehörten Kanal), wenn ihr Score höher ist; gerade
// bezogene Router werden nie verdrängt. Nicht gehörte Router bleiben sonst unberührt in der Liste.
static void processSnapshot() {
    g_snapshotScheduled = false;
    uint8_t count = g_capturedBeaconCount;
    std::atomic_thread_fence(std::memory_order_acquire); // Gegenstück zur Barriere im Callback

    if(count == 0) {
        serialPrint("TSF: Snapshot: keine APs");
        return;
    }
    if(g_captureUnixUs < MIN_VALID_EPOCH_US) {
        // Ohne gültige Systemzeit wären die gespeicherten Referenzen wertlos
        serialPrint("TSF: snapshot discarded, time invalid");
        logEventf(Ev::TSF_SNAPSHOT_DISCARDED, "TSF: snapshot discarded, time invalid");
        return;
    }

    KfStats kf; // Ergebnisse der Kalman-Schritte → Zusammenfassung vor dem Speichern

    uint8_t group[MAX_CAPTURE];
    groupByRouter(count, group);

    uint8_t newAdded = 0, updated = 0, removed = 0, routers = 0;
    bool drop[MAX_TSF_ENTRIES] = {};
    bool fresh[MAX_TSF_ENTRIES] = {}; // in diesem Snapshot gehört und neu bezogen → nicht verdrängen
    bool handled[MAX_CAPTURE] = {}; // Router (erster Beacon der Gruppe) schon einem Eintrag zugeordnet

    // 1. Bekannte Router aktualisieren, Doppel desselben Routers zum Entfernen vormerken.
    // Mehrere WLANs eines Routers haben oft BSSIDs, die sich nur im ersten Byte unterscheiden (z. B. Gastnetz
    // 2E:… neben 2C:…) — gespeichert werden nur die letzten 3 Bytes, beide treffen also denselben Eintrag. Er wird
    // genau einmal bezogen, und zwar aus dem Beacon, dessen Zähler zu ihm passt (bestBeaconFor): Teilen sich die
    // WLANs den Zähler, ist das egal; laufen sie getrennt, bleibt der Eintrag bei derselben Uhr. Der gerade
    // bezogene Eintrag ist kein Doppel (sonst würde er gelöscht und verlöre Messpunkt und Gang), und die Gruppe
    // des anderen WLANs wird nicht als neuer Router aufgenommen (gleiche Kennung).
    int8_t bestOf[MAX_TSF_ENTRIES]; // je gespeichertem Eintrag der passende Beacon, -1 = nicht gehört
    for(uint8_t s = 0; s < g_storedCount; s++)
        bestOf[s] = (int8_t)bestBeaconFor(s, count);
    for(uint8_t g = 0; g < count; g++) {
        if(group[g] != g)
            continue;
        routers++;
        int keep = -1;
        bool matched = false; // Gruppe gehört zu einem gespeicherten Router (dann nicht als neu aufnehmen)
        for(uint8_t n = g; n < count; n++) {
            if(group[n] != g)
                continue;
            const int s = findStored(g_capturedBeacons[n].bssid);
            if(s < 0)
                continue;
            matched = true;
            if(fresh[s] || group[bestOf[s]] != g)
                continue; // schon bezogen bzw. passender Beacon in einer anderen Gruppe (getrennter Zähler)
            if(keep < 0) {
                keep = s;
                // NTP-Messpunkt zum Empfangszeitpunkt dieses Beacons (nicht zum Scan-Start) in den Filter
                kalmanStep(g_storedEntries[s], g_capturedBeacons[bestOf[s]], kf);
                fresh[s] = true;
                updated++;
            } else {
                drop[s] = true; // weiteres WLAN desselben Routers
            }
        }
        handled[g] = matched;
    }

    // Einträge mit unplausiblem Gang (> TSF_KF_MAX_PPM, z. B. +649 ppm) sind keine brauchbare Uhr: löschen, damit
    // ein anderer Router den Platz bekommt. Gehört ein solcher Router zu dieser Erfassung, wird er hier nicht
    // gleich wieder als neu aufgenommen (handled).
    uint8_t implausible = 0;
    for(uint8_t s = 0; s < g_storedCount; s++) {
        if(!drop[s] && tsfDriftImplausible(g_storedEntries[s])) {
            drop[s] = true;
            implausible++;
            const uint32_t id = g_storedEntries[s].bssid_id;
            serialPrintf("TSF: %02x:%02x:%02x geloescht, Gang %+.0fppm unplausibel", (unsigned)(id >> 16) & 0xff,
                         (unsigned)(id >> 8) & 0xff, (unsigned)id & 0xff, g_storedEntries[s].drift_cppb * 1e-5);
        }
    }

    // Vorgemerkte Doppel entfernen (Liste zusammenschieben)
    uint8_t w = 0;
    for(uint8_t s = 0; s < g_storedCount; s++) {
        if(drop[s]) {
            removed++;
            continue;
        }
        fresh[w] = fresh[s];
        g_storedEntries[w++] = g_storedEntries[s];
    }
    g_storedCount = w;

    // 2. Unbekannte Router: stärkstes WLAN der Gruppe nehmen, ab MIN_NEW_RSSI aufnehmen
    for(uint8_t g = 0; g < count; g++) {
        if(group[g] != g || handled[g])
            continue;
        uint8_t best = g;
        for(uint8_t n = g + 1; n < count; n++)
            if(group[n] == g && g_capturedBeacons[n].rssi > g_capturedBeacons[best].rssi)
                best = n;
        const CapturedBeacon& b = g_capturedBeacons[best];
        if(b.rssi < MIN_NEW_RSSI)
            continue;
        TsfEntry newEntry;
        tsfInitEntry(newEntry, b.bssid, b.tsf_us, g_captureUnixUs + (uint64_t)(b.monoUs - g_captureMonoUs), b.rssi,
                     b.channel, 0);

        if(g_storedCount < MAX_TSF_ENTRIES) {
            fresh[g_storedCount] = true;
            g_storedEntries[g_storedCount++] = newEntry;
            newAdded++;
            continue;
        }

        // Liste voll: schwächsten Eintrag suchen und ggf. ersetzen. Nur Einträge, die diesmal nicht gehört
        // wurden, obwohl auf ihrem Kanal gelauscht wurde — gerade bezogene und solche auf nicht abgehörten
        // Kanälen (Snapshot nur auf einem Kanal) bleiben.
        int worstIdx = -1;
        int worstScore = INT_MAX;
        for(uint8_t s = 0; s < g_storedCount; s++) {
            if(fresh[s] || !channelListened(g_storedEntries[s]))
                continue;
            const int sc = keepScore(g_storedEntries[s]);
            if(sc < worstScore) {
                worstScore = sc;
                worstIdx = s;
            }
        }
        if(worstIdx >= 0 && calcScore(newEntry.rssi, newEntry.tsf_us) > worstScore) {
            g_storedEntries[worstIdx] = newEntry;
            fresh[worstIdx] = true; // nicht gleich vom nächsten neuen Router wieder verdrängen
            newAdded++;
        }
    }

    summarizeSnapshot(kf);
    saveTsfEntries(g_storedEntries, g_storedCount, g_check);
    publishEntries(); // Zeit des Snapshots = neuester NTP-Bezug der Liste (siehe getTsfStatusJson)

    char msg[52];
    snprintf(msg, sizeof(msg), "TSF: snapshot %d new, %d replaced, %d total", newAdded, updated, g_storedCount);
    logEvent(Ev::TSF_SNAPSHOT); // Werte nur seriell
    serialPrint(msg);
    serialPrintf("TSF: %u Beacons, %u Router auf %u Kanaelen, %u Doppel, %u unplausibel entfernt", (unsigned)count,
                 (unsigned)routers, (unsigned)g_lastPlanCount, (unsigned)(removed - implausible),
                 (unsigned)implausible);
}

// Eintrag für "zu wenig brauchbare APs" ins Ergebnis und ins Event-Log
static void reportInsufficient(uint8_t aps) {
    g_lastCalcResult = "insufficient";
    g_lastCalcAps = aps;
    char msg[52];
    snprintf(msg, sizeof(msg), "TSF: too few APs (%d)", aps);
    logEvent(Ev::TSF_TOO_FEW_APS); // Werte nur seriell
    serialPrint(msg);
}

struct Estimate {
    uint64_t unixUs;  // geschätzte Unix-Zeit zum Zeitpunkt nowMonoUs
    uint8_t stored;   // Index in g_storedEntries
    uint8_t captured; // Index in g_capturedBeacons
    uint8_t gen;      // Generation des verwendeten Bezugs
};

// Berechnet die aktuelle Unix-Zeit aus TSF-Differenzen zwischen gespeicherten Bezugspunkten und neuen
// Beacon-Messungen — immer absolut aus den Bezügen, nie aufbauend auf einer früheren TSF-Uhrzeit.
// Alle gehörten Bezüge zählen (NTP-Anker und abgeleitete): Der Median verhindert, dass ein abgeleiteter
// Bezug Fehler weiterträgt, und mehr APs machen das Ergebnis robuster. Eine Simulation (7 Tage ohne NTP,
// Berechnung alle 5 h) zeigte: Fehler addieren sich so nicht; der Langzeitfehler ist die Quarz-Drift der
// APs seit dem letzten NTP. Eine Beschränkung auf NTP-Anker brachte keine Genauigkeit, aber 20× öfter
// „zu wenige APs“.
//  1. Ausreißer (> 30 s vom Median) werden verworfen, der Median der übrigen wird Systemzeit.
//  2. Neu gestartete APs (Zähler zurückgesetzt) und Ausreißer werden neu basiert, mit Generation
//     = höchste Generation der verwendeten Bezüge + 1 (nur zur Information: wie weit vom NTP-Anker).
static void processFallback() {
    g_fallbackScheduled = false;
    const uint8_t newCount = g_capturedBeaconCount;
    std::atomic_thread_fence(std::memory_order_acquire); // Gegenstück zur Barriere im Callback

    if(newCount == 0 || g_storedCount == 0) {
        g_lastCalcResult = "insufficient";
        g_lastCalcAps = 0;
        logEventf(Ev::TSF_NO_DATA, "TSF: fallback has no data");
        return;
    }

    // Alle Schätzungen beziehen sich auf diesen Zeitpunkt ("jetzt")
    const int64_t nowMonoUs = esp_timer_get_time();

    Estimate est[MAX_TSF_ENTRIES];
    uint8_t estCount = 0;
    uint8_t rebaseStored[MAX_TSF_ENTRIES];
    uint8_t rebaseCaptured[MAX_TSF_ENTRIES];
    bool rebaseOutlier[MAX_TSF_ENTRIES]; // true = Ausreißer (evtl. anderes Gerät), false = Neustart (gleicher Quarz)
    uint8_t rebaseCount = 0;
    bool channelMoved = false; // ein Router sendet inzwischen auf einem anderen Kanal → Liste sichern

    // Jeder gespeicherte Router kommt höchstens einmal vor (Schätzung ODER Rebase)
    for(uint8_t s = 0; s < g_storedCount; s++) {
        const int best = bestBeaconFor(s, newCount); // passender Beacon (Haupt-/Gastnetz mit gleicher Kennung)
        if(best >= 0) {
            const uint8_t n = (uint8_t)best;
            const CapturedBeacon& b = g_capturedBeacons[n];
            TsfEntry& e = g_storedEntries[s];
            if(b.channel >= 1 && b.channel <= TSF_MAX_CHANNEL && e.channel != b.channel) {
                e.channel = b.channel; // dort sucht der nächste Fallback zuerst
                channelMoved = true;
            }

            if(b.tsf_us < e.tsf_us) {
                // TSF-Zähler zurückgesetzt (AP neu gestartet) → neu basieren
                rebaseStored[rebaseCount] = s;
                rebaseCaptured[rebaseCount] = n;
                rebaseOutlier[rebaseCount] = false;
                rebaseCount++;
            } else {
                // Zeit beim Empfang = Snapshot-Zeit + TSF-Differenz; plus die Zeit seit dem Empfang
                est[estCount++] = {tsfEstimateUnixUs(e, b.tsf_us) + (uint64_t)(nowMonoUs - b.monoUs), s, n, e.gen};
            }
        }
    }

    if(channelMoved) {
        saveTsfEntries(g_storedEntries, g_storedCount, g_check);
        publishEntries();
    }

    if(estCount < 3) {
        reportInsufficient(estCount);
        return;
    }

    std::sort(est, est + estCount, [](const Estimate& a, const Estimate& b) { return a.unixUs < b.unixUs; });

    // Ausreißer relativ zum Median aussortieren und neu basieren
    const uint64_t firstMedian = est[estCount / 2].unixUs;
    Estimate kept[MAX_TSF_ENTRIES];
    uint8_t keptCount = 0;
    for(uint8_t i = 0; i < estCount; i++) {
        uint64_t dev = est[i].unixUs > firstMedian ? est[i].unixUs - firstMedian : firstMedian - est[i].unixUs;
        if(dev > MAX_DEVIATION_US) {
            rebaseStored[rebaseCount] = est[i].stored;
            rebaseCaptured[rebaseCount] = est[i].captured;
            rebaseOutlier[rebaseCount] = true;
            rebaseCount++;
        } else {
            kept[keptCount++] = est[i];
        }
    }

    if(keptCount < 3) {
        reportInsufficient(keptCount);
        return;
    }

    const uint64_t medianNowUs = kept[keptCount / 2].unixUs; // kept ist weiterhin sortiert
    // Höchste Generation der verwendeten Bezüge (0 = nur NTP-Anker); neu basierte liegen eine Stufe darüber
    uint8_t gStar = 0;
    for(uint8_t i = 0; i < keptCount; i++)
        if(kept[i].gen > gStar)
            gStar = kept[i].gen;
    const uint8_t rebaseGen = gStar < TSF_GEN_MAX ? gStar + 1 : TSF_GEN_MAX;
    if(medianNowUs < MIN_VALID_EPOCH_US) {
        g_lastCalcResult = "invalid";
        g_lastCalcAps = keptCount;
        logEventf(Ev::TSF_INVALID_REF, "TSF: invalid reference time");
        return;
    }

    // Abweichung jeder verwendeten AP-Schätzung vom Median: Mittelwert (Log) und Maximum (Anzeige)
    uint64_t devSum = 0, devMax = 0;
    for(uint8_t i = 0; i < keptCount; i++) {
        uint64_t dev = kept[i].unixUs > medianNowUs ? kept[i].unixUs - medianNowUs : medianNowUs - kept[i].unixUs;
        devSum += dev;
        if(dev > devMax)
            devMax = dev;
    }
    uint32_t deviationMs = (uint32_t)(devSum / keptCount / 1000ULL);

    // Die Rechenzeit seit nowMonoUs (wenige µs bis ms) noch dazurechnen
    const uint64_t setUs = medianNowUs + (uint64_t)(esp_timer_get_time() - nowMonoUs);
    struct timeval tv;
    tv.tv_sec = (time_t)(setUs / 1000000ULL);
    tv.tv_usec = (suseconds_t)(setUs % 1000000ULL);
    settimeofday(&tv, nullptr);
    // für den Systemmonitor: Grundfehler = größte Abweichung einer verwendeten Schätzung vom Median
    noteClockSync(CLOCK_SYNC_TSF, (uint32_t)(devMax / 1000ULL), gStar);
    // Zeit gilt jetzt als gültig → keine "Zeit veraltet"-Warnung; clockSynced (= NTP) bleibt bewusst unverändert
    if(g_tracker != nullptr)
        g_tracker->lastSucceededTestTime = millis();

    if(rebaseCount > 0) {
        for(uint8_t i = 0; i < rebaseCount; i++) {
            const CapturedBeacon& b = g_capturedBeacons[rebaseCaptured[i]];
            TsfEntry& e = g_storedEntries[rebaseStored[i]];
            // Zeit beim Empfang dieses Beacons, unsicher um die größte Abweichung der verwendeten Schätzungen.
            // Neustart: gleicher Quarz → Gang bleibt. Ausreißer: womöglich anderes Gerät → Gang vergessen
            const uint64_t sd = devMax > 1000000000ULL ? 1000000000ULL : devMax;
            tsfRebase(e, b.tsf_us, medianNowUs - (uint64_t)(nowMonoUs - b.monoUs), (uint32_t)sd, rebaseOutlier[i]);
            e.rssi = b.rssi;   // aktuellerer Messwert
            e.gen = rebaseGen; // abgeleitet: eine Stufe schlechter als die verwendeten Bezüge
        }
        saveTsfEntries(g_storedEntries, g_storedCount, g_check);
        publishEntries();
        char msg[52];
        snprintf(msg, sizeof(msg), "TSF: %d entries rebased", rebaseCount);
        logEvent(Ev::TSF_REBASED); // Werte nur seriell
        serialPrint(msg);
    }

    g_lastCalcResult = "success";
    g_lastCalcAps = keptCount;
    g_lastCalcDeviationMs = deviationMs;
    g_lastCalcMaxDevMs = (uint32_t)(devMax / 1000ULL);
    g_lastCalcGen = gStar;

    char msg[52];
    snprintf(msg, sizeof(msg), "TSF: time set, %d APs gen %u +-%lums", keptCount, (unsigned)gStar,
             (unsigned long)g_lastCalcMaxDevMs);
    logEvent(Ev::TSF_TIME_SET); // Werte nur seriell
    serialPrint(msg);
}

// Initialisiert das Modul: speichert Einstellungszeiger und lädt TSF-Referenzdaten aus dem Flash
void initTsfClock(const SystemSettings* settings, WiFiTestTracker* tracker) {
    g_settings = settings;
    g_tracker = tracker;
    g_storedCount = loadTsfEntries(g_storedEntries, MAX_TSF_ENTRIES, g_check);
    // Doppel desselben Routers (mehrere WLANs, z. B. aus einem Stand mit zu enger Erkennung) gleich entfernen
    const uint8_t before = g_storedCount;
    g_storedCount = tsfRemoveDuplicates(g_storedEntries, g_storedCount);
    // Einträge mit unplausiblem Gang (siehe processSnapshot) gleich beim Start löschen
    const uint8_t dupFree = g_storedCount;
    uint8_t w = 0;
    for(uint8_t s = 0; s < g_storedCount; s++)
        if(!tsfDriftImplausible(g_storedEntries[s]))
            g_storedEntries[w++] = g_storedEntries[s];
    g_storedCount = w;
    if(g_storedCount != before) {
        saveTsfEntries(g_storedEntries, g_storedCount, g_check);
        serialPrintf("TSF: %u Doppel, %u mit unplausiblem Gang entfernt", (unsigned)(before - dupFree),
                     (unsigned)(dupFree - g_storedCount));
    }
    publishEntries();

    // Mit der gespeicherten Zusammenfassung (aus dem Flash, übersteht Stromausfall; Hardware-Test test_tsf liest das)
    serialPrintf("TSF: Init, %d APs geladen, Reichweite %lu s (%u APs), nis %u", g_storedCount,
                 (unsigned long)g_check.reachS, (unsigned)g_check.aps, (unsigned)g_check.nisX100);
}

// Wird nach erfolgreicher NTP-Synchronisation aufgerufen; löst neuen Snapshot aus
void onNtpSynced() {
    if(g_settings == nullptr || !g_settings->tsfFallbackEnabled)
        return;
    g_ntpSyncedAtMs = millis();
    g_ntpSyncedTrigger = true;
}

// Meldet, ob ein Snapshot aussteht oder die Erfassung läuft; bei abgeschaltetem Modul nie beschäftigt.
// Während einer Bediensitzung zurückgestellte Aufträge zählen nicht (sonst warteten Trennen und WLAN-Werkzeuge
// bis zum Ende der Sitzung) — sie laufen erst danach.
bool isTsfCaptureBusy() {
    if(g_settings == nullptr || !g_settings->tsfFallbackEnabled)
        return false;
    return g_captureRunning || ((g_ntpSyncedTrigger || g_fallbackTrigger) && !wifiSessionActive());
}

// Bediensitzung beginnt: laufende Erfassung (wechselt womöglich den Kanal) abbrechen und alle Aufträge von vorher
// verwerfen — der nächste Abgleich holt sie nach. Aufträge, die während der Sitzung entstehen, bleiben bis zu
// ihrem Ende zurückgestellt (tsfClockLoop).
void tsfCancelCapture() {
    if(g_captureRunning) {
        stopCapture();
        serialPrint("TSF: Erfassung abgebrochen (Bediensitzung)");
    }
    g_ntpSyncedTrigger = false;
    g_fallbackTrigger = false;
    g_snapshotScheduled = false;
    g_fallbackScheduled = false;
}

// Nach einem gescheiterten NTP-Versuch: Beacons erfassen, Uhrzeit aus den Bezugspunkten berechnen und
// neu gestartete/abweichende APs neu basieren. Ohne gespeicherte Bezugspunkte gibt es nichts zu rechnen.
// Das WLAN muss dafür noch an sein (der Aufrufer wartet über isTsfCaptureBusy()).
void requestTsfFallback() {
    if(g_settings == nullptr || !g_settings->tsfFallbackEnabled || g_storedCount == 0)
        return;
    g_fallbackTrigger = true;
}

// Hauptschleife: startet nach jedem Sync-Versuch eine Beacon-Erfassung — nach NTP-Erfolg als Snapshot
// (neue Bezugspunkte), nach Fehlschlag als Fallback (Uhrzeit berechnen) —, geht den Kanalplan durch
// (je Kanal DWELL_HOP_MS, ohne Kanalwechsel DWELL_SINGLE_MS) und wertet danach aus
void tsfClockLoop() {
    if(g_settings == nullptr || !g_settings->tsfFallbackEnabled) {
        // Während einer Erfassung abgeschaltet: Promiscuous-Modus beenden und Aufträge verwerfen —
        // sonst bliebe er an und g_captureRunning hinge auf true
        if(g_captureRunning)
            stopCapture();
        g_ntpSyncedTrigger = false;
        g_fallbackTrigger = false;
        g_snapshotScheduled = false;
        g_fallbackScheduled = false;
        return;
    }

    // Bediensitzung: keine Erfassung starten — der Hotspot-Kanal darf sich nicht ändern, und auf ihm allein hörte
    // sie nur wenige Router. Danach geht es weiter; die Wartezeit aufs Trennen des Heimnetzes (WAIT_STA_OFF_MS)
    // beginnt erst mit dem Ende der Sitzung.
    if(wifiSessionActive() && !g_captureRunning) {
        if(g_ntpSyncedTrigger)
            g_ntpSyncedAtMs = millis();
        return;
    }

    if(g_ntpSyncedTrigger && !g_snapshotScheduled && !g_captureRunning) {
        // Das Heimnetz wird nach NTP getrennt (wifi_controller), erst danach lässt sich der Kanal wechseln.
        // Kurz darauf warten; bleibt es verbunden, lauscht die Erfassung nur auf dem aktuellen Kanal.
        wifi_ap_record_t info;
        if(esp_wifi_sta_get_ap_info(&info) == ESP_OK && millis() - g_ntpSyncedAtMs < WAIT_STA_OFF_MS)
            return;
        g_ntpSyncedTrigger = false;
        if(startCapture(true)) {
            g_snapshotScheduled = true;
            serialPrint("TSF: Starte Snapshot-Scan");
        } else {
            logEventf(Ev::TSF_SCAN_START_FAILED, "TSF: scan start failed");
        }
        return;
    }

    if(g_fallbackTrigger && !g_snapshotScheduled && !g_captureRunning) {
        g_fallbackTrigger = false;
        if(startCapture(false)) {
            g_fallbackScheduled = true;
            serialPrint("TSF: Starte Fallback-Scan");
        } else {
            logEventf(Ev::TSF_SCAN_START_FAILED, "TSF: scan start failed");
        }
        return;
    }

    if(g_captureRunning && millis() - g_dwellStartMs >= g_dwellMs) {
        // Kanal fertig abgehört: Fallback hört auf, sobald genug gespeicherte Router gehört sind — bzw. nach
        // den Kanälen der gespeicherten Router, wenn es für eine Uhrzeit reicht; sonst nächster Kanal
        bool done = g_planIdx + 1 >= g_planCount;
        if(!done && g_fallbackScheduled) {
            const uint8_t heard = heardStoredCount();
            done = heard >= FALLBACK_ENOUGH || (g_planIdx + 1 >= g_planKnown && heard >= 3);
        }
        // Gerät hat sich inzwischen mit dem Hotspot verbunden: nicht weiter umschalten
        if(!done && g_dwellMs == DWELL_HOP_MS && WiFi.softAPgetStationNum() > 0)
            done = true;
        if(!done) {
            g_planIdx++;
            done = !tuneToPlan();
        }
        if(done) {
            stopCapture();
            if(g_snapshotScheduled) {
                processSnapshot();
            } else if(g_fallbackScheduled) {
                serialPrintf("TSF: %u Kanaele abgehoert", (unsigned)g_lastPlanCount);
                processFallback();
            }
        }
    }
}

// Gibt TSF-Modul-Status als JSON zurück: aktiviert, gespeicherte APs, letzter Snapshot (ms her),
// Ergebnis der letzten Berechnung mit Anzahl APs, mittlerer und größter Abweichung (ms),
// Reichweite ohne NTP und Ehrlichkeit des Modells (Zusammenfassung des letzten Snapshots), je Router Gang und Unsicherheit
String getTsfStatusJson() {
    // Bezugspunkte nur aus der veröffentlichten Kopie (hier läuft der Webserver-Task, nicht loop())
    TsfEntry entries[MAX_TSF_ENTRIES];
    xSemaphoreTake(s_pubMutex, portMAX_DELAY);
    memcpy(entries, s_pubEntries, sizeof(entries));
    const uint8_t count = s_pubCount;
    const TsfCheck check = s_pubCheck;
    xSemaphoreGive(s_pubMutex);

    JsonDocument doc;
    doc["enabled"] = g_settings != nullptr && g_settings->tsfFallbackEnabled;
    doc["storedAps"] = count;
    // Letzter Snapshot: Jeder Snapshot setzt alle gehörten Router auf einen frischen NTP-Bezug (gen 0) —
    // der neueste davon ist sein Zeitpunkt. Aus der Liste abgeleitet, übersteht also Neustart und Stromausfall.
    // Neu basierte Einträge (gen > 0) zählen nicht: Ihre Zeit stammt aus dem Fallback. 0 = keiner bzw. Uhr ungültig.
    uint64_t newestNtpUs = 0;
    for(uint8_t i = 0; i < count; i++)
        if(entries[i].gen == 0 && tsfUnixUs(entries[i]) > newestNtpUs)
            newestNtpUs = tsfUnixUs(entries[i]);
    struct timeval tvNow;
    gettimeofday(&tvNow, nullptr);
    const uint64_t nowUs = (uint64_t)tvNow.tv_sec * 1000000ULL + (uint64_t)tvNow.tv_usec;
    doc["lastSnapshotMs"] = newestNtpUs > 0 && nowUs >= MIN_VALID_EPOCH_US && nowUs > newestNtpUs
                                ? (unsigned long)((nowUs - newestNtpUs) / 1000ULL) : 0UL; // ms her
    doc["lastCalcResult"] = g_lastCalcResult;
    doc["lastCalcAps"] = g_lastCalcAps;
    doc["lastCalcDeviationMs"] = g_lastCalcDeviationMs;
    doc["lastCalcMaxDevMs"] = g_lastCalcMaxDevMs;
    doc["lastCalcGen"] = g_lastCalcGen;
    uint8_t gen0 = 0;
    for(uint8_t i = 0; i < count; i++)
        if(entries[i].gen == 0)
            gen0++;
    doc["storedNtpAps"] = gen0; // davon mit NTP-Anker (Generation 0)
    uint8_t withDrift = 0;
    for(uint8_t i = 0; i < count; i++)
        if(tsfDriftPpb(entries[i]) != TSF_DRIFT_UNKNOWN)
            withDrift++;
    doc["storedDriftAps"] = withDrift; // davon mit gemessener Gangabweichung
    // Je Router: Kennung (letzte 3 BSSID-Bytes), Generation, Kanal, Laufzeit, Gang und dessen Unsicherheit (ppb)
    JsonArray aps = doc["aps"].to<JsonArray>();
    for(uint8_t i = 0; i < count; i++) {
        const TsfEntry& e = entries[i];
        JsonObject o = aps.add<JsonObject>();
        char id[9];
        snprintf(id, sizeof(id), "%02x:%02x:%02x", (unsigned)(e.bssid_id >> 16) & 0xff,
                 (unsigned)(e.bssid_id >> 8) & 0xff, (unsigned)e.bssid_id & 0xff);
        o["id"] = id; // mehr ist nicht gespeichert (die ersten 3 Bytes nennen nur den Hersteller)
        o["rssi"] = e.rssi;
        o["gen"] = (uint8_t)e.gen;
        o["ch"] = (uint8_t)e.channel;
        o["up"] = (uint32_t)(e.tsf_us / 1000000ULL); // Laufzeit des Routers beim Bezug (s) = Zählerstand
        if(tsfDriftPpb(e) != TSF_DRIFT_UNKNOWN) {
            o["drift"] = tsfDriftPpb(e);  // Gang in ppb
            o["sd"] = tsfDriftSdPpb(e);   // seine Unsicherheit (1 σ) in ppb
        }
    }
    // Zusammenfassung des letzten Snapshots: Reichweite ab dem Snapshot (s, Median der Router mit bekanntem Gang;
    // reachAps = 0: noch keine), Ehrlichkeit des Modells (nis × 100, ≈ 100 = Annahmen stimmen)
    doc["reachS"] = check.reachS;
    doc["reachAps"] = check.aps;
    doc["nis"] = check.nisX100;

    String out;
    serializeJson(doc, out);
    return out;
}
// Bezugspunkte samt Zusammenfassung als Base64 (gleiches Format wie im Flash: count × TsfEntry + TsfCheck)
String tsfExportBase64() {
    uint8_t raw[MAX_TSF_ENTRIES * sizeof(TsfEntry) + sizeof(TsfCheck)];
    const size_t len = g_storedCount * sizeof(TsfEntry);
    memcpy(raw, g_storedEntries, len);
    memcpy(raw + len, &g_check, sizeof(g_check));
    unsigned char out[((sizeof(raw) + 2) / 3) * 4 + 1];
    size_t outLen = 0;
    if(mbedtls_base64_encode(out, sizeof(out), &outLen, raw, len + sizeof(g_check)) != 0)
        return "";
    return String((const char*)out, outLen);
}

// Spielt eine Sicherung ein: Länge prüfen (Einträge + Test), Doppel entfernen, speichern, veröffentlichen.
// Gangmessungen und Bezüge gelten danach genau wie vor der Sicherung.
String tsfImportBase64(const String& b64) {
    if(g_captureRunning || g_snapshotScheduled || g_fallbackScheduled)
        return "Erfassung läuft, später nochmal";
    uint8_t raw[MAX_TSF_ENTRIES * sizeof(TsfEntry) + sizeof(TsfCheck)];
    size_t len = 0;
    if(mbedtls_base64_decode(raw, sizeof(raw), &len, (const unsigned char*)b64.c_str(), b64.length()) != 0)
        return "kein gültiges Base64 oder zu lang";
    if(len < sizeof(TsfCheck) || (len - sizeof(TsfCheck)) % sizeof(TsfEntry) != 0)
        return "Länge passt nicht (andere Firmware?)";
    const uint8_t count = (len - sizeof(TsfCheck)) / sizeof(TsfEntry);
    memcpy(g_storedEntries, raw, count * sizeof(TsfEntry));
    memcpy(&g_check, raw + count * sizeof(TsfEntry), sizeof(g_check));
    g_storedCount = tsfRemoveDuplicates(g_storedEntries, count);
    saveTsfEntries(g_storedEntries, g_storedCount, g_check);
    publishEntries();
    serialPrintf("TSF: Sicherung eingespielt, %u APs, Reichweite %lu s", (unsigned)g_storedCount,
                 (unsigned long)g_check.reachS);
    return "";
}
