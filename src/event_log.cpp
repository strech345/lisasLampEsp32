// Ereignisprotokoll: Ringpuffer mit 3 Byte je Eintrag (Typ + Zeitabstand in Minuten) im RTC-Speicher.
// Rechenlogik: lib/lamp_logic/src/event_ring.{h,cpp} (getestet). Diese Datei ist nur die Hülle:
// Mutex (Webserver-Task und loop() greifen gleichzeitig zu), RTC-Zähler lesen, JSON-Ausgabe.
// Die Zeit wird mit dem RTC-Zähler gemessen (läuft über Neustart und Deep Sleep, unabhängig von der Uhr).
// Gültigkeit der RTC-Daten: rtc_persist (nach Stromausfall oder Firmware-Wechsel leer).
#include "event_log.h"
#include <esp_rtc_time.h>
#include <stdarg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_attr.h>
#include <ESPAsyncWebServer.h>
#include <memory>
#include "rtc_persist.h"
#include "debug_utils.h"
#include "event_ring.h"

// RTC_NOINIT: übersteht Deep Sleep, ESP.restart(), Watchdog und Panic; nach dem Einschalten zufällig →
// eventLogBoot prüft über rtc_persist und ringValid
RTC_NOINIT_ATTR static EventLog s_log;

static StaticSemaphore_t s_logMutexBuf;
static SemaphoreHandle_t s_logMutex = xSemaphoreCreateMutexStatic(&s_logMutexBuf);

static volatile bool s_enabled = true; // Ereignisprotokoll aufzeichnen (Einstellung Debug)

// RTC-Zähler in ganzen Minuten (abgerundet); läuft seit dem Einschalten, auch über Neustart und Deep Sleep
static uint32_t rtcMinutes() {
    return (uint32_t)(esp_rtc_get_time_us() / 60000000ULL);
}

// Ereignisprotokoll an/aus (bestehende Einträge bleiben)
void setEventLogEnabled(bool enabled) {
    s_enabled = enabled;
}

// Hängt einen Eintrag an; der RTC-Zähler wird außerhalb der Sperre gelesen
void logEvent(Ev type) {
    if(!s_enabled)
        return;
    const uint32_t nowMin = rtcMinutes();
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    ringAppend(s_log, (uint8_t)type, nowMin);
    xSemaphoreGive(s_logMutex);
}

// Speichert den Typ und gibt den formatierten Text nur seriell aus
void logEventf(Ev type, const char* fmt, ...) {
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    serialPrint(buf);
    logEvent(type);
}

// Prüft den RTC-Puffer und trägt Firmware-Wechsel und Neustart-Grund ein
void eventLogBoot(Ev resetType) {
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    if(!rtcDataValid() || !ringValid(s_log, evKnown))
        ringReset(s_log);
    xSemaphoreGive(s_logMutex);

    if(rtcFirmwareChanged())
        logEvent(Ev::LOG_FW_CHANGED);
    logEvent(resetType);
}

// Nummer des neuesten Eintrags (0 = noch keiner)
uint32_t eventLogNewestSeq() {
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    uint32_t seq = s_log.nextSeq - 1;
    xSemaphoreGive(s_logMutex);
    return seq;
}

// Ein Eintrag für die Ausgabe
struct LogItem {
    uint8_t type;
    uint32_t ago;     // Minuten vor jetzt; AGE_UNKNOWN = unbekannt
    bool gap;
};

// Kopiert den Eintrag mit Nummer seq (Alter relativ zu nowMin); false, wenn er (noch) nicht oder nicht mehr im Ringpuffer liegt
static bool getEventBySeq(uint32_t seq, uint32_t nowMin, LogItem& out) {
    bool ok = false;
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
    if(s_log.count > 0) {
        const uint32_t oldest = ringSeqAt(s_log, 0);
        if(seq >= oldest && seq < s_log.nextSeq) {
            const uint16_t i = (uint16_t)(seq - oldest);
            out.type = ringTypeAt(s_log, i);
            out.ago = ringAgeAt(s_log, i, nowMin);
            out.gap = ringGapBefore(s_log, i);
            ok = true;
        }
    }
    xSemaphoreGive(s_logMutex);
    return ok;
}

// Zustand einer gestreamten Antwort: Stück für Stück erzeugt, damit nie das ganze Protokoll auf einmal
// im Heap liegt
struct LogStream {
    uint32_t next;    // nächster auszugebender Eintrag (absteigend)
    uint32_t minSeq;  // kleinste auszugebende Nummer (since + 1)
    uint32_t nextSeq; // Nummer des nächsten (noch nicht geschriebenen) Eintrags beim Start der Antwort
    uint32_t nowMin;  // RTC-Zähler (Minuten) beim Start der Antwort: gemeinsame Basis aller "ago"-Werte
    uint8_t phase;    // 0 = Kopf, 1 = Einträge, 2 = Abschluss, 3 = fertig
    bool first;       // erster Eintrag (ohne Komma davor)
    String piece;     // aktuelles Stück
    size_t pos;       // bereits gesendet davon
};

// Erzeugt das nächste Stück; false = Antwort vollständig
static bool nextLogPiece(LogStream& st) {
    st.piece = "";
    st.pos = 0;
    if(st.phase == 0) {
        st.piece = "{\"next\":" + String(st.nextSeq) + ",\"lastSeq\":" + String(st.nextSeq - 1) + ",\"entries\":[";
        st.phase = 1;
        return true;
    }
    if(st.phase == 1) {
        while(st.next >= st.minSeq && st.next > 0) {
            LogItem e;
            const uint32_t seq = st.next--;
            if(!getEventBySeq(seq, st.nowMin, e))
                break; // nicht mehr im Ring → auch ältere fehlen
            if(e.type == EV_TIME_JUMP)
                continue; // nur Rechnung, nicht ausliefern
            char buf[96];
            if(e.ago != AGE_UNKNOWN)
                snprintf(buf, sizeof(buf), "%s{\"seq\":%lu,\"ago\":%lu,\"ev\":%u%s}", st.first ? "" : ",",
                         (unsigned long)seq, (unsigned long)e.ago, (unsigned)e.type, e.gap ? ",\"gap\":true" : "");
            else
                snprintf(buf, sizeof(buf), "%s{\"seq\":%lu,\"ago\":null,\"ev\":%u%s}", st.first ? "" : ",",
                         (unsigned long)seq, (unsigned)e.type, e.gap ? ",\"gap\":true" : "");
            st.piece = buf;
            st.first = false;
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

// Beantwortet GET /get_event_log als gestreamtes JSON (Format siehe event_log.h)
void sendEventLog(AsyncWebServerRequest* request, uint32_t since) {
    auto st = std::make_shared<LogStream>();
    st->next = eventLogNewestSeq();
    st->nextSeq = st->next + 1;
    st->nowMin = rtcMinutes(); // einmal festhalten: alle Einträge dieser Antwort teilen dieselbe Basis
    st->minSeq = since + 1;
    st->phase = 0;
    st->first = true;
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
