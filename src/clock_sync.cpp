// Zeitpunkte der letzten Uhr-Abgleiche je Quelle (NTP, RDS, TSF) und Genauigkeitsschätzung — Implementierung
#include "clock_sync.h"
#include <time.h>
#include <esp_attr.h>
#include <string.h>
#include "shared_state.h"
#include "store.h"
#include <sys/time.h>
#include <esp_timer.h>
#include "event_log.h"

#define CLOCK_SYNC_RTC_MAGIC 0xC10C5003u // geändert, wenn sich der Aufbau von ClockSyncRtc ändert
#define MIN_VALID_EPOCH 1577836800L // 2020-01-01: davor gilt die Uhr als unbekannt
#define NO_SOURCE 0xFF

// RTC_NOINIT: übersteht Deep Sleep, ESP.restart(), Watchdog, Panic und den Neustart nach OTA — die
// Systemzeit läuft dabei weiter, also gelten auch die Abgleich-Zeitpunkte weiter. Nach dem Einschalten ist
// der Speicher zufällig → die Kennung fehlt und initClockSync() setzt alles auf 0.
struct ClockSyncRtc {
    uint32_t magic;
    time_t lastSyncAt[CLOCK_SYNC_SOURCES]; // Unix-Sekunden je Quelle (Index = ClockSyncSource); 0 = noch nie
    uint8_t failsSincePowerOn;  // gescheiterte Abgleiche, solange noch keine Quelle die Uhr gestellt hat
    uint8_t lastSource;         // Quelle des jüngsten Abgleichs (ClockSyncSource); NO_SOURCE = keiner
    uint8_t lastGen;            // TSF: Generation der Bezüge beim jüngsten Abgleich
    uint32_t baseErrMs;         // Grundfehler des jüngsten Abgleichs
    uint32_t sleepErrMs;        // seit dem jüngsten Abgleich im Deep Sleep aufgelaufener Fehler (obere Grenze)
    uint32_t sleptS;            // seit dem jüngsten Abgleich im Deep Sleep verbrachte Zeit
    time_t sleepStartAt;        // Beginn des laufenden Deep Sleeps (0 = keiner)
    uint32_t sleepPpm;          // Genauigkeit des RTC-Takts während dieses Schlafs
};
RTC_NOINIT_ATTR static ClockSyncRtc s_rtc;

// Rechnet einen gerade beendeten Deep Sleep in die Fehlerschätzung ein. Die Dauer kommt aus der Systemzeit,
// die selbst um den Schlaf-Gang daneben liegt — für eine Fehlerschätzung genau genug.
static void accountSleep(time_t now) {
    if(s_rtc.sleepStartAt == 0)
        return;
    if(now > s_rtc.sleepStartAt && s_rtc.lastSource != NO_SOURCE) {
        const uint32_t s = (uint32_t)(now - s_rtc.sleepStartAt);
        s_rtc.sleptS += s;
        s_rtc.sleepErrMs += (uint32_t)((uint64_t)s * s_rtc.sleepPpm / 1000ULL); // s · ppm/1e6 · 1000 ms
    }
    s_rtc.sleepStartAt = 0;
}

void initClockSync() {
    const time_t now = time(nullptr);
    bool valid = s_rtc.magic == CLOCK_SYNC_RTC_MAGIC && now >= MIN_VALID_EPOCH &&
                 (s_rtc.lastSource < CLOCK_SYNC_SOURCES || s_rtc.lastSource == NO_SOURCE);
    for(int i = 0; valid && i < CLOCK_SYNC_SOURCES; i++)
        if(s_rtc.lastSyncAt[i] > now + 60)
            valid = false; // Uhr ist zurückgesprungen (z. B. aus dem NVS wiederhergestellt) → Werte ungültig
    if(valid) {
        accountSleep(now); // nach dem Aufwachen aus dem Deep Sleep
        return;
    }
    memset(&s_rtc, 0, sizeof(s_rtc));
    s_rtc.magic = CLOCK_SYNC_RTC_MAGIC;
    s_rtc.lastSource = NO_SOURCE;
}

uint8_t clockSyncFailsSincePowerOn() {
    return s_rtc.failsSincePowerOn;
}

void noteClockSyncFailed() {
    if(!clockSyncedSincePowerOn() && s_rtc.failsSincePowerOn < UINT8_MAX)
        s_rtc.failsSincePowerOn++;
}

// Merkt sich die aktuelle (gerade gesetzte) Uhrzeit als Zeitpunkt des Abgleichs dieser Quelle, setzt die
// Fehlerschätzung auf deren Grundfehler zurück und sichert die Zeit im NVS (für NTP, RDS und TSF
// gleichermaßen): Nach einem Stromausfall startet die Uhr dann mit dem Stand des letzten Abgleichs.
void noteClockSync(ClockSyncSource source, uint32_t baseErrMs, uint8_t gen) {
    if(source >= CLOCK_SYNC_SOURCES)
        return;
    time_t now = time(nullptr);
    s_rtc.lastSyncAt[source] = now;
    s_rtc.failsSincePowerOn = 0;
    s_rtc.lastSource = source;
    s_rtc.lastGen = gen;
    s_rtc.baseErrMs = baseErrMs;
    s_rtc.sleepErrMs = 0;
    s_rtc.sleptS = 0;
    s_rtc.sleepStartAt = 0;
    saveLastKnownTime(now);
}

void noteDeepSleepStart(uint32_t rtcPpm) {
    s_rtc.sleepStartAt = time(nullptr);
    s_rtc.sleepPpm = rtcPpm;
}

// Mindestens ein Abgleich seit dem Einschalten (die Zeitpunkte liegen im RTC_NOINIT-Speicher)
bool clockSyncedSincePowerOn() {
    for(int i = 0; i < CLOCK_SYNC_SOURCES; i++)
        if(s_rtc.lastSyncAt[i] != 0)
            return true;
    return false;
}

// Zeitpunkt des letzten Abgleichs dieser Quelle (0 = noch nie)
time_t lastClockSyncAt(ClockSyncSource source) {
    return source < CLOCK_SYNC_SOURCES ? s_rtc.lastSyncAt[source] : 0;
}

bool setClockFromClient(int64_t unixMs, int64_t receivedMonoUs) {
    if(unixMs < MIN_VALID_EPOCH * 1000LL || unixMs > 4102444800LL * 1000LL) // 2020 … 2100
        return false;
    const int64_t us = unixMs * 1000LL + (esp_timer_get_time() - receivedMonoUs);
    struct timeval tv;
    tv.tv_sec = (time_t)(us / 1000000LL);
    tv.tv_usec = (suseconds_t)(us % 1000000LL);
    settimeofday(&tv, nullptr);
    noteClockSync(CLOCK_SYNC_CLIENT, CLOCK_BASE_ERR_CLIENT_MS);
    logEvent("Time set from client");
    return true;
}

// Bezug und geschätzte Abweichung: Grundfehler der Quelle + Gang im Schlaf (RTC-Takt) + Gang wach
// (Hauptquarz) seit dem Abgleich. Obere Grenze, keine Messung.
ClockState getClockState() {
    ClockState st = {CLOCK_REF_NONE, 0, 0, -1};
    const time_t now = time(nullptr);
    if(now < MIN_VALID_EPOCH)
        return st;
    if(s_rtc.lastSource >= CLOCK_SYNC_SOURCES) {
        st.ref = CLOCK_REF_NVS;
        return st;
    }
    st.ref = (ClockRef)s_rtc.lastSource;
    st.refAt = s_rtc.lastSyncAt[s_rtc.lastSource];
    st.refGen = s_rtc.lastSource == CLOCK_SYNC_TSF ? s_rtc.lastGen : 0;
    const uint32_t sinceS = now > st.refAt ? (uint32_t)(now - st.refAt) : 0;
    const uint32_t awakeS = sinceS > s_rtc.sleptS ? sinceS - s_rtc.sleptS : 0;
    const uint64_t err = (uint64_t)s_rtc.baseErrMs + s_rtc.sleepErrMs + (uint64_t)awakeS * CLOCK_AWAKE_PPM / 1000ULL;
    st.errMs = err > LONG_MAX ? LONG_MAX : (long)err;
    return st;
}

// Schreibt Systemzeit, Bezug der Uhr, Abgleich-Zeitpunkte und die nächsten Abgleiche ins JSON-Objekt
// Läuft im Webserver-Task: liest nur den Status-Schnappschuss aus loop() (shared_state.h)
void fillClockSyncJson(JsonObject obj) {
    static const char* const REF_NAMES[] = {"ntp", "rds", "tsf", "client", "nvs", "none"};
    const StatusSnapshot snap = readStatusSnapshot();
    obj["now"] = (uint32_t)time(nullptr);
    obj["ref"] = REF_NAMES[snap.clock.ref <= CLOCK_REF_NONE ? snap.clock.ref : CLOCK_REF_NONE];
    obj["refAt"] = (uint32_t)snap.clock.refAt;
    obj["refGen"] = snap.clock.refGen;
    obj["errMs"] = snap.clock.errMs;
    obj["ntpAt"] = (uint32_t)snap.ntpAt;
    obj["rdsAt"] = (uint32_t)snap.rdsAt;
    obj["tsfAt"] = (uint32_t)snap.tsfAt;
    obj["clientAt"] = (uint32_t)snap.clientAt;
    obj["lastSyncOk"] = snap.lastSyncOk;
    obj["staActive"] = snap.staActive;
    obj["nextSyncInMs"] = snap.nextSyncInMs;
    obj["rdsNextInS"] = snap.rdsNextInS;
}
