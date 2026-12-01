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

// Quellen (globaler Zustand aus main.cpp, nur in loop() geändert)
static const FullConfig* s_srcConfig = nullptr;
static const SystemSettings* s_srcSettings = nullptr;
static const WiFiTestTracker* s_srcTracker = nullptr;

// Veröffentlichte Kopien (nur unter s_mutex lesen/schreiben)
static FullConfig s_config;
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
    return st;
}

// Veröffentlicht Config/Einstellungen (nur bei Änderung oder force) und den Status
static void publish(bool force) {
    bool configChanged = force || memcmp(&s_config, s_srcConfig, sizeof(FullConfig)) != 0;
    bool settingsChanged = force || memcmp(&s_settings, s_srcSettings, sizeof(SystemSettings)) != 0;
    StatusSnapshot st = collectStatus();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if(configChanged)
        memcpy(&s_config, s_srcConfig, sizeof(FullConfig));
    if(settingsChanged)
        memcpy(&s_settings, s_srcSettings, sizeof(SystemSettings));
    s_status = st;
    xSemaphoreGive(s_mutex);
}

void initSharedState(const FullConfig* config, const SystemSettings* settings, const WiFiTestTracker* tracker) {
    s_srcConfig = config;
    s_srcSettings = settings;
    s_srcTracker = tracker;
    publish(true);
}

void sharedStateLoop() {
    if(s_srcConfig == nullptr)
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
    // memcmp ohne Sperre: s_config/s_settings schreibt nur dieser Task (loop()), Lesen ist hier sicher
    bool changed = memcmp(&s_config, s_srcConfig, sizeof(FullConfig)) != 0
                   || memcmp(&s_settings, s_srcSettings, sizeof(SystemSettings)) != 0;
    static unsigned long lastStatusMs = 0;
    if(changed || isTimeForAction(&lastStatusMs, 250))
        publish(false);
}

void publishSharedStateNow() {
    if(s_srcConfig != nullptr)
        publish(false);
}

FullConfig readConfigSnapshot() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    FullConfig c = s_config;
    xSemaphoreGive(s_mutex);
    return c;
}

void copyConfigSnapshot(FullConfig& out) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memcpy(&out, &s_config, sizeof(FullConfig));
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
