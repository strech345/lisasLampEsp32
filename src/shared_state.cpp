// Schnappschüsse des globalen Zustands für den Webserver-Task — Implementierung
// Vergleich per memcmp gegen die zuletzt veröffentlichte Rohkopie (memcpy, damit auch Füllbytes gleich sind):
// unverändert → nichts zu tun. Kosten pro loop()-Durchlauf: Vergleich von ≈ 600 Byte — nur bei laufendem WLAN,
// ohne WLAN ist der Webserver nicht erreichbar und es wird nichts veröffentlicht.
#include "shared_state.h"
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "clock_sync.h"
#include "system_utils.h"
#include "wifi_controller.h"
#include "rds_clock.h"
#include "lamp_state.h" // currentTestRun

// Quellen (globaler Zustand aus main.cpp, nur in loop() geändert)
static const LightConfig* s_srcLight = nullptr;
static const AlarmConfig* s_srcAlarms = nullptr;
static const SystemSettings* s_srcSettings = nullptr;
static const WiFiTestTracker* s_srcTracker = nullptr;

// Veröffentlichte Kopien (nur unter s_mutex lesen/schreiben)
static LightConfig s_light;
static AlarmConfig s_alarms;
static SystemSettings s_settings;
static StatusSnapshot s_status;

static StaticSemaphore_t s_mutexBuf;
static SemaphoreHandle_t s_mutex = xSemaphoreCreateMutexStatic(&s_mutexBuf);

// Sammelt den aktuellen Status (nur aus loop(): fragt den WLAN-Modus ab)
static StatusSnapshot collectStatus() {
    StatusSnapshot st;
    st.tracker = *s_srcTracker;
    st.staActive = isStaActive();
    st.lastSyncOk = lastSyncOk();
    st.nextSyncInMs = msUntilNextSync();
    st.ntpAt = lastClockSyncAt(CLOCK_SYNC_NTP);
    st.rdsAt = lastClockSyncAt(CLOCK_SYNC_RDS);
    st.tsfAt = lastClockSyncAt(CLOCK_SYNC_TSF);
    st.clientAt = lastClockSyncAt(CLOCK_SYNC_CLIENT);
    st.clock = getClockState();
    st.rdsNextInS = rdsNextAttemptInS();
    st.net = getNetInfo();
    st.testRun = currentTestRun();
    st.testRunLeftMs = testRunLeftMs();
    return st;
}

// true, wenn sich Licht, Weckzeiten oder Einstellungen gegenüber der veröffentlichten Kopie geändert haben
static bool sourcesChanged() {
    return memcmp(&s_light, s_srcLight, sizeof(LightConfig)) != 0
           || memcmp(&s_alarms, s_srcAlarms, sizeof(AlarmConfig)) != 0
           || memcmp(&s_settings, s_srcSettings, sizeof(SystemSettings)) != 0;
}

// Veröffentlicht Licht, Weckzeiten und Einstellungen (nur bei Änderung oder force) und den Status
static void publish(bool force) {
    bool lightChanged = force || memcmp(&s_light, s_srcLight, sizeof(LightConfig)) != 0;
    bool alarmsChanged = force || memcmp(&s_alarms, s_srcAlarms, sizeof(AlarmConfig)) != 0;
    bool settingsChanged = force || memcmp(&s_settings, s_srcSettings, sizeof(SystemSettings)) != 0;
    StatusSnapshot st = collectStatus();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if(lightChanged)
        memcpy(&s_light, s_srcLight, sizeof(LightConfig));
    if(alarmsChanged)
        memcpy(&s_alarms, s_srcAlarms, sizeof(AlarmConfig));
    if(settingsChanged)
        memcpy(&s_settings, s_srcSettings, sizeof(SystemSettings));
    s_status = st;
    xSemaphoreGive(s_mutex);
}

void initSharedState(const LightConfig* light, const AlarmConfig* alarms, const SystemSettings* settings,
                     const WiFiTestTracker* tracker) {
    s_srcLight = light;
    s_srcAlarms = alarms;
    s_srcSettings = settings;
    s_srcTracker = tracker;
    publish(true);
}

void sharedStateLoop() {
    if(s_srcLight == nullptr)
        return;
    // Ohne WLAN erreicht niemand den Webserver → nichts veröffentlichen. Beim Einschalten des WLANs sofort
    // nachziehen (der Vergleich unten erkennt geänderte Config/Einstellungen, der Status wird neu gesammelt).
    static bool wifiWasOn = false;
    if(!isWiFiActive()) {
        wifiWasOn = false;
        return;
    }
    if(!wifiWasOn) {
        wifiWasOn = true;
        publish(false);
        return;
    }
    // memcmp ohne Sperre: die Kopien schreibt nur dieser Task (loop()), Lesen ist hier sicher
    bool changed = sourcesChanged();
    static unsigned long lastStatusMs = 0;
    if(changed || isTimeForAction(&lastStatusMs, 250))
        publish(false);
}

void publishSharedStateNow() {
    if(s_srcLight != nullptr)
        publish(false);
}

LightConfig readLightSnapshot() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    LightConfig c = s_light;
    xSemaphoreGive(s_mutex);
    return c;
}

AlarmConfig readAlarmSnapshot() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    AlarmConfig c = s_alarms;
    xSemaphoreGive(s_mutex);
    return c;
}

void copyLightSnapshot(LightConfig& out) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memcpy(&out, &s_light, sizeof(LightConfig));
    xSemaphoreGive(s_mutex);
}

void copyAlarmSnapshot(AlarmConfig& out) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memcpy(&out, &s_alarms, sizeof(AlarmConfig));
    xSemaphoreGive(s_mutex);
}

SystemSettings readSystemSettingsSnapshot() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    SystemSettings s = s_settings;
    xSemaphoreGive(s_mutex);
    return s;
}

StatusSnapshot readStatusSnapshot() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    StatusSnapshot st = s_status;
    xSemaphoreGive(s_mutex);
    return st;
}
