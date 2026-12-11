// Push-Nachrichten an die Weboberfläche (Server-Sent Events) — Implementierung
// Läuft in loop(): vergleicht den Schnappschuss (shared_state) und das Ereignisprotokoll mit dem zuletzt
// gemeldeten Stand und sendet nur bei Änderung. Ohne verbundene Clients passiert nichts.
#include "events.h"
#include "auth.h"
#include <string.h>
#include "event_log.h"
#include "shared_state.h"
#include "system_utils.h"
#include "debug_utils.h"
#include "captive_portal.h"

#define MAX_SSE_CLIENTS 4               // je Gerät am Hotspot eine Verbindung
#define SSE_RECONNECT_MS 5000           // Wartezeit des Browsers vor dem Wiederverbinden
#define SSE_CHECK_INTERVAL_MS 200       // so oft auf Änderungen prüfen
#define SSE_LOG_MIN_INTERVAL_MS 1000    // "log" höchstens einmal pro Sekunde
#define SSE_PING_INTERVAL_MS 30000      // Lebenszeichen

static AsyncEventSource s_events("/events");

void setUpEvents(AsyncWebServer& server) {
    // Über den Hotspot oder angemeldet im Heimnetz (Token als ?token=, EventSource kann keine Header setzen;
    // wie die übrige API, captive_portal.cpp). Zu viele offene Verbindungen ablehnen (jede belegt einen
    // Socket); die UI fragt dann per Polling
    s_events.authorizeConnect([](AsyncWebServerRequest* request) {
        if(!requestAuthorized(request))
            return false;
        bool ok = s_events.count() < MAX_SSE_CLIENTS;
        if(!ok)
            serialPrint("SSE: Verbindung abgelehnt (zu viele)");
        return ok;
    });
    // Achtung: Die Bibliothek ruft onConnect mit gesperrter Client-Liste auf — hier nie s_events.count()
    // oder s_events.send() aufrufen (gleicher, nicht rekursiver Mutex → Selbstblockade des Webserver-Tasks,
    // nach 15 s Watchdog-Neustart)
    s_events.onConnect([](AsyncEventSourceClient* client) {
        client->send("{}", "hello", 0, SSE_RECONNECT_MS); // setzt die Wiederverbindungszeit des Browsers
        serialPrint("SSE: Client verbunden");
    });
    s_events.onDisconnect([](AsyncEventSourceClient*) { serialPrint("SSE: Client getrennt"); });
    server.addHandler(&s_events);
}

// Zuletzt gemeldeter Stand
static bool s_haveLast = false;
static int s_lastState = -1;
static uint8_t s_lastActiveSet = 0;
static uint8_t s_lastBrightness = 0;
static LightConfig s_lastLight;  // ohne aktive Szene/Helligkeit (die meldet "lamp")
static AlarmConfig s_lastAlarms;
static uint32_t s_configRev = 0;
static uint32_t s_lastLogSeq = 0;

void eventsLoop(const LampState* lampState) {
    static unsigned long lastCheckMs = 0, lastLogMs = 0, lastPingMs = 0;
    if(!isTimeForAction(&lastCheckMs, SSE_CHECK_INTERVAL_MS))
        return;
    // Ohne verbundene Oberfläche nichts vergleichen; beim nächsten Client den Stand neu merken. Änderungen ohne
    // Client wurden auch vorher nicht gesendet (die Oberfläche lädt beim Start alles und fragt ohne Push per Polling)
    if(s_events.count() == 0) {
        s_haveLast = false;
        return;
    }

    LightConfig cfg;
    AlarmConfig alarms;
    copyLightSnapshot(cfg); // Rohkopien (memcpy): gleiche Füllbytes, memcmp ist zuverlässig
    copyAlarmSnapshot(alarms);
    const uint8_t activeSet = cfg.activeSet, brightness = cfg.brightnessMode;
    cfg.activeSet = 0;
    cfg.brightnessMode = 0;
    const uint32_t logSeq = eventLogNewestSeq();

    if(!s_haveLast) { // erster Durchlauf: nur merken
        s_haveLast = true;
        s_lastState = *lampState;
        s_lastActiveSet = activeSet;
        s_lastBrightness = brightness;
        memcpy(&s_lastLight, &cfg, sizeof(cfg));
        memcpy(&s_lastAlarms, &alarms, sizeof(alarms));
        s_lastLogSeq = logSeq;
        return;
    }

    char buf[80];
    if(*lampState != s_lastState || activeSet != s_lastActiveSet || brightness != s_lastBrightness) {
        s_lastState = *lampState;
        s_lastActiveSet = activeSet;
        s_lastBrightness = brightness;
        snprintf(buf, sizeof(buf), "{\"state\":%d,\"activeSet\":%u,\"brightness\":%u}", s_lastState,
                 (unsigned)activeSet, (unsigned)brightness);
        s_events.send(buf, "lamp");
        serialPrintf("SSE lamp: %s", buf);
    }
    if(memcmp(&cfg, &s_lastLight, sizeof(cfg)) != 0 || memcmp(&alarms, &s_lastAlarms, sizeof(alarms)) != 0) {
        memcpy(&s_lastLight, &cfg, sizeof(cfg));
        memcpy(&s_lastAlarms, &alarms, sizeof(alarms));
        s_configRev++;
        snprintf(buf, sizeof(buf), "{\"rev\":%lu}", (unsigned long)s_configRev);
        s_events.send(buf, "config");
        serialPrintf("SSE config: %s", buf);
    }
    if(logSeq != s_lastLogSeq && millis() - lastLogMs >= SSE_LOG_MIN_INTERVAL_MS) {
        s_lastLogSeq = logSeq;
        lastLogMs = millis();
        snprintf(buf, sizeof(buf), "{\"lastSeq\":%lu}", (unsigned long)logSeq);
        s_events.send(buf, "log");
        serialPrintf("SSE log: %s", buf);
    }
    if(isTimeForAction(&lastPingMs, SSE_PING_INTERVAL_MS))
        s_events.send("{}", "ping");
}
