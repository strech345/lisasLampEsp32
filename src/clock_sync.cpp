// Zeitpunkte der letzten Uhr-Abgleiche je Quelle (NTP, RDS, TSF) — Implementierung
#include "clock_sync.h"
#include <time.h>
#include <esp_attr.h>
#include <string.h>
#include "shared_state.h"
#include "store.h"

#define CLOCK_SYNC_RTC_MAGIC 0xC10C5001u
#define MIN_VALID_EPOCH 1577836800L // 2020-01-01: davor gilt die Uhr als unbekannt

// RTC_NOINIT: übersteht Deep Sleep, ESP.restart(), Watchdog, Panic und den Neustart nach OTA — die
// Systemzeit läuft dabei weiter, also gelten auch die Abgleich-Zeitpunkte weiter. Nach dem Einschalten ist
// der Speicher zufällig → die Kennung fehlt und initClockSync() setzt alles auf 0.
struct ClockSyncRtc {
    uint32_t magic;
    time_t lastSyncAt[3];       // Unix-Sekunden je Quelle (Index = ClockSyncSource); 0 = noch nie
    uint8_t failsSincePowerOn;  // gescheiterte Abgleiche, solange noch keine Quelle die Uhr gestellt hat
};
RTC_NOINIT_ATTR static ClockSyncRtc s_rtc;

void initClockSync() {
    const time_t now = time(nullptr);
    bool valid = s_rtc.magic == CLOCK_SYNC_RTC_MAGIC && now >= MIN_VALID_EPOCH;
    for(int i = 0; valid && i < 3; i++)
        if(s_rtc.lastSyncAt[i] > now + 60)
            valid = false; // Uhr ist zurückgesprungen (z. B. aus dem NVS wiederhergestellt) → Werte ungültig
    if(valid)
        return;
    memset(&s_rtc, 0, sizeof(s_rtc));
    s_rtc.magic = CLOCK_SYNC_RTC_MAGIC;
}

uint8_t clockSyncFailsSincePowerOn() {
    return s_rtc.failsSincePowerOn;
}

void noteClockSyncFailed() {
    if(!clockSyncedSincePowerOn() && s_rtc.failsSincePowerOn < UINT8_MAX)
        s_rtc.failsSincePowerOn++;
}

// Merkt sich die aktuelle (gerade gesetzte) Uhrzeit als Zeitpunkt des Abgleichs dieser Quelle und sichert
// sie im NVS (gilt für NTP, RDS und TSF gleichermaßen): Nach einem Stromausfall startet die Uhr dann mit
// dem Stand des letzten Abgleichs statt mit einem älteren.
void noteClockSync(ClockSyncSource source) {
    if(source > CLOCK_SYNC_TSF)
        return;
    time_t now = time(nullptr);
    s_rtc.lastSyncAt[source] = now;
    s_rtc.failsSincePowerOn = 0;
    saveLastKnownTime(now);
}

// Mindestens ein Abgleich seit dem Einschalten (die Zeitpunkte liegen im RTC_NOINIT-Speicher)
bool clockSyncedSincePowerOn() {
    return s_rtc.lastSyncAt[CLOCK_SYNC_NTP] != 0 || s_rtc.lastSyncAt[CLOCK_SYNC_RDS] != 0 || s_rtc.lastSyncAt[CLOCK_SYNC_TSF] != 0;
}

// Zeitpunkt des letzten Abgleichs dieser Quelle (0 = noch nie)
time_t lastClockSyncAt(ClockSyncSource source) {
    return source <= CLOCK_SYNC_TSF ? s_rtc.lastSyncAt[source] : 0;
}

// Schreibt Systemzeit, Abgleich-Zeitpunkte und den Stand des nächsten NTP-Abgleichs ins JSON-Objekt
// Läuft im Webserver-Task: liest nur den Status-Schnappschuss aus loop() (shared_state.h)
void fillClockSyncJson(JsonObject obj) {
    const StatusSnapshot snap = readStatusSnapshot();
    obj["now"] = (uint32_t)time(nullptr);
    obj["ntpAt"] = (uint32_t)snap.ntpAt;
    obj["rdsAt"] = (uint32_t)snap.rdsAt;
    obj["tsfAt"] = (uint32_t)snap.tsfAt;
    obj["lastSyncOk"] = snap.lastSyncOk;
    obj["staActive"] = snap.staActive;
    obj["nextSyncInMs"] = snap.nextSyncInMs;
}
