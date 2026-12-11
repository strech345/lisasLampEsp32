// Ansage-Paket in der Flash-Partition „audio“ — Implementierung (siehe speech_store.h)
// Hochladen: Der Kopf (16 Byte, „LLA1“) wird erst ganz am Ende geschrieben, wenn Länge und CRC stimmen und das ganze
// Paket geprüft ist. Bricht der Upload ab, bleibt der Kopf gelöscht → kein (halb) gültiges Paket. Jeder 4-KB-Sektor
// wird erst gelöscht, wenn das erste Byte für ihn ankommt; ein zu großes Paket wird abgelehnt, bevor etwas gelöscht
// ist (das alte bleibt). Im RAM liegt nie mehr als das aktuelle Stück der HTTP-Verbindung.
#include "speech_store.h"
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <time.h>
#include "audio.h"
#include "auth.h"           // requestAuthorized
#include "captive_portal.h" // originMatchesHost
#include "debug_utils.h"
#include "speech_ids.h"
#include "speech_pack.h"
#include "speech_plan.h"
#include <esp_random.h>
#include "wifi_controller.h" // noteWebActivity

#define SPEECH_PARTITION_LABEL "audio"
#define SPEECH_PARTITION_SUBTYPE ((esp_partition_subtype_t)0x40)
#define SPEECH_SECTOR 4096
#define SPEECH_UPLOAD_STALE_MS 10000 // ohne neues Stück so lange → Upload gilt als abgebrochen

static const esp_partition_t* s_part = nullptr;
static StaticSemaphore_t s_mutexBuf;
static SemaphoreHandle_t s_mutex = xSemaphoreCreateMutexStatic(&s_mutexBuf);
static bool s_valid = false;                       // gültiges Paket vorhanden (unter s_mutex)
static SpeechHeader s_header = {};                 // dessen Kopf (unter s_mutex)
static SpeechPackResult s_result = SPEECH_EMPTY;   // Ergebnis der letzten Prüfung (unter s_mutex)
static volatile bool s_uploading = false;
static volatile uint32_t s_lastChunkMs = 0;

// Lese-Funktion für speech_pack: Offsets ab Partitionsanfang (= Paketanfang)
static bool readPart(void*, uint32_t offset, void* buf, size_t len) {
    return s_part != nullptr && esp_partition_read(s_part, offset, buf, len) == ESP_OK;
}

// Paket prüfen und das Ergebnis merken
static SpeechPackResult validateNow() {
    SpeechHeader h = {};
    const SpeechPackResult r = s_part ? speechValidate(readPart, nullptr, s_part->size, h) : SPEECH_READ_ERROR;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_valid = r == SPEECH_OK;
    s_header = h;
    s_result = r;
    xSemaphoreGive(s_mutex);
    return r;
}

void initSpeechStore() {
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SPEECH_PARTITION_SUBTYPE, SPEECH_PARTITION_LABEL);
    if(s_part == nullptr) {
        serialPrint("Ansagen: keine Partition 'audio'");
        return;
    }
    const SpeechPackResult r = validateNow();
    if(r == SPEECH_OK)
        serialPrintf("Ansagen: Paket ok, %u Eintraege, %u Byte", (unsigned)s_header.count, (unsigned)s_header.total);
    else
        serialPrintf("Ansagen: %s", speechPackErrorText(r));
}

bool speechUploadRunning() {
    return s_uploading && millis() - s_lastChunkMs < SPEECH_UPLOAD_STALE_MS;
}

bool speechPackValid() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool v = s_valid;
    xSemaphoreGive(s_mutex);
    return v;
}

uint32_t speechPackBytes() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const uint32_t n = s_valid ? s_header.total : 0;
    xSemaphoreGive(s_mutex);
    return speechUploadRunning() ? 0 : n;
}

String speechStatusJson() {
    JsonDocument doc;
    doc["total"] = s_part ? s_part->size : 0;
    JsonArray known = doc["known"].to<JsonArray>();
    for(const SpeechIdInfo& info : SPEECH_IDS) {
        JsonObject k = known.add<JsonObject>();
        k["id"] = info.id;
        k["parts"] = info.parts;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool valid = s_valid;
    const SpeechHeader h = s_header;
    const SpeechPackResult r = s_result;
    xSemaphoreGive(s_mutex);
    const bool busy = speechUploadRunning();
    doc["busy"] = busy;
    doc["valid"] = valid && !busy;
    doc["error"] = busy ? "Hochladen läuft" : speechPackErrorText(r);
    doc["used"] = valid && !busy ? h.total : 0;
    JsonArray ids = doc["ids"].to<JsonArray>();
    if(valid && !busy) {
        // Verzeichnis stückweise lesen; Varianten einer Kennung stehen zusammen (sortiert)
        JsonObject cur;
        char curId[17] = "";
        uint16_t n = 0;
        for(uint16_t i = 0; i < h.count; i++) {
            SpeechEntry e;
            if(!speechReadEntry(readPart, nullptr, i, e))
                break;
            if(speechIdParts(e.id) == 0)
                continue; // entfernte Kennung (z. B. „morgen“): nicht anzeigen
            if(strcmp(e.id, curId) != 0) {
                cur = ids.add<JsonObject>();
                cur["id"] = e.id;
                cur["parts"] = e.parts;
                cur["clips"].to<JsonArray>();
                memcpy(curId, e.id, sizeof(curId));
                n = 0;
            }
            JsonObject c = cur["clips"].as<JsonArray>().add<JsonObject>();
            c["n"] = ++n;
            c["ms"] = e.durationMs;
            c["bytes"] = e.length;
        }
    }
    String out;
    serializeJson(doc, out);
    return out;
}

uint16_t speechVariantCount(const char* id) {
    if(!speechPackValid() || speechUploadRunning())
        return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const SpeechHeader h = s_header;
    xSemaphoreGive(s_mutex);
    uint16_t first = 0;
    return speechFindVariants(readPart, nullptr, h, id, first);
}

// Aktuelle Uhrzeit für die Ansage (known = false, solange die Uhr nicht gestellt ist)
static SpeechTime nowForSpeech() {
    SpeechTime st = {false, 0, 0, 0};
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if(t.tm_year + 1900 >= 2020)
        st = {true, (uint8_t)t.tm_hour, (uint8_t)t.tm_min, speechWeekdayFromTm(t.tm_wday)};
    return st;
}

// Spielt die Bausteine: je Kennung EINE Variante (forceId → Variante forceN, sonst zufällig; alle Uhrzeit-Teile
// einer Ansage aus derselben Stimme). Fehlende Kennungen werden übersprungen und geloggt.
static bool sayParts(const SpeechPart* parts, uint8_t n, const char* forceId, uint16_t forceN, String& err) {
    if(!speechPackValid() || speechUploadRunning()) {
        err = "Kein gültiges Ansage-Paket.";
        return false;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const SpeechHeader h = s_header;
    xSemaphoreGive(s_mutex);
    // gewählte Variante je Kennung (höchstens so viele verschiedene wie Bausteine)
    struct Choice {
        const char* id;
        bool found;
        SpeechEntry e;
    } chosen[SPEECH_PLAN_MAX];
    uint8_t nChosen = 0;
    AudioClipRange ranges[AUDIO_CLIP_MAX];
    uint8_t k = 0;
    for(uint8_t i = 0; i < n && k < AUDIO_CLIP_MAX; i++) {
        Choice* c = nullptr;
        for(uint8_t j = 0; j < nChosen; j++)
            if(strcmp(chosen[j].id, parts[i].id) == 0)
                c = &chosen[j];
        if(c == nullptr && nChosen < SPEECH_PLAN_MAX) {
            c = &chosen[nChosen++];
            c->id = parts[i].id;
            uint16_t first = 0;
            const uint16_t count = speechFindVariants(readPart, nullptr, h, c->id, first);
            uint16_t pick = 0; // 0-basiert
            if(forceId != nullptr && strcmp(forceId, c->id) == 0)
                pick = forceN >= 1 && forceN <= count ? forceN - 1 : count; // ungültig → nicht gefunden
            else if(count > 0)
                pick = (uint16_t)(esp_random() % count); // nichts merken: dieselbe zweimal hintereinander ist ok
            c->found = count > 0 && pick < count && speechReadEntry(readPart, nullptr, first + pick, c->e);
            if(!c->found)
                serialPrintf("Ansagen: '%s' fehlt im Paket, uebersprungen", c->id);
            else if(count > 1)
                serialPrintf("Ansagen: %s Variante %u von %u", c->id, (unsigned)(pick + 1), (unsigned)count);
        }
        if(c == nullptr || !c->found)
            continue;
        uint32_t off, len;
        if(c->e.parts == 1) {
            off = c->e.offset;
            len = c->e.length;
        } else if(!speechPartRange(readPart, nullptr, c->e, parts[i].part, off, len)) {
            continue;
        }
        ranges[k++] = {off, len, c->e.volumeQ12};
    }
    if(k == 0) {
        err = "Keine passende Ansage im Paket.";
        return false;
    }
    if(!audioPlayClips(ranges, k)) {
        err = "Lautsprecher nicht bereit (RDS an oder schon eine Ansage).";
        return false;
    }
    serialPrintf("Ansagen: spiele %u Bausteine", (unsigned)k);
    return true;
}

bool speechSay(SpeechEvent ev, String& err, bool getupWithTime) {
    // Aufsteh-Stufe ohne eigene Clips → nächstniedrigere Stufe mit Clips (Stufe 1 bleibt, fehlt sie: übersprungen)
    for(uint8_t level = ev == SPEECH_EVENT_ALARM_GETUP3 ? 3 : ev == SPEECH_EVENT_ALARM_GETUP2 ? 2 : 0; level > 1;
        level--) {
        if(speechVariantCount(speechGetupId(level)) > 0)
            break;
        ev = speechGetupEvent(level - 1);
    }
    SpeechPart parts[SPEECH_PLAN_MAX];
    SpeechTime now = nowForSpeech();
    const bool getup = ev == SPEECH_EVENT_ALARM_GETUP || ev == SPEECH_EVENT_ALARM_GETUP2 || ev == SPEECH_EVENT_ALARM_GETUP3;
    if(getup && !getupWithTime)
        now.known = false; // Aufstehen ohne „Es ist …“
    const uint8_t n = speechPlanFor(ev, now, parts, SPEECH_PLAN_MAX);
    if(n == 0) {
        err = "Uhrzeit noch unbekannt.";
        return false;
    }
    return sayParts(parts, n, nullptr, 0, err);
}

bool speechSayParts(const SpeechPart* parts, uint8_t n, String& err) {
    return sayParts(parts, n, nullptr, 0, err);
}

bool speechPlay(const char* id, uint16_t n, String& err) {
    SpeechPart parts[SPEECH_PLAN_MAX];
    uint8_t np = 0;
    if(speechIdParts(id) == SPEECH_TIME_PARTS) {
        np = speechPlanFor(SPEECH_EVENT_TIME, nowForSpeech(), parts, SPEECH_PLAN_MAX);
        if(np == 0) {
            err = "Uhrzeit noch unbekannt.";
            return false;
        }
    } else {
        parts[np++] = {id, 0};
    }
    return sayParts(parts, np, id, n, err);
}

// --- Hochladen ---

// Zustand eines Uploads (in request->_tempObject, die Bibliothek gibt ihn mit free() frei)
struct SpeechUpload {
    bool owner;          // dieser Request schreibt gerade (nicht abgelehnt)
    bool failed;
    int code;            // HTTP-Code bei Fehler
    char error[80];
    uint8_t head[SPEECH_HEADER_SIZE]; // Kopf: erst am Ende schreiben
    uint32_t total;      // angekündigte Länge (Content-Length)
    uint32_t received;
    uint32_t crc;        // CRC über alles nach dem Kopf
    uint32_t erasedTo;   // bis hierhin gelöschte Sektoren
};

// Upload als gescheitert markieren (Antwort kommt in onDone)
static void failUpload(SpeechUpload* u, int code, const char* msg) {
    u->failed = true;
    u->code = code;
    strlcpy(u->error, msg, sizeof(u->error));
}

// Body-Stück (async_tcp-Task)
static void onBody(AsyncWebServerRequest* request, uint8_t* data, size_t len, size_t index, size_t total) {
    if(index == 0) {
        SpeechUpload* u = (SpeechUpload*)calloc(1, sizeof(SpeechUpload));
        request->_tempObject = u;
        if(u == nullptr)
            return;
        if(!requestAuthorized(request)) {
            failUpload(u, 401, "Hochladen nur angemeldet möglich.");
            return;
        }
        if(!originMatchesHost(request)) {
            failUpload(u, 403, "Origin passt nicht zum Host.");
            return;
        }
        if(s_part == nullptr) {
            failUpload(u, 500, "Keine Partition 'audio'.");
            return;
        }
        if(total > s_part->size) { // vor dem Löschen: das alte Paket bleibt
            char msg[80];
            snprintf(msg, sizeof(msg), "Paket zu groß: %u KB, Platz %u KB.", (unsigned)(total / 1024),
                     (unsigned)(s_part->size / 1024));
            failUpload(u, 413, msg);
            return;
        }
        if(total < SPEECH_HEADER_SIZE) {
            failUpload(u, 400, "Keine Ansage-Datei.");
            return;
        }
        if(speechUploadRunning()) {
            failUpload(u, 409, "Es läuft schon ein Hochladen.");
            return;
        }
        s_uploading = true;
        s_lastChunkMs = millis();
        audioStop(0); // Flash löschen blockiert den Cache → der Ton hätte Aussetzer
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_valid = false; // ab jetzt wird das alte Paket überschrieben
        s_result = SPEECH_EMPTY;
        xSemaphoreGive(s_mutex);
        u->owner = true;
        u->total = total;
        noteWebActivity();
        serialPrintf("Ansagen: Hochladen %u Byte", (unsigned)total);
    }
    SpeechUpload* u = (SpeechUpload*)request->_tempObject;
    if(u == nullptr || !u->owner || u->failed)
        return;
    s_lastChunkMs = millis();
    if(index != u->received || u->received + len > u->total || u->received + len > s_part->size) {
        failUpload(u, 413, "Mehr Daten als angekündigt.");
        return;
    }
    // Sektoren löschen, bevor das erste Byte hineinkommt
    const uint32_t end = u->received + len;
    while(u->erasedTo < end) {
        if(esp_partition_erase_range(s_part, u->erasedTo, SPEECH_SECTOR) != ESP_OK) {
            failUpload(u, 500, "Flash löschen fehlgeschlagen.");
            return;
        }
        u->erasedTo += SPEECH_SECTOR;
    }
    // Kopf merken, Rest schreiben und in die CRC nehmen
    size_t skip = 0;
    if(u->received < SPEECH_HEADER_SIZE) {
        skip = SPEECH_HEADER_SIZE - u->received < len ? SPEECH_HEADER_SIZE - u->received : len;
        memcpy(u->head + u->received, data, skip);
    }
    if(len > skip) {
        if(esp_partition_write(s_part, u->received + skip, data + skip, len - skip) != ESP_OK) {
            failUpload(u, 500, "Flash schreiben fehlgeschlagen.");
            return;
        }
        u->crc = speechCrc32(u->crc, data + skip, len - skip);
    }
    u->received = end;
    if(index % (32 * 1024) < len)
        noteWebActivity(); // Hotspot-Laufzeit nicht ablaufen lassen
}

// Upload fertig (oder abgelehnt): Kopf prüfen und schreiben, ganzes Paket prüfen, antworten
static void onDone(AsyncWebServerRequest* request) {
    SpeechUpload* u = (SpeechUpload*)request->_tempObject;
    if(u == nullptr) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Keine Datei empfangen.\"}");
        return;
    }
    if(!u->failed && u->owner) {
        SpeechHeader h;
        if(u->received != u->total)
            failUpload(u, 400, "Upload unvollständig.");
        else if(speechParseHeader(u->head, s_part->size, h) != SPEECH_OK || h.total != u->received)
            failUpload(u, 400, "Kopf ungültig oder Größe passt nicht.");
        else if(h.crc != u->crc)
            failUpload(u, 400, "Prüfsumme falsch.");
        else if(esp_partition_write(s_part, 0, u->head, SPEECH_HEADER_SIZE) != ESP_OK)
            failUpload(u, 500, "Flash schreiben fehlgeschlagen.");
        else {
            const SpeechPackResult r = validateNow();
            if(r != SPEECH_OK) {
                esp_partition_erase_range(s_part, 0, SPEECH_SECTOR); // Kopf weg: kein halb gültiges Paket
                validateNow();
                failUpload(u, 400, speechPackErrorText(r));
            }
        }
    }
    if(u->owner)
        s_uploading = false;
    if(u->failed) {
        serialPrintf("Ansagen: Hochladen abgelehnt: %s", u->error);
        request->send(u->code, "application/json",
                      String("{\"status\":\"error\",\"message\":\"") + u->error + "\"}");
        return;
    }
    serialPrintf("Ansagen: Paket ok, %u Eintraege, %u Byte", (unsigned)s_header.count, (unsigned)u->received);
    request->send(200, "application/json", speechStatusJson());
}

void setUpSpeechUpload(AsyncWebServer& server) {
    server.on("/upload_speech_pack", HTTP_POST, onDone, nullptr, onBody);
}
