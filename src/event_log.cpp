// Ringpuffer im RAM, kein Flash-Verschleiß; Mutex weil Webserver-Task und loop() gleichzeitig zugreifen.
// Abruf als gestreamtes JSON (sendEventLog), optional nur neue Einträge (since).
#include "event_log.h"
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <memory>

#define MAX_LOG_EVENTS 200
#define EVENT_MSG_LEN 52

struct LogEvent {
    uint32_t seq; // fortlaufende Nummer seit dem Start (ab 1)
    unsigned long uptimeMs;
    uint32_t unixTime; // 0 = Uhrzeit war zum Zeitpunkt des Eintrags unbekannt
    char msg[EVENT_MSG_LEN];
};

// Ringpuffer: s_head zeigt auf den ältesten Eintrag, s_count auf die Anzahl
static LogEvent s_log[MAX_LOG_EVENTS];
static uint16_t s_head = 0;
static uint16_t s_count = 0;
static uint32_t s_nextSeq = 1; // Nummer des nächsten Eintrags

static StaticSemaphore_t s_logMutexBuf;
static SemaphoreHandle_t s_logMutex = xSemaphoreCreateMutexStatic(&s_logMutexBuf);

static volatile bool s_enabled = true; // Ereignisprotokoll aufzeichnen (Einstellung Debug)

// --- Letzte Einträge im RTC-Speicher (für die Zeit nach einem Neustart) ---
// RTC_NOINIT: übersteht Deep Sleep, ESP.restart(), Watchdog und Panic; nach dem Einschalten zufällig →
// die Kennung erkennt das. Gespeichert werden nur Uhrzeit und Text (die Laufzeit gilt nach dem Neustart nicht).
#define RTC_LOG_EVENTS 24
#define RTC_LOG_MAGIC 0x10A6B001u
struct RtcLogEntry {
    uint32_t unixTime;
    char msg[EVENT_MSG_LEN];
};
struct RtcLog {
    uint32_t magic;
    uint16_t head;  // ältester Eintrag
    uint16_t count;
    RtcLogEntry e[RTC_LOG_EVENTS];
};
RTC_NOINIT_ATTR static RtcLog s_rtcLog;

// Hängt einen Eintrag an den RTC-Puffer an (unter s_logMutex aufrufen)
static void rtcLogAdd(uint32_t unixTime, const char* msg) {
    if(s_rtcLog.magic != RTC_LOG_MAGIC || s_rtcLog.head >= RTC_LOG_EVENTS || s_rtcLog.count > RTC_LOG_EVENTS) {
        s_rtcLog.head = 0;
        s_rtcLog.count = 0;
        s_rtcLog.magic = RTC_LOG_MAGIC;
    }
    uint16_t idx;
    if(s_rtcLog.count == RTC_LOG_EVENTS) {
        idx = s_rtcLog.head;
        s_rtcLog.head = (s_rtcLog.head + 1) % RTC_LOG_EVENTS;
    } else {
        idx = (s_rtcLog.head + s_rtcLog.count) % RTC_LOG_EVENTS;
        s_rtcLog.count++;
    }
    s_rtcLog.e[idx].unixTime = unixTime;
    strncpy(s_rtcLog.e[idx].msg, msg, EVENT_MSG_LEN - 1);
    s_rtcLog.e[idx].msg[EVENT_MSG_LEN - 1] = '\0';
}

// Ereignisprotokoll an/aus (bestehende Einträge bleiben)
void setEventLogEnabled(bool enabled) {
    s_enabled = enabled;
}

void logEvent(const char* message) {
    if(!s_enabled)
        return;
    // Zeit zuerst holen, außerhalb jeder Sperre
    unsigned long nowMs = millis();
    time_t t = time(nullptr);
    uint32_t unixTime = (t >= 1577836800L) ? (uint32_t)t : 0;

    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    uint16_t idx;
    if(s_count == MAX_LOG_EVENTS) {
        // Puffer voll: ältesten Eintrag überschreiben
        idx = s_head;
        s_head = (s_head + 1) % MAX_LOG_EVENTS;
    } else {
        idx = (s_head + s_count) % MAX_LOG_EVENTS;
        s_count++;
    }
    s_log[idx].seq = s_nextSeq++;
    s_log[idx].uptimeMs = nowMs;
    s_log[idx].unixTime = unixTime;
    strncpy(s_log[idx].msg, message, EVENT_MSG_LEN - 1);
    s_log[idx].msg[EVENT_MSG_LEN - 1] = '\0';
    rtcLogAdd(unixTime, message);
    xSemaphoreGive(s_logMutex);
}

// Fügt einen Eintrag direkt in den Ringpuffer ein (Laufzeit 0 = aus einer früheren Laufzeit)
static void addRaw(uint32_t unixTime, const char* msg) {
    uint16_t idx;
    if(s_count == MAX_LOG_EVENTS) {
        idx = s_head;
        s_head = (s_head + 1) % MAX_LOG_EVENTS;
    } else {
        idx = (s_head + s_count) % MAX_LOG_EVENTS;
        s_count++;
    }
    s_log[idx].seq = s_nextSeq++;
    s_log[idx].uptimeMs = 0;
    s_log[idx].unixTime = unixTime;
    strncpy(s_log[idx].msg, msg, EVENT_MSG_LEN - 1);
    s_log[idx].msg[EVENT_MSG_LEN - 1] = '\0';
}

void eventLogBoot(const char* resetReason) {
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    bool valid = s_rtcLog.magic == RTC_LOG_MAGIC && s_rtcLog.head < RTC_LOG_EVENTS
                 && s_rtcLog.count <= RTC_LOG_EVENTS;
    if(valid) {
        // Einträge der vorigen Laufzeit übernehmen (ältester zuerst); Texte sicher terminieren
        for(uint16_t i = 0; i < s_rtcLog.count; i++) {
            RtcLogEntry& e = s_rtcLog.e[(s_rtcLog.head + i) % RTC_LOG_EVENTS];
            e.msg[EVENT_MSG_LEN - 1] = '\0';
            addRaw(e.unixTime, e.msg);
        }
    }
    // RTC-Puffer für diese Laufzeit leeren
    s_rtcLog.magic = RTC_LOG_MAGIC;
    s_rtcLog.head = 0;
    s_rtcLog.count = 0;
    xSemaphoreGive(s_logMutex);

    char buf[EVENT_MSG_LEN];
    snprintf(buf, sizeof(buf), "Reset: %s", resetReason);
    logEvent(buf);
}

// Baut das Log-JSON: Einträge werden kurz unter dem Mutex in einen Heap-Puffer kopiert und
// danach (ohne Sperre) mit ArduinoJson einzeln serialisiert -> korrektes Escaping, wenig RAM-Spitze.
uint32_t eventLogNewestSeq() {
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    uint32_t seq = s_nextSeq - 1;
    xSemaphoreGive(s_logMutex);
    return seq;
}

// Kopiert den Eintrag mit Nummer seq; false, wenn er (noch) nicht oder nicht mehr im Ringpuffer liegt
static bool getEventBySeq(uint32_t seq, LogEvent& out) {
    bool ok = false;
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    uint32_t newest = s_nextSeq - 1;
    uint32_t oldest = newest - s_count + 1; // bei s_count == 0: oldest > newest
    if(s_count > 0 && seq >= oldest && seq <= newest) {
        out = s_log[(s_head + (seq - oldest)) % MAX_LOG_EVENTS];
        ok = true;
    }
    xSemaphoreGive(s_logMutex);
    return ok;
}

// Zustand einer gestreamten Antwort: Stück für Stück erzeugt, damit nie das ganze Protokoll
// (bis ~18 KB) auf einmal im Heap liegt
struct LogStream {
    uint32_t next;    // nächster auszugebender Eintrag (absteigend)
    uint32_t minSeq;  // kleinste auszugebende Nummer (since + 1)
    uint8_t phase;    // 0 = Kopf, 1 = Einträge, 2 = Abschluss, 3 = fertig
    bool first;       // erster Eintrag (ohne Komma davor)
    unsigned long nowMs;
    uint32_t nowUnix;
    uint32_t lastSeq;
    String piece;     // aktuelles Stück
    size_t pos;       // bereits gesendet davon
};

// Erzeugt das nächste Stück; false = Antwort vollständig
static bool nextLogPiece(LogStream& st) {
    st.piece = "";
    st.pos = 0;
    if(st.phase == 0) {
        st.piece = "{\"uptimeMs\":" + String(st.nowMs) + ",\"unixTime\":" + String(st.nowUnix)
                   + ",\"lastSeq\":" + String(st.lastSeq) + ",\"events\":[";
        st.phase = 1;
        return true;
    }
    if(st.phase == 1) {
        LogEvent e;
        if(st.next >= st.minSeq && st.next > 0 && getEventBySeq(st.next, e)) {
            JsonDocument doc; // pro Eintrag ein kleines Dokument → korrektes Escaping, wenig RAM
            doc["seq"] = e.seq;
            doc["uptimeMs"] = e.uptimeMs;
            doc["unixTime"] = e.unixTime;
            doc["msg"] = (const char*)e.msg;
            String entry;
            serializeJson(doc, entry);
            st.piece = st.first ? entry : "," + entry;
            st.first = false;
            st.next--;
            return true;
        }
        st.phase = 2; // keine (weiteren) Einträge
    }
    if(st.phase == 2) {
        st.piece = "]}";
        st.phase = 3;
        return true;
    }
    return false;
}

void sendEventLog(AsyncWebServerRequest* request, uint32_t since) {
    auto st = std::make_shared<LogStream>();
    st->lastSeq = eventLogNewestSeq();
    st->next = st->lastSeq;
    st->minSeq = since + 1;
    st->phase = 0;
    st->first = true;
    st->nowMs = millis();
    time_t nowUnix = time(nullptr);
    st->nowUnix = (nowUnix >= 1577836800L) ? (uint32_t)nowUnix : 0;
    st->pos = 0;
    AsyncWebServerResponse* response = request->beginChunkedResponse(
        "application/json", [st](uint8_t* buf, size_t maxLen, size_t) -> size_t {
            size_t n = 0;
            while(n < maxLen) {
                if(st->pos >= st->piece.length() && !nextLogPiece(*st))
                    break; // alles gesendet → 0 beendet die Antwort
                size_t k = st->piece.length() - st->pos;
                if(k > maxLen - n)
                    k = maxLen - n;
                memcpy(buf + n, st->piece.c_str() + st->pos, k);
                n += k;
                st->pos += k;
            }
            return n;
        });
    request->send(response);
}
