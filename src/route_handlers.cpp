// HTTP-Routen-Handler — Implementierung
// Jeder Handler liest den Request (und ggf. Body), validiert das JSON und legt über den
// Zustandsänderungs-Callback nur einen AUFTRAG für loop() ab (K7). Handler laufen im async_tcp-Task
// und führen selbst keine Seiteneffekte aus (keine LEDs, kein WLAN-Neustart, kein Flash, kein Restart).
// POST-Header-Prüfung (Content-Type/Origin) und Body-Limit liegen in captive_portal.cpp.
#include "route_handlers.h"
#include "alarm.h" // TEST_RUN_MINUTES
#include <LittleFS.h>
#include "ota.h"
#include <ESPAsyncWebServer.h>
#include "debug_utils.h"
#include "json_utils.h"
#include "system_info.h" // getSystemInfoJson
#include "types.h"
#include "store.h"
#include "event_log.h"
#include "tsf_clock.h" // getTsfStatusJson
#include "rds_clock.h"
#include "rtc_crystal.h"
#include "web_commands.h" // queueJsonCommand
#include "shared_state.h" // Schnappschüsse von Config/Einstellungen/Status (nie direkt den globalen Zustand lesen)
#include "wifi_controller.h"
#include "captive_portal.h" // requestFromHotspot
#include "auth.h"
#include "speech_store.h" // speechStatusJson, speechPackValid
#include "speech_ids.h"   // speechIdParts
#include "audio_sounds.h" // SOUND_OFF, SOUND_COUNT
#include "lamp_state.h"   // TestRun
#include "audio.h" // isAudioBusy, audioCurrentSound, audioUnderruns (threadsicher: nur volatile lesen)
#include <vector>
#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_timer.h>

// Auftrags-Callback (queueWebCommand) — wird in initRouteHandlers gesetzt. Den globalen Zustand lesen die
// Handler nur über die Schnappschüsse aus shared_state.h (er wird in loop() geändert, hier ist der async_tcp-Task).
static GenericStateUpdateCallback g_stateCallback = nullptr;

// Sendet eine Fehlerantwort als JSON mit deutscher Meldung (Meldungen enthalten keine Anführungszeichen)
static void sendError(AsyncWebServerRequest* request, int code, const char* message) {
    request->send(code, "application/json", String("{\"status\":\"error\",\"message\":\"") + message + "\"}");
}

// Schalter, die über POST /set_option gesetzt werden: JSON-Name → Auftragstyp
struct OptionDef {
    const char* name;
    StateChangeType type;
};
static const OptionDef OPTIONS[] = {
    {"warnings", STATE_CHANGE_WARNINGS},
    {"deepSleep", STATE_CHANGE_DEEP_SLEEP},
    {"tsfFallback", STATE_CHANGE_TSF_FALLBACK},
    {"rdsClock", STATE_CHANGE_RDS_CLOCK},
    {"rtcCrystal", STATE_CHANGE_RTC_CRYSTAL}, // löst danach einen Neustart aus
    {"statusLed", STATE_CHANGE_STATUS_LED},   // Debug
    {"serialLog", STATE_CHANGE_SERIAL_LOG},   // Debug
    {"eventLog", STATE_CHANGE_EVENT_LOG},     // Debug
    {"logUsb", STATE_CHANGE_LOG_USB},         // Debug: Logs über USB statt UART
    {"speaker", STATE_CHANGE_SPEAKER},        // Töne: Lautsprecher (schließt RDS aus)
};

// POST /set_option {"option": "warnings|deepSleep|tsfFallback|rdsClock|rtcCrystal|statusLed|serialLog|
//                    eventLog|logUsb|speaker", "enabled": bool}
// RDS und Lautsprecher teilen sich G5–G7: rdsClock an bei Lautsprecher an (und umgekehrt) → 409.
// Legt einen Auftrag ab (Ausführung in loop(), kein WLAN-Neustart). Antwort bei rtcCrystal:
// {"status":"restarting"}, sonst {"status":"ok"}. Aktuelle Werte liefert /get_system_config.
static void handleSetOption(AsyncWebServerRequest* request, const String& body) {
    if(g_stateCallback == nullptr) {
        sendError(request, 500, "Kein Callback registriert.");
        return;
    }
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["option"].is<const char*>()
       || !doc["enabled"].is<bool>()) {
        sendError(request, 400, "Ungültiges JSON: option (Text) und enabled (true/false) erforderlich.");
        return;
    }
    const char* name = doc["option"];
    bool enabled = doc["enabled"];
    for(const OptionDef& opt : OPTIONS) {
        if(strcmp(opt.name, name) == 0) {
            if(enabled && (opt.type == STATE_CHANGE_RDS_CLOCK || opt.type == STATE_CHANGE_SPEAKER)) {
                const SystemSettings s = readSystemSettingsSnapshot();
                if(opt.type == STATE_CHANGE_RDS_CLOCK && s.speakerOn) {
                    sendError(request, 409, "Erst den Lautsprecher ausschalten.");
                    return;
                }
                if(opt.type == STATE_CHANGE_SPEAKER && s.rdsClockEnabled) {
                    sendError(request, 409, "Erst RDS ausschalten.");
                    return;
                }
            }
            g_stateCallback(opt.type, static_cast<void*>(&enabled)); // Callback kopiert den Wert
            bool restart = opt.type == STATE_CHANGE_RTC_CRYSTAL;
            request->send(200, "application/json", restart ? "{\"status\":\"restarting\"}" : "{\"status\":\"ok\"}");
            return;
        }
    }
    sendError(request, 400, "Unbekannte Option.");
}

// POST /set_led_count {"count": 1–MAX_LED_COUNT}: Anzahl der LEDs (sofort wirksam, gespeichert)
static void handleSetLedCount(AsyncWebServerRequest* request, const String& body) {
    if(g_stateCallback == nullptr) {
        sendError(request, 500, "Kein Callback registriert.");
        return;
    }
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["count"].is<int>()) {
        sendError(request, 400, "Ungültiges JSON: count (Zahl) erforderlich.");
        return;
    }
    int count = doc["count"];
    if(count < 1 || count > MAX_LED_COUNT) {
        char msg[48];
        snprintf(msg, sizeof(msg), "LED-Anzahl muss 1–%d sein.", MAX_LED_COUNT);
        sendError(request, 400, msg);
        return;
    }
    uint8_t value = (uint8_t)count;
    g_stateCallback(STATE_CHANGE_LED_COUNT, static_cast<void*>(&value)); // Callback kopiert den Wert
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// 503 während eines Oberflächen-Updates (LittleFS ausgehängt, ota.cpp); der Browser versucht es später erneut
static void sendFsBusy(AsyncWebServerRequest* request) {
    AsyncWebServerResponse* response = request->beginResponse(503, "text/plain", "Update läuft");
    response->addHeader("Retry-After", "10");
    request->send(response);
}

// Sendet eine gzip-komprimierte Datei aus LittleFS mit korrekten Cache-Headern
static void sendGzipFile(AsyncWebServerRequest* request, const char* path, const char* mimeType) {
    if(!fsAvailable()) {
        sendFsBusy(request);
        return;
    }
    if(!LittleFS.exists(path)) {
        request->send(404, "text/plain", "Not Found");
        return;
    }
    AsyncWebServerResponse* response = request->beginResponse(LittleFS, path, mimeType);
    if(response) {
        response->addHeader("Content-Encoding", "gzip");
        response->addHeader("Cache-Control", "public,max-age=31536000");
        request->send(response);
    } else {
        request->send(404, "text/plain", "File Not Found");
    }
}

static void handlePing(AsyncWebServerRequest* request, const String&) {
    request->send(200, "text/plain", "pong");
}

static void handleRoot(AsyncWebServerRequest* request, const String&) {
    serialPrintf("handleRoot: %s", request->url().c_str());

    const char* indexPath = "/index.html.gzip";
    if(!fsAvailable()) {
        sendFsBusy(request);
        return;
    }
    if(!LittleFS.exists(indexPath)) {
        serialPrint("index.html.gz not found");
        request->send(404, "text/plain", "index.html.gz not found");
        return;
    }

    AsyncWebServerResponse* response = request->beginResponse(LittleFS, indexPath, "text/html");
    if(response) {
        response->addHeader("Content-Encoding", "gzip");
        response->addHeader("Cache-Control", "no-cache, no-store, must-revalidate");
        response->addHeader("Set-Cookie", "portal_opened=1; Path=/; Max-Age=3600");
        request->send(response);
    } else {
        request->send(404, "text/plain", "File Not Found");
    }
}

static void handlePicoCSS(AsyncWebServerRequest* request, const String&) {
    serialPrintf("handlePicoCSS: %s", request->url().c_str());
    sendGzipFile(request, "/pico.min.css.gzip", "text/css");
}

static void handleAppJS(AsyncWebServerRequest* request, const String&) {
    serialPrintf("handleAppJS: %s", request->url().c_str());
    sendGzipFile(request, "/app.js.gzip", "application/javascript");
}

static void handleGetConfig(AsyncWebServerRequest* request, const String&) {

    serialPrintf("handleGetConfig: %s", request->url().c_str());
    String jsonResponse = createConfigJson(readLightSnapshot(), readAlarmSnapshot());
    request->send(200, "application/json", jsonResponse);
}

// Antwort, wenn die Auftrags-Queue voll ist (sehr viele Änderungen in kurzer Zeit)
static void sendBusy(AsyncWebServerRequest* request) {
    sendError(request, 503, "Lampe ist gerade beschäftigt, bitte gleich noch einmal versuchen.");
}

// Prüft das Teil-Update gegen den Schnappschuss (für eine sofortige Fehlermeldung) und legt den JSON-Text als
// Auftrag ab. loop() wendet ihn in Reihenfolge auf den dann aktuellen Stand an (Helligkeit bleibt unverändert).
static void handleSetConfig(AsyncWebServerRequest* request, const String& body) {

    serialPrintf("handleSetConfig: %s", request->url().c_str());
    if(body.isEmpty()) {
        sendError(request, 400, "JSON-Body fehlt.");
        return;
    }

    LightConfig light = readLightSnapshot();
    AlarmConfig alarms = readAlarmSnapshot();
    String error;
    if(!parseConfigJson(body, light, alarms, &error)) {
        sendError(request, 400, error.c_str());
        serialPrintf("Failed to parse /set_config JSON: %s", error.c_str());
        return;
    }

    if(!queueJsonCommand(STATE_CHANGE_CONFIG, body)) {
        sendBusy(request);
        return;
    }
    request->send(200, "application/json", "{\"status\":\"success\",\"message\":\"Configuration updated\"}");
}

static void handleGetSystemConfig(AsyncWebServerRequest* request, const String&) {

    serialPrintf("handleGetSystemConfig: %s", request->url().c_str());
    String jsonResponse = createSystemConfigJson(readSystemSettingsSnapshot());
    request->send(200, "application/json", jsonResponse);
}

// Prüft die Systemeinstellungen (SSID/Passwort-Längen …) gegen den Schnappschuss und legt den JSON-Text als
// Auftrag ab (Anwendung in Reihenfolge in loop()). Der Body wird bewusst nicht geloggt (enthält Passwörter).
static void handleSetSystemConfig(AsyncWebServerRequest* request, const String& body) {

    serialPrintf("handleSetSystemConfig: %s", request->url().c_str());
    if(body.isEmpty()) {
        sendError(request, 400, "JSON-Body fehlt.");
        return;
    }

    SystemSettings newSystemSettings = readSystemSettingsSnapshot();
    String error;
    if(!parseSystemConfigJson(body, newSystemSettings, &error)) {
        sendError(request, 400, error.c_str());
        serialPrintf("Failed to parse /set_system_config JSON: %s", error.c_str());
        return;
    }

    if(!queueJsonCommand(STATE_CHANGE_SYSTEM_CONFIG, body)) {
        sendBusy(request);
        return;
    }
    request->send(200, "application/json",
                  "{\"status\":\"success\",\"message\":\"System configuration updated\"}");
}

// GET /get_status: Uhr- und Abgleich-Status (NTP, Heimnetz gerade an, letzter Versuch, nächster Abgleich)
static void handleGetStatus(AsyncWebServerRequest* request, const String&) {

    const StatusSnapshot snap = readStatusSnapshot(); // in loop() gesammelt (höchstens 250 ms alt)
    const WiFiTestTracker& tracker = snap.tracker;

    WiFiStatus status;
    status.timeSinceLastTestMs = millis() - tracker.lastTestTime;
    status.timeSinceLastSucceededTestMs = millis() - tracker.lastSucceededTestTime;
    status.clockSynced = tracker.clockSynced;
    status.lastStaConnectionTime = tracker.lastStaConnectionTime;
    status.staConfigValid = tracker.staConfigValid;
    status.staActive = snap.staActive;
    status.lastSyncOk = snap.lastSyncOk;
    status.everSynced = tracker.lastSucceededTestTime != 0;
    status.nextSyncInMs = snap.nextSyncInMs;
    status.systemTime = time(NULL);

    if(tracker.clockSynced) {
        struct tm timeinfo;
        if(getLocalTime(&timeinfo)) {
            char buf[32];
            strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &timeinfo);
            status.currentTime = String(buf);
        }
    }

    request->send(200, "application/json", createWiFiStatusJson(status));
}

static void handleMeerkatImage(AsyncWebServerRequest* request, const String&) {
    const char* imagePath = "/meerkat.avif";
    if(!fsAvailable()) {
        sendFsBusy(request);
        return;
    }
    if(!LittleFS.exists(imagePath)) {
        serialPrint("meerkat.avif not found");
        request->send(404, "text/plain", "Image Not Found");
        return;
    }
    request->send(LittleFS, imagePath, "image/avif");
}

// GET /get_event_log[?since=<seq>]: gestreamt, nur Einträge nach since (UI holt so nur Neues)
static void handleGetEventLog(AsyncWebServerRequest* request, const String&) {
    uint32_t since = 0;
    if(request->hasParam("since"))
        since = (uint32_t)strtoul(request->getParam("since")->value().c_str(), nullptr, 10);
    serialPrintf("handleGetEventLog: since=%lu lastSeq=%lu", (unsigned long)since, (unsigned long)eventLogNewestSeq());
    sendEventLog(request, since);
}

// Neustart: Auftrag ablegen, loop() startet nach kurzer Verzögerung neu
static void handleRestart(AsyncWebServerRequest* request, const String&) {

    g_stateCallback(STATE_CHANGE_RESTART, nullptr);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// Werksreset: Auftrag ablegen, loop() setzt nach kurzer Verzögerung zurück und startet neu
static void handleFactoryReset(AsyncWebServerRequest* request, const String&) {

    g_stateCallback(STATE_CHANGE_FACTORY_RESET, nullptr);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /set_time {"unixMs": Date.now()}: Uhrzeit des verbundenen Geräts übernehmen (Auftrag für loop();
// der Empfangszeitpunkt wird mitgegeben, damit die Wartezeit bis loop() aufgeschlagen wird)
static void handleSetTime(AsyncWebServerRequest* request, const String& body) {
    const int64_t receivedMonoUs = esp_timer_get_time();
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["unixMs"].is<int64_t>()) {
        sendError(request, 400, "Ungültiges JSON: unixMs (Zahl) erforderlich.");
        return;
    }
    ClientTime ct = {doc["unixMs"].as<int64_t>(), receivedMonoUs};
    if(ct.unixMs < 1577836800000LL || ct.unixMs > 4102444800000LL) {
        sendError(request, 400, "Uhrzeit des Geräts ist unplausibel.");
        return;
    }
    g_stateCallback(STATE_CHANGE_SET_TIME, static_cast<void*>(&ct)); // Callback kopiert den Wert
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /trigger_rds_sync: RDS-Suchlauf von Hand (Auftrag für loop()); 409 ohne Modul oder wenn RDS aus ist.
// Ergebnis über /get_system_info → clock.rdsAt (rdsNextInS = 0, solange der Suchlauf läuft)
static void handleTriggerRdsSync(AsyncWebServerRequest* request, const String&) {
    if(readStatusSnapshot().rdsNextInS == -2) {
        sendError(request, 409, "RDS ist aus oder kein RDS-Modul gefunden.");
        return;
    }
    g_stateCallback(STATE_CHANGE_RDS_SYNC, nullptr);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// GET /get_speaker: {"on","playing","sound","underruns"} — Schalter aus dem Schnappschuss, Ton-Zustand direkt
// aus audio.cpp (volatile Werte, aus jedem Task lesbar)
static void handleGetSpeaker(AsyncWebServerRequest* request, const String&) {
    JsonDocument doc;
    doc["on"] = (bool)readSystemSettingsSnapshot().speakerOn;
    doc["playing"] = isAudioBusy();
    doc["sound"] = audioCurrentSound();
    doc["underruns"] = audioUnderruns();
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
}

// Name eines Testlaufs für JSON
static const char* testRunName(uint8_t t) {
    return t == TEST_RUN_ALARM ? "alarm" : (t == TEST_RUN_GOOD_NIGHT ? "goodnight" : "none");
}

// POST /test_run {"mode": "alarm" | "goodnight" | "stop"}: Wecker bzw. Gute Nacht 1 min lang testen (Auftrag in
// loop()); GET /test_run → {"mode", "leftMs", "totalMs"} (Stand höchstens 250 ms alt)
static void handleTestRun(AsyncWebServerRequest* request, const String& body) {
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["mode"].is<const char*>()) {
        sendError(request, 400, "Ungültiges JSON: mode erforderlich.");
        return;
    }
    const String mode = doc["mode"].as<const char*>();
    uint8_t t;
    if(mode == "alarm")
        t = TEST_RUN_ALARM;
    else if(mode == "goodnight")
        t = TEST_RUN_GOOD_NIGHT;
    else if(mode == "stop")
        t = TEST_RUN_NONE;
    else {
        sendError(request, 400, "mode: alarm, goodnight oder stop.");
        return;
    }
    g_stateCallback(STATE_CHANGE_TEST_RUN, &t);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /curve_preview {"kind": "light" | "volume" | "stop", "level": 0–7, "sound": Klang}: solange ein Punkt im
// Diagramm gehalten wird, zeigt die Lampe diese Helligkeit bzw. spielt den Klang (ohne: Probeton) mit dieser
// Lautstärke; "stop" stellt den Zustand wieder her (sonst spätestens nach 30 s). Auftrag in loop().
static void handleCurvePreview(AsyncWebServerRequest* request, const String& body) {
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["kind"].is<const char*>()) {
        sendError(request, 400, "Ungültiges JSON: kind erforderlich.");
        return;
    }
    const String kind = doc["kind"].as<const char*>();
    CurvePreview p = {CURVE_PREVIEW_STOP, 0, SOUND_OFF};
    if(kind == "light")
        p.kind = CURVE_PREVIEW_LIGHT;
    else if(kind == "volume")
        p.kind = CURVE_PREVIEW_VOLUME;
    else if(kind != "stop") {
        sendError(request, 400, "kind: light, volume oder stop.");
        return;
    }
    const int level = doc["level"] | 0;
    const int sound = doc["sound"] | 0;
    if(level < 0 || level > 7 || sound < 0 || sound >= SOUND_COUNT) {
        sendError(request, 400, "level 0–7, sound 0 … soundCount − 1.");
        return;
    }
    p.level = level;
    p.sound = sound;
    g_stateCallback(STATE_CHANGE_CURVE_PREVIEW, &p);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleGetTestRun(AsyncWebServerRequest* request, const String&) {
    const StatusSnapshot snap = readStatusSnapshot();
    JsonDocument doc;
    doc["mode"] = testRunName(snap.testRun);
    doc["leftMs"] = snap.testRunLeftMs;
    doc["totalMs"] = TEST_RUN_MINUTES * 60000u; // Gesamtdauer: die Oberfläche zeigt damit den Zeitpunkt im Diagramm
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
}

// GET /get_speech: Inhaltsverzeichnis des Ansage-Pakets (speech_store.cpp, liest stückweise aus dem Flash)
static void handleGetSpeech(AsyncWebServerRequest* request, const String&) {
    request->send(200, "application/json", speechStatusJson());
}

// POST /play_speech {"id":"nacht","n":1}: diese Variante auf der Lampe anhören (Auftrag in loop()).
// 409, wenn kein gültiges Paket da ist oder RDS an ist; 404, wenn es die Variante oder die Kennung nicht (mehr) gibt.
static void handlePlaySpeech(AsyncWebServerRequest* request, const String& body) {
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["id"].is<const char*>() || !doc["n"].is<int>()) {
        sendError(request, 400, "Ungültiges JSON: id (Text) und n (Zahl ab 1) erforderlich.");
        return;
    }
    if(!speechPackValid()) {
        sendError(request, 409, "Kein gültiges Ansage-Paket auf der Lampe.");
        return;
    }
    if(readSystemSettingsSnapshot().rdsClockEnabled) {
        sendError(request, 409, "Erst RDS ausschalten.");
        return;
    }
    SpeechRequest req = {};
    strlcpy(req.id, doc["id"].as<const char*>(), sizeof(req.id));
    const int n = doc["n"].as<int>();
    if(speechIdParts(req.id) == 0) {
        sendError(request, 404, "Diese Ansage gibt es nicht.");
        return;
    }
    if(n < 1 || n > 65535) {
        sendError(request, 400, "n muss ab 1 sein.");
        return;
    }
    req.n = (uint16_t)n;
    if(n > speechVariantCount(req.id)) {
        sendError(request, 404, "Diese Ansage gibt es nicht.");
        return;
    }
    g_stateCallback(STATE_CHANGE_PLAY_SPEECH, &req); // Callback kopiert den Auftrag
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /play_sound {"sound": 1 … SOUND_COUNT − 1}: Klang 20 s probehören (Auftrag in loop()); {"sound": 0} beendet
// die Probe. 409, wenn RDS an ist (dann gehören G5–G7 dem RDS-Modul).
static void handlePlaySound(AsyncWebServerRequest* request, const String& body) {
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["sound"].is<int>()) {
        sendError(request, 400, "Ungültiges JSON: sound erforderlich.");
        return;
    }
    const int sound = doc["sound"].as<int>();
    if(sound < 0 || sound >= SOUND_COUNT) {
        sendError(request, 400, "Unbekannter Klang.");
        return;
    }
    if(sound != SOUND_OFF && readSystemSettingsSnapshot().rdsClockEnabled) {
        sendError(request, 409, "Erst RDS ausschalten.");
        return;
    }
    uint8_t s = (uint8_t)sound;
    g_stateCallback(STATE_CHANGE_PLAY_SOUND, &s);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /speaker_test: spielt 3 s den Probeton (Sanfter Ton) als Auftrag in loop(), auch bei ausgeschaltetem
// Lautsprecher (zum Prüfen der Verdrahtung); 409, wenn RDS an ist (dann gehören G5–G7 dem RDS-Modul)
static void handleSpeakerTest(AsyncWebServerRequest* request, const String&) {
    if(readSystemSettingsSnapshot().rdsClockEnabled) {
        sendError(request, 409, "Erst RDS ausschalten.");
        return;
    }
    g_stateCallback(STATE_CHANGE_SPEAKER_TEST, nullptr);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// NTP-Resync als Auftrag (wird in loop() ausgeführt); 409 ohne gespeichertes Heimnetz
static void handleTriggerNtpSync(AsyncWebServerRequest* request, const String&) {
    if(readStatusSnapshot().nextSyncInMs == -1) {
        sendError(request, 409, "Kein Heimnetz eingetragen – NTP nicht möglich.");
        return;
    }
    g_stateCallback(STATE_CHANGE_NTP_RESYNC, nullptr);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleGetTsfFallback(AsyncWebServerRequest* request, const String&) {

    request->send(200, "application/json", getTsfStatusJson());
}

static void handleGetRdsClock(AsyncWebServerRequest* request, const String&) {

    request->send(200, "application/json", getRdsStatusJson());
}

static void handleGetRtcCrystal(AsyncWebServerRequest* request, const String&) {

    request->send(200, "application/json", getRtcCrystalStatusJson());
}

// POST /search_rtc_crystal: Quarz-Suche starten (Ergebnis über GET /get_rtc_crystal, searching=false wenn fertig)
static void handleSearchRtcCrystal(AsyncWebServerRequest* request, const String&) {
    if(!requestRtcCrystalSearch()) {
        sendError(request, 409, "Quarz ist bereits aktiv.");
        return;
    }
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// POST /trigger_wifi_scan: WLAN-Suche starten (Ergebnis über GET /get_wifi_scan abholen)
// WLAN-Suche und -Test trennen kurz das Heimnetz — über das Heimnetz bedient, schnitte man sich selbst die
// Verbindung ab und bekäme das Ergebnis nicht. Deshalb nur über den Hotspot (sonst 409). true = darf laufen.
// (Die Optimierung darf auch über das Heimnetz: Die Seite wartet den Lauf ab, danach verbindet die Lampe wieder.)
static bool wifiToolAllowed(AsyncWebServerRequest* request) {
    if(requestFromHotspot(request))
        return true;
    sendError(request, 409, "Nur über den Hotspot der Lampe möglich (trennt kurz das Heimnetz).");
    return false;
}

static void handleTriggerWifiScan(AsyncWebServerRequest* request, const String&) {
    if(!wifiToolAllowed(request))
        return;
    if(!requestWifiScan()) {
        sendError(request, 409, "WLAN ist gerade beschäftigt.");
        return;
    }
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleGetWifiScan(AsyncWebServerRequest* request, const String&) {
    request->send(200, "application/json", getWifiScanJson());
}

// POST /test_wifi {"slot": 1|2, "ssid": "...", "password": "..."}: Verbindungstest starten.
// password "******" = gespeichertes Passwort des Feldes. Ergebnis über GET /get_wifi_test.
static void handleTestWifi(AsyncWebServerRequest* request, const String& body) {
    if(!wifiToolAllowed(request))
        return;
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["ssid"].is<const char*>()) {
        sendError(request, 400, "Ungültiges JSON: ssid erforderlich.");
        return;
    }
    const char* ssid = doc["ssid"];
    const char* pw = doc["password"] | "";
    uint8_t slot = doc["slot"] | 1;
    size_t ssidLen = strlen(ssid), pwLen = strlen(pw);
    if(ssidLen < 1 || ssidLen > 32) {
        sendError(request, 400, "WLAN-Name muss 1–32 Zeichen lang sein.");
        return;
    }
    if(pwLen > 63 || (pwLen > 0 && pwLen < 8 && strcmp(pw, PASSWORD_MASK) != 0)) {
        sendError(request, 400, "Passwort muss leer oder 8–63 Zeichen lang sein.");
        return;
    }
    if(!requestWifiTest(slot == 2 ? 2 : 1, ssid, pw)) {
        sendError(request, 409, "WLAN ist gerade beschäftigt.");
        return;
    }
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleGetWifiTest(AsyncWebServerRequest* request, const String&) {
    request->send(200, "application/json", getWifiTestJson());
}

// POST /trigger_wifi_tune: Messlauf der WLAN-Optimierung mit dem gespeicherten Heimnetz starten (≈ 2–6 min);
// Ergebnis über GET /get_wifi_tune. 409 = Suche/Test/Optimierung läuft schon. Auch über das Heimnetz: Während des
// Laufs ist die Lampe dort nicht erreichbar, danach verbindet die Bediensitzung sie wieder (endTool) und die Seite
// holt das Ergebnis ab.
static void handleTriggerWifiTune(AsyncWebServerRequest* request, const String&) {
    if(!requestWifiTune()) {
        sendError(request, 409, "WLAN ist gerade beschäftigt.");
        return;
    }
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleGetWifiTune(AsyncWebServerRequest* request, const String&) {
    request->send(200, "application/json", getWifiTuneJson());
}

// GET /wifi_speedtest?n=<Byte>: Testdaten für die Handy-Phase der WLAN-Optimierung (Standard 32 KB, 1 KB–256 KB).
// Die Weboberfläche fragt während eines Messlaufs ununterbrochen an. Testdaten gibt es nur in der Handy-Phase
// (die Lampe zählt beim Füllen des Sendepuffers mit, noteTuneApBytes, und pingt das Gerät an); sonst sofort
// 204 ohne Inhalt — sonst belegte der Download den Funkkanal, während die Lampe den Router anpingt (gemessen:
// 10–80 % Verlust). Inhalt ist ein festes Muster, nie gecacht.
static void handleWifiSpeedtest(AsyncWebServerRequest* request, const String&) {
    const uint32_t ip = (uint32_t)request->client()->remoteIP(); // das Handy (wird in der Handy-Phase gepingt)
    if(!tuneApPhaseActive()) {
        noteTuneApBytes(0, ip); // Adresse schon vor der Handy-Phase merken
        request->send(204);
        return;
    }
    size_t n = 32768;
    if(request->hasParam("n"))
        n = (size_t)strtoul(request->getParam("n")->value().c_str(), nullptr, 10);
    n = n < 1024 ? 1024 : n > 262144 ? 262144 : n;
    AsyncWebServerResponse* response = request->beginResponse(
        "application/octet-stream", n, [n, ip](uint8_t* buf, size_t maxLen, size_t index) -> size_t {
            const size_t len = index >= n ? 0 : (n - index < maxLen ? n - index : maxLen);
            memset(buf, 'L', len);
            noteTuneApBytes(len, ip);
            return len;
        });
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

// POST /clear_wifi_tune: gesammelte Messwerte der Optimierung löschen (neuer Standort); 409 = Lauf aktiv
static void handleClearWifiTune(AsyncWebServerRequest* request, const String&) {
    if(!requestWifiTuneClear()) {
        sendError(request, 409, "Optimierung läuft gerade.");
        return;
    }
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

// Live-Systemdaten (Heap, CPU, Flash, Temperatur, Hotspot-Geräte …); die Absender-IP markiert das eigene Gerät
static void handleGetSystemInfo(AsyncWebServerRequest* request, const String&) {
    request->send(200, "application/json", getSystemInfoJson(request->client()->remoteIP()));
}

// Kanal und Adresse von Hotspot und Heimnetz (aktuell oder zuletzt bekannt), über welches Netz diese Anfrage
// kam und ob im Heimnetz eine Anmeldung nötig ist:
// {"via":"hotspot|home","loginRequired":bool,"ap":{"on","ip","ch"},"sta":{"on","connected","ip","ch"}}
// ip "" bzw. ch 0 = unbekannt
static void handleGetNetInfo(AsyncWebServerRequest* request, const String&) {
    const NetInfo n = readStatusSnapshot().net;
    JsonDocument doc;
    doc["via"] = requestFromHotspot(request) ? "hotspot" : "home";
    doc["loginRequired"] = authLoginRequired();
    JsonObject ap = doc["ap"].to<JsonObject>();
    ap["on"] = n.apOn;
    ap["ip"] = IPAddress(n.apIp).toString();
    ap["ch"] = n.apCh;
    ap["bw"] = n.apBw;               // genutzte Bandbreite 20/40 (0 = Hotspot aus)
    ap["bwDefault"] = n.apBwDefault; // „Standard“ des Treibers 20/40 (0 = noch nicht ermittelt)
    JsonObject sta = doc["sta"].to<JsonObject>();
    sta["on"] = n.staOn;
    sta["connected"] = n.staConnected;
    sta["ip"] = n.staIp ? IPAddress(n.staIp).toString() : String("");
    sta["ch"] = n.staCh;
    sta["bw"] = n.staBw;               // genutzte Bandbreite 20/40 (aktuell bzw. zuletzt, 0 = unbekannt)
    sta["bwDefault"] = n.staBwDefault; // „Standard“ des Treibers 20/40 (0 = noch nicht ermittelt)
    // Heimnetz-Zugang der Sitzung: off | searching | connecting | connected | not_found | failed | lost
    sta["home"] = homeStateName(n.home);
    sta["reason"] = n.homeReason; // failed/lost: Trennungsgrund des WLAN-Treibers (0 = keiner)
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
}

// Anmeldung im Heimnetz: {"password":"…"} → {"status":"ok","token":"…"}; falsch → 401, gesperrt → 429
static void handleLogin(AsyncWebServerRequest* request, const String& body) {
    JsonDocument doc;
    if(body.isEmpty() || deserializeJson(doc, body) || !doc["password"].is<const char*>()) {
        sendError(request, 400, "Ungültiges JSON: password erforderlich.");
        return;
    }
    char token[40] = "";
    LoginResult r = authLogin(doc["password"], token, sizeof(token));
    if(r == LoginResult::LOCKED) {
        sendError(request, 429, "Zu viele Fehlversuche – bitte eine Minute warten.");
        return;
    }
    if(r != LoginResult::OK) {
        sendError(request, 401, "Passwort falsch.");
        return;
    }
    JsonDocument res;
    res["status"] = "ok";
    res["token"] = (const char*)token;
    String out;
    serializeJson(res, out);
    request->send(200, "application/json", out);
}

// Initialisiert Handler-Zustand und gibt alle Routen zurück
std::vector<Route> initRouteHandlers(GenericStateUpdateCallback stateCallback) {
    g_stateCallback = stateCallback;

    // --- Routentabelle: URL → Handler ---
    // open = true: ohne Anmeldung erreichbar (Seite und Bilder, /login), alle übrigen im Heimnetz nur mit Token
    return {{"/", HTTP_GET, handleRoot, true},
            {"/pico.min.css", HTTP_GET, handlePicoCSS, true},
            {"/app.js", HTTP_GET, handleAppJS, true},
            {"/login", HTTP_POST, handleLogin, true},
            {"/get_net_info", HTTP_GET, handleGetNetInfo},
            {"/get_config", HTTP_GET, handleGetConfig},
            {"/set_config", HTTP_POST, handleSetConfig},
            {"/get_system_config", HTTP_GET, handleGetSystemConfig},
            {"/set_system_config", HTTP_POST, handleSetSystemConfig},
            {"/get_status", HTTP_GET, handleGetStatus},
            {"/get_system_info", HTTP_GET, handleGetSystemInfo},
            {"/meerkat.avif", HTTP_GET, handleMeerkatImage, true},
            {"/set_option", HTTP_POST, handleSetOption},
            {"/set_led_count", HTTP_POST, handleSetLedCount},
            {"/get_event_log", HTTP_GET, handleGetEventLog},
            {"/restart", HTTP_POST, handleRestart},
            {"/ping", HTTP_GET, handlePing},
            {"/get_tsf_fallback", HTTP_GET, handleGetTsfFallback},
            {"/get_rds_clock", HTTP_GET, handleGetRdsClock},
            {"/get_rtc_crystal", HTTP_GET, handleGetRtcCrystal},
            {"/search_rtc_crystal", HTTP_POST, handleSearchRtcCrystal},
            {"/trigger_ntp_sync", HTTP_POST, handleTriggerNtpSync},
            {"/trigger_rds_sync", HTTP_POST, handleTriggerRdsSync},
            {"/get_speaker", HTTP_GET, handleGetSpeaker},
            {"/get_speech", HTTP_GET, handleGetSpeech},
            {"/play_speech", HTTP_POST, handlePlaySpeech},
            {"/speaker_test", HTTP_POST, handleSpeakerTest},
            {"/play_sound", HTTP_POST, handlePlaySound},
            {"/test_run", HTTP_POST, handleTestRun},
            {"/test_run", HTTP_GET, handleGetTestRun},
            {"/curve_preview", HTTP_POST, handleCurvePreview},
            {"/set_time", HTTP_POST, handleSetTime},
            {"/trigger_wifi_scan", HTTP_POST, handleTriggerWifiScan},
            {"/get_wifi_scan", HTTP_GET, handleGetWifiScan},
            {"/test_wifi", HTTP_POST, handleTestWifi},
            {"/get_wifi_test", HTTP_GET, handleGetWifiTest},
            {"/trigger_wifi_tune", HTTP_POST, handleTriggerWifiTune},
            {"/get_wifi_tune", HTTP_GET, handleGetWifiTune},
            {"/clear_wifi_tune", HTTP_POST, handleClearWifiTune},
            {"/wifi_speedtest", HTTP_GET, handleWifiSpeedtest},
            {"/factory_reset", HTTP_POST, handleFactoryReset}};
}
