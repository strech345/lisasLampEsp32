// Update über die Weboberfläche (OTA) — Implementierung (siehe ota.h)
// Der Upload läuft im async_tcp-Task und schreibt Stück für Stück mit Update.write() in die freie
// App-Partition bzw. die Dateisystem-Partition. loop() wird nur für den Neustart beauftragt.
#include "ota.h"
#include <Update.h>
#include <esp_attr.h>
#include "captive_portal.h"
#include "debug_utils.h"
#include "event_log.h"
#include "web_commands.h"
#include "wifi_controller.h"

// Neustart nach OTA: Hotspot gleich wieder einschalten (RTC_NOINIT übersteht ESP.restart())
#define OTA_RESTART_MAGIC 0x07A0B001u
RTC_NOINIT_ATTR static uint32_t s_otaRestartMagic;

// Zustand eines Uploads (in request->_tempObject, die Bibliothek gibt ihn mit free() frei)
struct OtaState {
    bool owner;      // dieser Request schreibt gerade (nur einer gleichzeitig)
    bool failed;
    char error[80];
};

static volatile bool s_busy = false; // ein Update läuft
static volatile unsigned long s_lastChunkMs = 0; // letztes empfangenes Stück (abgebrochene Uploads erkennen)
#define OTA_STALE_MS 20000 // so lange ohne neues Stück → Upload gilt als abgebrochen

bool otaRestartStartsHotspot() {
    bool pending = s_otaRestartMagic == OTA_RESTART_MAGIC;
    s_otaRestartMagic = 0;
    return pending;
}

// Merkt einen Fehler im Zustand des Requests (erste Meldung gewinnt)
static void fail(OtaState* st, const char* msg) {
    if(!st->failed) {
        st->failed = true;
        strlcpy(st->error, msg, sizeof(st->error));
    }
}

// Upload-Stück (läuft im async_tcp-Task)
static void handleUpload(AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data,
                         size_t len, bool final) {
    if(index == 0) {
        OtaState* st = (OtaState*)calloc(1, sizeof(OtaState));
        request->_tempObject = st;
        if(st == nullptr)
            return;
        // Nur über den eigenen Hotspot und nur von der eigenen Seite
        if(request->client()->localIP() != IPAddress(4, 3, 2, 1)) {
            fail(st, "Update nur über den Hotspot der Lampe.");
            return;
        }
        if(!originMatchesHost(request)) {
            fail(st, "Origin passt nicht zum Host.");
            return;
        }
        if(s_busy && millis() - s_lastChunkMs < OTA_STALE_MS) {
            fail(st, "Es läuft schon ein Update.");
            return;
        }
        s_busy = false; // ggf. Rest eines abgerissenen Uploads (Verbindung weg, handleDone nie aufgerufen)
        bool fs = request->hasParam("target") && request->getParam("target")->value() == "fs";
        // Dateisystem-Image darf keine Firmware sein (Firmware beginnt mit 0xE9; die App-Partition prüft das selbst)
        if(fs && len > 0 && data[0] == 0xE9) {
            fail(st, "Das ist eine Firmware-Datei, kein Dateisystem-Image.");
            return;
        }
        if(Update.isRunning())
            Update.abort(); // Rest eines abgebrochenen Uploads
        if(!Update.begin(UPDATE_SIZE_UNKNOWN, fs ? U_SPIFFS : U_FLASH)) {
            fail(st, Update.errorString());
            return;
        }
        s_busy = true;
        s_lastChunkMs = millis();
        st->owner = true;
        noteWebActivity();
        char msg[52];
        snprintf(msg, sizeof(msg), "OTA start: %s %.30s", fs ? "fs" : "fw", filename.c_str());
        logEvent(msg);
        serialPrint(msg);
    }
    OtaState* st = (OtaState*)request->_tempObject;
    if(st == nullptr || !st->owner || st->failed)
        return;
    s_lastChunkMs = millis();
    if(len > 0 && Update.write(data, len) != len) {
        fail(st, Update.errorString());
        Update.abort();
        s_busy = false;
        return;
    }
    if(index % (64 * 1024) < len)
        noteWebActivity(); // langer Upload: Hotspot-Laufzeit nicht ablaufen lassen
    if(final) {
        if(!Update.end(true))
            fail(st, Update.errorString());
        s_busy = false;
    }
}

// Upload fertig (oder abgelehnt): Antwort senden, bei Erfolg Neustart beauftragen
static void handleDone(AsyncWebServerRequest* request) {
    OtaState* st = (OtaState*)request->_tempObject;
    if(st == nullptr) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Keine Datei empfangen.\"}");
        return;
    }
    if(st->owner && s_busy) { // Verbindung vor dem letzten Stück abgerissen
        Update.abort();
        s_busy = false;
        fail(st, "Upload unvollständig.");
    }
    if(st->failed) {
        char msg[52];
        snprintf(msg, sizeof(msg), "OTA failed: %.38s", st->error);
        logEvent(msg);
        serialPrint(String("OTA fehlgeschlagen: ") + st->error);
        request->send(400, "application/json",
                      String("{\"status\":\"error\",\"message\":\"Update fehlgeschlagen: ") + st->error + "\"}");
        return;
    }
    logEvent("OTA ok, restarting");
    s_otaRestartMagic = OTA_RESTART_MAGIC; // nach dem Neustart Hotspot wieder an
    request->send(200, "application/json", "{\"status\":\"ok\"}");
    queueWebCommand(STATE_CHANGE_RESTART, nullptr); // verzögerter Neustart in loop()
}

void setUpOta(AsyncWebServer& server) {
    server.on("/update", HTTP_POST, handleDone, handleUpload);
}
