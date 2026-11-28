// Update über die Weboberfläche (OTA) — Implementierung (siehe ota.h)
// Der Upload läuft im async_tcp-Task und schreibt Stück für Stück mit Update.write() in die freie
// App-Partition bzw. die Dateisystem-Partition. loop() wird nur für den Neustart beauftragt.
// Normalfall ist das Update-Paket (scripts/make_update.py): Kopf + firmware.bin + littlefs.bin in einem
// Upload, beide Teile per MD5 geprüft. Einzelne Teile (?target=firmware|fs) gibt es nur noch zum Debuggen.
// Rückfall: Eine neue Firmware startet im Probelauf (ESP_OTA_IMG_PENDING_VERIFY) und wird erst nach einer
// stabilen Phase bestätigt. Startet sie vorher neu (Absturz, Watchdog), nimmt der Bootloader die alte Version.
// Merker über den Neustart hinweg liegen im NVS, nicht im RTC_NOINIT-Speicher: Alte und neue Firmware
// belegen den RTC-Speicher unterschiedlich (die IDF lädt dort beim Start sogar initialisierte Daten hin) —
// ein RTC-Merker der einen Version wäre für die andere verloren oder Datenmüll.
#include "audio.h"
#include "ota.h"
#include "auth.h"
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

// Kopf des Update-Pakets (96 Bytes, Little Endian), dahinter firmware.bin und littlefs.bin.
// Muss zu scripts/make_update.py passen.
#define OTA_PACKAGE_MAGIC "LLU1"
struct __attribute__((packed)) PackageHeader {
    char magic[4];      // "LLU1"
    uint32_t fwSize;    // Länge von firmware.bin
    uint32_t fsSize;    // Länge von littlefs.bin
    char fwMd5[32];     // MD5 als Hex (ohne Nullbyte)
    char fsMd5[32];
    char version[20];   // Build-Version (git describe), mit Nullbytes aufgefüllt
};
static_assert(sizeof(PackageHeader) == 96, "Paketkopf muss 96 Bytes haben");

// Abschnitt beim Lesen eines Pakets
enum PackagePhase : uint8_t { PHASE_HEADER, PHASE_FW, PHASE_FS, PHASE_DONE };

// Zustand eines Uploads (in request->_tempObject, die Bibliothek gibt ihn mit free() frei)
struct OtaState {
    bool owner;      // dieser Request schreibt gerade (nur einer gleichzeitig)
    bool failed;
    bool package;    // Update-Paket (sonst einzelner Teil zum Debuggen)
    PackagePhase phase;
    uint8_t headerLen;        // bisher empfangene Bytes des Kopfs
    uint32_t partDone;        // geschriebene Bytes des aktuellen Teils
    PackageHeader header;
    char error[80];
    Ev errorEv;      // Ereignistyp des Fehlers (OTA_FAIL_*), wird in handleDone protokolliert
};

static volatile bool s_busy = false; // ein Update läuft
static volatile unsigned long s_lastChunkMs = 0; // letztes empfangenes Stück (abgebrochene Uploads erkennen)
#define OTA_STALE_MS 20000 // so lange ohne neues Stück → Upload gilt als abgebrochen
// Dateisystem während eines Oberflächen-Updates ausgehängt (seine Partition wird gerade überschrieben).
// LittleFS benutzt nur der async_tcp-Task (Datei-Routen, Systemmonitor) — derselbe Task wie der Upload,
// daher kein gleichzeitiger Zugriff beim Aus- und Einhängen.
static volatile bool s_fsUnmounted = false;
// Paket: Firmware fertig geschrieben und schon als Boot-Partition eingetragen, Dateisystem steht noch aus.
// Global (nicht im Request-Zustand), damit auch ein neuer Upload nach einem abgerissenen das zurücknimmt.
static volatile bool s_bootSwitched = false;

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
        logEventf(Ev::OTA_TRIAL, "OTA: neue Firmware im Probelauf");
        serialPrint("OTA: neue Firmware im Probelauf, Bestätigung nach 60 s");
    } else if(verifyFlag) {
        // Die vorige (neue) Firmware war im Probelauf und ist abgestürzt → Bootloader hat diese alte gewählt
        setNvsFlag("verify", false);
        s_startHotspot = true; // wer gerade über den Hotspot aktualisiert hat, soll gleich wieder dran
        logEventf(Ev::OTA_ROLLED_BACK, "OTA: zurückgerollt");
        serialPrint("OTA: neue Firmware abgestürzt, alte Version läuft wieder");
    }
}

void otaConfirmIfPending() {
    if(!s_pendingVerify)
        return;
    s_pendingVerify = false;
    esp_ota_mark_app_valid_cancel_rollback();
    setNvsFlag("verify", false);
    logEventf(Ev::OTA_CONFIRMED, "OTA: Firmware bestätigt");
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

// Merkt einen Fehler im Zustand des Requests (erste Meldung gewinnt): ev = Ereignistyp fürs Protokoll,
// msg = Text für die HTTP-Antwort und das serielle Log
static void fail(OtaState* st, Ev ev, const char* msg) {
    if(!st->failed) {
        st->failed = true;
        st->errorEv = ev;
        strlcpy(st->error, msg, sizeof(st->error));
    }
}

// Räumt nach einem gescheiterten oder abgebrochenen Upload auf: Update abbrechen, eine im Paket schon
// geschriebene Firmware wieder abwählen (die laufende bleibt Boot-Partition), Dateisystem einhängen
static void cleanUp() {
    if(Update.isRunning())
        Update.abort();
    if(s_bootSwitched) {
        esp_ota_set_boot_partition(esp_ota_get_running_partition());
        s_bootSwitched = false;
    }
    s_busy = false;
    remountFs(); // Partition evtl. halb beschrieben — einhängen klappt dann nicht, die Lampe läuft trotzdem
}

// Startet einen Teil des Pakets mit bekannter Größe und erwarteter MD5 (Update.end() prüft sie)
static bool beginPackagePart(OtaState* st, bool fs) {
    if(fs) {
        LittleFS.end(); // nicht eingehängt lassen, während die Partition überschrieben wird
        s_fsUnmounted = true;
    }
    if(!Update.begin(fs ? st->header.fsSize : st->header.fwSize, fs ? U_SPIFFS : U_FLASH)) {
        fail(st, Ev::OTA_FAIL_WRITE, Update.errorString());
        return false;
    }
    char md5[33];
    memcpy(md5, fs ? st->header.fsMd5 : st->header.fwMd5, 32);
    md5[32] = '\0';
    if(!Update.setMD5(md5)) {
        fail(st, Ev::OTA_FAIL_CHECKSUM, "Paket: Prüfsumme ungültig.");
        return false;
    }
    st->partDone = 0;
    return true;
}

// Verarbeitet ein Stück des Update-Pakets: erst den Kopf sammeln, dann Firmware, dann Dateisystem
// schreiben. Ein Stück kann über die Grenze zweier Abschnitte reichen, daher die Schleife.
static void writePackage(OtaState* st, uint8_t* data, size_t len) {
    while(len > 0 && !st->failed) {
        if(st->phase == PHASE_HEADER) {
            size_t n = min(len, sizeof(PackageHeader) - st->headerLen);
            memcpy((uint8_t*)&st->header + st->headerLen, data, n);
            st->headerLen += n;
            data += n;
            len -= n;
            if(st->headerLen < sizeof(PackageHeader))
                return;
            if(memcmp(st->header.magic, OTA_PACKAGE_MAGIC, 4) != 0) {
                fail(st, Ev::OTA_FAIL_NO_PACKAGE, "Kein Update-Paket (lisas-lamp-update.bin).");
                return;
            }
            if(st->header.fwSize == 0 || st->header.fsSize == 0) {
                fail(st, Ev::OTA_FAIL_INCOMPLETE, "Paket unvollständig (Teil fehlt).");
                return;
            }
            st->header.version[sizeof(st->header.version) - 1] = '\0';
            logEventf(Ev::OTA_PACKAGE, "OTA package %.19s", st->header.version); // Version nur seriell
            if(!beginPackagePart(st, false))
                return;
            st->phase = PHASE_FW;
        } else if(st->phase == PHASE_FW || st->phase == PHASE_FS) {
            uint32_t size = st->phase == PHASE_FW ? st->header.fwSize : st->header.fsSize;
            size_t n = min(len, (size_t)(size - st->partDone));
            if(Update.write(data, n) != n) {
                fail(st, Ev::OTA_FAIL_WRITE, Update.errorString());
                return;
            }
            st->partDone += n;
            data += n;
            len -= n;
            if(st->partDone < size)
                continue;
            if(!Update.end()) { // prüft Größe und MD5; bei der Firmware auch das Image, dann Boot-Partition
                fail(st, Ev::OTA_FAIL_VERIFY, Update.errorString());
                return;
            }
            if(st->phase == PHASE_FW) {
                s_bootSwitched = true;
                if(!beginPackagePart(st, true))
                    return;
                st->phase = PHASE_FS;
            } else {
                st->phase = PHASE_DONE;
                s_bootSwitched = false; // beide Teile fertig → neue Firmware bleibt Boot-Partition
            }
        } else {
            fail(st, Ev::OTA_FAIL_TOO_LONG, "Paket länger als angegeben.");
            return;
        }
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
        // Nur über den eigenen Hotspot oder angemeldet im Heimnetz, und nur von der eigenen Seite
        if(!requestAuthorized(request)) {
            fail(st, Ev::OTA_FAIL_HOTSPOT_ONLY, "Update nur angemeldet möglich.");
            return;
        }
        if(!originMatchesHost(request)) {
            fail(st, Ev::OTA_FAIL_ORIGIN, "Origin passt nicht zum Host.");
            return;
        }
        if(s_busy && millis() - s_lastChunkMs < OTA_STALE_MS) {
            fail(st, Ev::OTA_FAIL_BUSY, "Es läuft schon ein Update.");
            return;
        }
        cleanUp(); // ggf. Rest eines abgerissenen Uploads (Verbindung weg, handleDone nie aufgerufen)
        audioStop(0); // Flash-Schreiben blockiert den Cache → der Ton hätte Aussetzer
        // Ohne target: Update-Paket (Normalfall, Weboberfläche). target=firmware|fs: einzelner Teil (Debuggen)
        String target = request->hasParam("target") ? request->getParam("target")->value() : String();
        bool fs = target == "fs";
        if(target.isEmpty()) {
            st->package = true;
            st->phase = PHASE_HEADER;
        } else if(!fs && target != "firmware") {
            fail(st, Ev::OTA_FAIL_UNKNOWN_TARGET, "Unbekanntes Update-Ziel.");
            return;
        } else {
            // Dateisystem-Image darf keine Firmware sein (Firmware beginnt mit 0xE9; die App-Partition prüft das selbst)
            if(fs && len > 0 && data[0] == 0xE9) {
                fail(st, Ev::OTA_FAIL_WRONG_IMAGE, "Das ist eine Firmware-Datei, kein Dateisystem-Image.");
                return;
            }
            if(fs) {
                LittleFS.end(); // nicht eingehängt lassen, während die Partition überschrieben wird
                s_fsUnmounted = true;
            }
            if(!Update.begin(UPDATE_SIZE_UNKNOWN, fs ? U_SPIFFS : U_FLASH)) {
                fail(st, Ev::OTA_FAIL_WRITE, Update.errorString());
                remountFs();
                return;
            }
        }
        s_busy = true;
        s_lastChunkMs = millis();
        st->owner = true;
        noteWebActivity();
        const char* kind = st->package ? "pkg" : (fs ? "fs" : "fw");
        logEventf(st->package ? Ev::OTA_START_PKG : (fs ? Ev::OTA_START_FS : Ev::OTA_START_FW), "OTA start: %s %.30s",
                  kind, filename.c_str()); // Dateiname nur seriell
    }
    OtaState* st = (OtaState*)request->_tempObject;
    if(st == nullptr || !st->owner || st->failed)
        return;
    s_lastChunkMs = millis();
    if(st->package) {
        writePackage(st, data, len);
        if(!st->failed && final && st->phase != PHASE_DONE)
            fail(st, Ev::OTA_FAIL_INCOMPLETE, "Paket unvollständig.");
    } else if(len > 0 && Update.write(data, len) != len) {
        fail(st, Ev::OTA_FAIL_WRITE, Update.errorString());
    } else if(final && !Update.end(true)) {
        fail(st, Ev::OTA_FAIL_WRITE, Update.errorString());
    }
    if(st->failed) {
        cleanUp();
        return;
    }
    if(index % (64 * 1024) < len)
        noteWebActivity(); // langer Upload: Hotspot-Laufzeit nicht ablaufen lassen
    if(final)
        s_busy = false;
}

// Upload fertig (oder abgelehnt): Antwort senden, bei Erfolg Neustart beauftragen
static void handleDone(AsyncWebServerRequest* request) {
    OtaState* st = (OtaState*)request->_tempObject;
    if(st == nullptr) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Keine Datei empfangen.\"}");
        return;
    }
    if(st->owner && s_busy) { // Verbindung vor dem letzten Stück abgerissen
        cleanUp();
        fail(st, Ev::OTA_FAIL_UPLOAD_INCOMPLETE, "Upload unvollständig.");
    }
    if(st->failed) {
        logEvent(st->errorEv); // Text nur seriell und in der HTTP-Antwort
        serialPrintf("OTA fehlgeschlagen: %s", st->error);
        request->send(400, "application/json",
                      String("{\"status\":\"error\",\"message\":\"Update fehlgeschlagen: ") + st->error + "\"}");
        return;
    }
    logEventf(Ev::OTA_OK_RESTART, "OTA ok, restarting");
    s_hotspotAfterRestart = true; // nach dem Neustart Hotspot wieder an (otaBeforeRestart schreibt ins NVS)
    request->send(200, "application/json", "{\"status\":\"ok\"}");
    queueWebCommand(STATE_CHANGE_RESTART, nullptr); // verzögerter Neustart in loop()
}

void setUpOta(AsyncWebServer& server) {
    server.on("/update", HTTP_POST, handleDone, handleUpload);
}
