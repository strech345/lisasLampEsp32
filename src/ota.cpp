// Update über die Weboberfläche (OTA) — Implementierung (siehe ota.h)
// Der Upload läuft im async_tcp-Task und schreibt Stück für Stück mit Update.write() in die freie
// App-Partition bzw. die Dateisystem-Partition. loop() wird nur für den Neustart beauftragt.
// Rückfall: Eine neue Firmware startet im Probelauf (ESP_OTA_IMG_PENDING_VERIFY) und wird erst nach einer
// stabilen Phase bestätigt. Startet sie vorher neu (Absturz, Watchdog), nimmt der Bootloader die alte Version.
// Merker über den Neustart hinweg liegen im NVS, nicht im RTC_NOINIT-Speicher: Alte und neue Firmware
// belegen den RTC-Speicher unterschiedlich (die IDF lädt dort beim Start sogar initialisierte Daten hin) —
// ein RTC-Merker der einen Version wäre für die andere verloren oder Datenmüll.
#include "ota.h"
#include <Update.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include "captive_portal.h"
#include "debug_utils.h"
#include "event_log.h"
#include "web_commands.h"
#include "wifi_controller.h"

// NVS-Merker (Namensraum "ota"), geschrieben nur aus loop()/setup():
//   "hotspot" = 1: nach dem Neustart Hotspot gleich wieder an (zweites Teil-Update folgt)
//   "verify"  = 1: eine neue Firmware ist im Probelauf → findet ihn eine nicht wartende Firmware beim
//                  Start, wurde zurückgerollt
#define OTA_NVS_NAMESPACE "ota"
static bool s_startHotspot = false;           // beim Start aus dem NVS gelesen
static volatile bool s_hotspotAfterRestart = false; // Upload ok → vor dem Neustart ins NVS schreiben
static bool s_pendingVerify = false;   // diese Firmware ist noch nicht bestätigt
#define OTA_CONFIRM_AFTER_MS 60000     // so lange muss eine neue Firmware stabil laufen

// Setzt (value = true) oder löscht einen Merker im NVS
static void setNvsFlag(const char* key, bool value) {
    Preferences p;
    if(!p.begin(OTA_NVS_NAMESPACE, false))
        return;
    if(value)
        p.putUChar(key, 1);
    else if(p.isKey(key))
        p.remove(key);
    p.end();
}

// Zustand eines Uploads (in request->_tempObject, die Bibliothek gibt ihn mit free() frei)
struct OtaState {
    bool owner;      // dieser Request schreibt gerade (nur einer gleichzeitig)
    bool failed;
    char error[80];
};

static volatile bool s_busy = false; // ein Update läuft
static volatile unsigned long s_lastChunkMs = 0; // letztes empfangenes Stück (abgebrochene Uploads erkennen)
#define OTA_STALE_MS 20000 // so lange ohne neues Stück → Upload gilt als abgebrochen
// Dateisystem während eines Oberflächen-Updates ausgehängt (seine Partition wird gerade überschrieben).
// LittleFS benutzt nur der async_tcp-Task (Datei-Routen, Systemmonitor) — derselbe Task wie der Upload,
// daher kein gleichzeitiger Zugriff beim Aus- und Einhängen.
static volatile bool s_fsUnmounted = false;

bool fsAvailable() {
    return !s_fsUnmounted;
}

// Hängt das Dateisystem nach einem gescheiterten/abgebrochenen Oberflächen-Update wieder ein
static void remountFs() {
    if(!s_fsUnmounted)
        return;
    if(!LittleFS.begin())
        serialPrint("OTA: LittleFS lässt sich nicht wieder einhängen");
    s_fsUnmounted = false;
}

// Überschreibt die schwache Funktion der Arduino-Core: Die neue Firmware NICHT schon vor setup() als gültig
// markieren — das übernimmt otaConfirmIfPending() nach dem Probelauf
extern "C" bool verifyRollbackLater() {
    return true;
}

void otaBootCheck() {
    bool verifyFlag = false;
    Preferences p;
    if(p.begin(OTA_NVS_NAMESPACE, true)) { // fehlt der Namensraum noch, scheitert das (kein Merker)
        s_startHotspot = p.getUChar("hotspot", 0) == 1;
        verifyFlag = p.getUChar("verify", 0) == 1;
        p.end();
    }

    esp_ota_img_states_t state;
    const esp_partition_t* running = esp_ota_get_running_partition();
    if(running != nullptr && esp_ota_get_state_partition(running, &state) == ESP_OK &&
       state == ESP_OTA_IMG_PENDING_VERIFY) {
        s_pendingVerify = true;
        if(!verifyFlag)
            setNvsFlag("verify", true);
        logEvent("OTA: neue Firmware im Probelauf");
        serialPrint("OTA: neue Firmware im Probelauf, Bestätigung nach 60 s");
    } else if(verifyFlag) {
        // Die vorige (neue) Firmware war im Probelauf und ist abgestürzt → Bootloader hat diese alte gewählt
        setNvsFlag("verify", false);
        s_startHotspot = true; // wer gerade über den Hotspot aktualisiert hat, soll gleich wieder dran
        logEvent("OTA: zurückgerollt");
        serialPrint("OTA: neue Firmware abgestürzt, alte Version läuft wieder");
    }
}

void otaConfirmIfPending() {
    if(!s_pendingVerify)
        return;
    s_pendingVerify = false;
    esp_ota_mark_app_valid_cancel_rollback();
    setNvsFlag("verify", false);
    logEvent("OTA: Firmware bestätigt");
    serialPrint("OTA: neue Firmware bestätigt");
}

void otaLoop() {
    if(s_pendingVerify && millis() >= OTA_CONFIRM_AFTER_MS)
        otaConfirmIfPending();
}

void otaBeforeRestart() {
    otaConfirmIfPending();
    if(s_hotspotAfterRestart)
        setNvsFlag("hotspot", true);
}

bool otaRestartStartsHotspot() {
    bool start = s_startHotspot;
    s_startHotspot = false;
    // Erst hier löschen, nicht schon in otaBootCheck(): Stürzt die neue Firmware vorher ab, braucht die
    // zurückgerollte alte den Merker noch
    if(start)
        setNvsFlag("hotspot", false);
    return start;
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
        if(!requestFromHotspot(request)) {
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
        remountFs();    // dito, falls dieser Rest ein Oberflächen-Update war
        bool fs = request->hasParam("target") && request->getParam("target")->value() == "fs";
        // Dateisystem-Image darf keine Firmware sein (Firmware beginnt mit 0xE9; die App-Partition prüft das selbst)
        if(fs && len > 0 && data[0] == 0xE9) {
            fail(st, "Das ist eine Firmware-Datei, kein Dateisystem-Image.");
            return;
        }
        if(Update.isRunning())
            Update.abort(); // Rest eines abgebrochenen Uploads
        if(fs) {
            LittleFS.end(); // nicht eingehängt lassen, während die Partition überschrieben wird
            s_fsUnmounted = true;
        }
        if(!Update.begin(UPDATE_SIZE_UNKNOWN, fs ? U_SPIFFS : U_FLASH)) {
            fail(st, Update.errorString());
            remountFs();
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
        remountFs(); // Partition halb beschrieben — einhängen klappt evtl. nicht, die Lampe läuft trotzdem
        return;
    }
    if(index % (64 * 1024) < len)
        noteWebActivity(); // langer Upload: Hotspot-Laufzeit nicht ablaufen lassen
    if(final) {
        if(!Update.end(true)) {
            fail(st, Update.errorString());
            remountFs();
        }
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
        remountFs();
        fail(st, "Upload unvollständig.");
    }
    if(st->failed) {
        char msg[52];
        snprintf(msg, sizeof(msg), "OTA failed: %.38s", st->error);
        logEvent(msg);
        serialPrintf("OTA fehlgeschlagen: %s", st->error);
        request->send(400, "application/json",
                      String("{\"status\":\"error\",\"message\":\"Update fehlgeschlagen: ") + st->error + "\"}");
        return;
    }
    logEvent("OTA ok, restarting");
    s_hotspotAfterRestart = true; // nach dem Neustart Hotspot wieder an (otaBeforeRestart schreibt ins NVS)
    request->send(200, "application/json", "{\"status\":\"ok\"}");
    queueWebCommand(STATE_CHANGE_RESTART, nullptr); // verzögerter Neustart in loop()
}

void setUpOta(AsyncWebServer& server) {
    server.on("/update", HTTP_POST, handleDone, handleUpload);
}
