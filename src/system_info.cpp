// Live-Systemdaten als JSON — Implementierung
#include "system_info.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "ota.h"
#include <WiFi.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <soc/rtc.h> // rtc_clk_cal, rtc_clk_slow_src_get (RTC-Takt)
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include "audio.h" // audioCurrentSound, audioUnderruns (volatile, aus jedem Task lesbar)
#include "clock_sync.h"
#include "crash_info.h"
#include "wifi_controller.h" // wifiMsgDropped
#include "system_utils.h"
#include "speech_store.h" // speechPackBytes (Belegung der Partition „audio“)
#include <esp_partition.h>
#include <esp_ota_ops.h>
#include <esp_image_format.h> // esp_image_get_metadata: Größe von Bootloader und Firmware im Flash
#include <esp_core_dump.h>
#include <nvs.h>
#include <sdkconfig.h>

// Wandelt den Reset-Grund in den von der UI erwarteten Text um
static const char* resetReasonToString(esp_reset_reason_t reason) {
    switch(reason) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_EXT: return "ext";
    case ESP_RST_USB: return "usb"; // Neustart durch den USB-Anschluss (z. B. nach dem Flashen)
    default: return "unknown";
    }
}

// Rundet auf eine Nachkommastelle
static float round1(float value) {
    return roundf(value * 10.0f) / 10.0f;
}

// Berechnet die CPU-Last in Prozent seit dem vorigen Aufruf; -1 wenn nicht messbar
static float measureCpuLoad() {
    // Zählerstände des vorigen Aufrufs (0 = Start, daher beim ersten Mal "seit Start")
    static uint32_t prevIdle = 0;
    static uint32_t prevTotal = 0;

    uint32_t idle = (uint32_t)ulTaskGetIdleRunTimeCounter();
    uint32_t total = (uint32_t)portGET_RUN_TIME_COUNTER_VALUE();

    // Vorzeichenlose Subtraktion bleibt auch beim 32-Bit-Überlauf (~71 min) korrekt
    uint32_t idleDelta = idle - prevIdle;
    uint32_t totalDelta = total - prevTotal;
    prevIdle = idle;
    prevTotal = total;

    if(totalDelta == 0) return -1.0f;
    float load = 100.0f * (1.0f - (float)idleDelta / (float)totalDelta);
    if(load < 0.0f) load = 0.0f;
    if(load > 100.0f) load = 100.0f;
    return round1(load);
}

// --- Zwischenspeicher für Werte, die Treiberaufrufe brauchen (geschrieben in loop(), gelesen vom Webserver) ---
struct ApClient {
    uint32_t ip; // lwIP-Byteorder wie IPAddress(uint32_t); 0 = unbekannt
    int8_t rssi;
};
struct DriverValues {
    int rssi = 0;     // Lampe → Router (dBm), 0 ohne STA-Verbindung
    uint8_t apCount = 0;
    ApClient ap[ESP_WIFI_MAX_CONN_NUM];
    float tempC = 0;
    float rtcHz = 0;  // gemessener RTC-Takt (Hz), 0 = Messung fehlgeschlagen
};
static DriverValues s_cache;
static StaticSemaphore_t s_cacheMutexBuf;
static SemaphoreHandle_t s_cacheMutex = xSemaphoreCreateMutexStatic(&s_cacheMutexBuf);

// Liest die am Hotspot (SoftAP) verbundenen Geräte (IP, RSSI) in v; keine, wenn der AP aus ist.
// Nur aus loop() aufrufen (Treiberaufrufe).
static void readApClients(DriverValues& v) {
    v.apCount = 0;
    wifi_mode_t mode = WIFI_MODE_NULL;
    if(esp_wifi_get_mode(&mode) != ESP_OK) return;
    if(mode != WIFI_MODE_AP && mode != WIFI_MODE_APSTA) return; // ohne AP gibt es keine Stationsliste

    wifi_sta_list_t staList;
    if(esp_wifi_ap_get_sta_list(&staList) != ESP_OK || staList.num <= 0) return;

    // MACs in das Pair-Array kopieren; der DHCP-Server trägt dort die IPs ein
    esp_netif_pair_mac_ip_t pairs[ESP_WIFI_MAX_CONN_NUM];
    int n = staList.num < ESP_WIFI_MAX_CONN_NUM ? staList.num : ESP_WIFI_MAX_CONN_NUM;
    for(int i = 0; i < n; i++) {
        memcpy(pairs[i].mac, staList.sta[i].mac, 6);
        pairs[i].ip.addr = 0;
    }
    esp_netif_t* apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    bool haveIps = apNetif && esp_netif_dhcps_get_clients_by_mac(apNetif, n, pairs) == ESP_OK;

    for(int i = 0; i < n; i++) {
        v.ap[i].ip = haveIps ? pairs[i].ip.addr : 0;
        v.ap[i].rssi = staList.sta[i].rssi;
    }
    v.apCount = n;
}

// Misst den aktuellen RTC-Takt (Quarz oder RC-Oszillator) gegen den 40-MHz-Hauptquarz: 256 Takte,
// ≈ 8 ms beim 32-kHz-Quarz, ≈ 2 ms beim RC-Oszillator; Auflösung ≈ 3 ppm. 0 bei Zeitüberschreitung.
// Nur aus loop() aufrufen (nutzt die Kalibrier-Einheit des Timers, nicht nebenläufig).
static float measureRtcHz() {
    const uint32_t cal = rtc_clk_cal(RTC_CAL_RTC_MUX, 256); // Periode in µs × 2^19
    return cal ? (float)(1000000.0 * (1 << 19) / cal) : 0.0f;
}

// Zeitpunkt (millis) der letzten Abfrage von /get_system_info; aus dem Webserver-Task geschrieben
// (32-Bit-Zugriff, atomar). 0 = noch nie abgefragt.
static volatile unsigned long s_lastRequestMs = 0;
// Solange misst systemInfoLoop() nach der letzten Abfrage weiter (Systemmonitor fragt alle 5 s)
#define SYSTEM_INFO_ACTIVE_MS 15000
// Messabstand, solange der Systemmonitor offen ist
#define SYSTEM_INFO_INTERVAL_MS 2000
// Zeitpunkt (millis) der letzten Messung; 0 = noch keine
static volatile unsigned long s_cacheAtMs = 0;

void systemInfoLoop() {
    // Nur messen, solange jemand den Systemmonitor offen hat (sonst braucht die Werte niemand).
    // Erst den Stempel lesen, dann millis() (siehe checkWifiStop): sonst könnte die Differenz negativ werden.
    const unsigned long lastRequest = s_lastRequestMs;
    if(lastRequest == 0 || millis() - lastRequest >= SYSTEM_INFO_ACTIVE_MS)
        return;
    static unsigned long lastMs = 0;
    // Erste Abfrage nach einer Pause: sofort messen, sonst im festen Abstand
    const bool stale = s_cacheAtMs == 0 || millis() - s_cacheAtMs >= SYSTEM_INFO_ACTIVE_MS;
    if(!stale && !isTimeForAction(&lastMs, SYSTEM_INFO_INTERVAL_MS))
        return;
    lastMs = millis();
    DriverValues v;
    v.rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0; // nur als Client sinnvoll
    readApClients(v);
    v.tempC = temperatureRead();
    v.rtcHz = measureRtcHz();
    xSemaphoreTake(s_cacheMutex, portMAX_DELAY);
    s_cache = v;
    s_cacheAtMs = millis() | 1; // nie 0 (= noch keine Messung)
    xSemaphoreGive(s_cacheMutex);
}

// Schreibt die Hotspot-Geräte aus dem Zwischenspeicher: { ip, rssi, you } (ip leer, wenn unbekannt;
// you = Gerät des Anfragenden). MAC-Adressen werden nicht ausgegeben.
static void fillApClients(JsonArray arr, const DriverValues& v, IPAddress requesterIp) {
    for(uint8_t i = 0; i < v.apCount; i++) {
        JsonObject o = arr.add<JsonObject>();
        uint32_t ipRaw = v.ap[i].ip;
        o["ip"] = ipRaw ? IPAddress(ipRaw).toString() : String("");
        o["rssi"] = v.ap[i].rssi;
        o["you"] = ipRaw != 0 && IPAddress(ipRaw) == requesterIp;
    }
}

// Build-Version aus git (scripts/version.py); fehlt sie (anderer Build-Weg), "unknown"
#ifndef FW_VERSION
#define FW_VERSION "unknown"
#endif

const char* firmwareVersion() {
    return FW_VERSION;
}

const char* resetReasonName() {
    return resetReasonToString(esp_reset_reason());
}

// Ereignistyp (Ev::RESET_*) zum Grund des letzten Neustarts, für das Ereignisprotokoll
Ev resetReasonEvent() {
    switch(esp_reset_reason()) {
    case ESP_RST_POWERON: return Ev::RESET_POWERON;
    case ESP_RST_SW: return Ev::RESET_SOFTWARE;
    case ESP_RST_PANIC: return Ev::RESET_PANIC;
    case ESP_RST_INT_WDT: return Ev::RESET_INT_WDT;
    case ESP_RST_TASK_WDT: return Ev::RESET_TASK_WDT;
    case ESP_RST_WDT: return Ev::RESET_WDT;
    case ESP_RST_BROWNOUT: return Ev::RESET_BROWNOUT;
    case ESP_RST_DEEPSLEEP: return Ev::RESET_DEEPSLEEP;
    case ESP_RST_EXT: return Ev::RESET_EXT;
    case ESP_RST_USB: return Ev::RESET_USB;
    default: return Ev::RESET_UNKNOWN;
    }
}

// --- Speicher: RAM-Arten und Flash-Partitionen ---

// Grenzen der Speicherbereiche aus dem Linker-Skript (sections.ld des Frameworks); nur die Adressen zählen
extern "C" {
extern int _iram_start, _iram_end;          // Programmcode im RAM (IRAM, Interrupt- und Flash-unabhängige Funktionen)
extern int _data_start, _bss_end;           // statische Variablen im RAM (.data, .noinit, .bss)
extern int _rtc_fast_start, _rtc_force_slow_end; // statische Variablen im RTC-RAM (bleiben im Deep Sleep)
extern int _rtc_reserved_start, _rtc_reserved_end; // fest reservierter RTC-Bereich (Systemuhr, Bootloader)
}

// Größe des RTC-RAMs (ESP32-C3: 8 KB RTC-Fast-Memory, der Rest hinter den Variablen gehört dem Heap)
#define RTC_RAM_SIZE 0x2000
// Platz, den der Bootloader belegen darf (vom Anfang des Flashs bis zur Partitionstabelle)
#define BOOTLOADER_AREA_SIZE (CONFIG_PARTITION_TABLE_OFFSET - CONFIG_BOOTLOADER_OFFSET_IN_FLASH)
// Die Partitionstabelle belegt einen Flash-Sektor; jeder Eintrag (plus MD5-Prüfeintrag) hat 32 Byte
#define PARTITION_TABLE_AREA_SIZE 0x1000
#define PARTITION_ENTRY_SIZE 32

// Länge des Programm-Abbilds (Bootloader oder Firmware) ab offset; 0 = kein gültiges Abbild.
// Liest nur die Segment-Köpfe, nicht das ganze Abbild.
static uint32_t imageLength(uint32_t offset, uint32_t size) {
    const esp_partition_pos_t pos = {offset, size};
    esp_image_metadata_t meta = {};
    return esp_image_get_metadata(&pos, &meta) == ESP_OK ? meta.image_len : 0;
}

// Belegte Bytes in "otadata": gültige Einträge (je 32 Byte, einer pro Sektor; ein leerer Sektor beginnt mit 0xFFFFFFFF)
static uint32_t otadataUsed(const esp_partition_t* p) {
    uint32_t used = 0;
    for(uint32_t off = 0; off + 4 <= p->size; off += 0x1000) {
        uint32_t seq = 0xFFFFFFFF;
        if(esp_partition_read(p, off, &seq, sizeof(seq)) == ESP_OK && seq != 0xFFFFFFFF)
            used += 32;
    }
    return used;
}

// Schreibt die Belegung von RAM und Flash als "mem":
//   ram: iram, static (Bytes, fest seit dem Start), rtcUsed/rtcTotal (RTC-RAM-Variablen),
//   flash: [{n: Name, k: Art, off, size, used, cap?, unit?, run?}] in Flash-Reihenfolge, inkl. Bootloader und
//   Partitionstabelle. Art k: boot|ptable|nvs|otadata|app|audio|fs|coredump|data. Für nvs zählen used/cap Einträge
//   (unit "e", je 32 Byte), sonst Bytes. run = Firmware-Platz, von dem die Lampe gerade läuft.
// Was sich bis zum nächsten Neustart nicht ändert (Bootloader, Firmware-Größen), wird einmal ermittelt.
static void fillMemoryJson(JsonObject mem, uint32_t runningAppSize) {
    JsonObject ram = mem["ram"].to<JsonObject>();
    ram["iram"] = (uint32_t)((uintptr_t)&_iram_end - (uintptr_t)&_iram_start);
    ram["static"] = (uint32_t)((uintptr_t)&_bss_end - (uintptr_t)&_data_start);
    ram["rtcUsed"] = (uint32_t)(((uintptr_t)&_rtc_force_slow_end - (uintptr_t)&_rtc_fast_start) +
                                ((uintptr_t)&_rtc_reserved_end - (uintptr_t)&_rtc_reserved_start));
    ram["rtcTotal"] = RTC_RAM_SIZE;

    // Einmalig: Bootloader-Größe, Anzahl Partitionen, Größe der Firmware auf dem anderen Platz
    static bool ready = false;
    static uint32_t bootLen = 0, partCount = 0, otherAppLen = 0;
    static const esp_partition_t* running = nullptr;
    if(!ready) {
        bootLen = imageLength(CONFIG_BOOTLOADER_OFFSET_IN_FLASH, BOOTLOADER_AREA_SIZE);
        running = esp_ota_get_running_partition();
        esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
        for(; it != nullptr; it = esp_partition_next(it)) {
            const esp_partition_t* p = esp_partition_get(it);
            partCount++;
            if(p->type == ESP_PARTITION_TYPE_APP && p != running)
                otherAppLen = imageLength(p->address, p->size); // nur ein zweiter Platz (ota_0/ota_1)
        }
        esp_partition_iterator_release(it);
        ready = true;
    }

    JsonArray flash = mem["flash"].to<JsonArray>();
    JsonObject b = flash.add<JsonObject>();
    b["n"] = "bootloader";
    b["k"] = "boot";
    b["off"] = CONFIG_BOOTLOADER_OFFSET_IN_FLASH;
    b["size"] = BOOTLOADER_AREA_SIZE;
    b["used"] = bootLen;
    JsonObject pt = flash.add<JsonObject>();
    pt["n"] = "partitions";
    pt["k"] = "ptable";
    pt["off"] = CONFIG_PARTITION_TABLE_OFFSET;
    pt["size"] = PARTITION_TABLE_AREA_SIZE;
    pt["used"] = (partCount + 1) * PARTITION_ENTRY_SIZE; // + MD5-Prüfeintrag

    const bool fs = fsAvailable(); // während eines Oberflächen-Updates ausgehängt (ota.cpp)
    // Partitionen kommen in der Reihenfolge der Tabelle (= aufsteigende Adresse)
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for(; it != nullptr; it = esp_partition_next(it)) {
        const esp_partition_t* p = esp_partition_get(it);
        JsonObject o = flash.add<JsonObject>();
        o["n"] = p->label;
        o["off"] = p->address;
        o["size"] = p->size;
        if(p->type == ESP_PARTITION_TYPE_APP) {
            o["k"] = "app";
            const bool run = p == running;
            o["used"] = run ? runningAppSize : otherAppLen;
            if(run) o["run"] = true;
        } else if(p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS) {
            o["k"] = "nvs";
            nvs_stats_t st = {};
            const bool ok = nvs_get_stats(p->label, &st) == ESP_OK;
            o["used"] = ok ? st.used_entries : 0;
            o["cap"] = ok ? st.total_entries : 0; // eine Seite hält NVS immer frei (zum Umkopieren)
            o["unit"] = "e";
        } else if(p->subtype == ESP_PARTITION_SUBTYPE_DATA_OTA) {
            o["k"] = "otadata";
            o["used"] = otadataUsed(p);
        } else if(p->subtype == ESP_PARTITION_SUBTYPE_DATA_COREDUMP) {
            o["k"] = "coredump";
            size_t addr = 0, len = 0;
            o["used"] = esp_core_dump_image_get(&addr, &len) == ESP_OK ? len : 0; // nach dem Auswerten gelöscht
        } else if(p->subtype == ESP_PARTITION_SUBTYPE_DATA_SPIFFS || p->subtype == ESP_PARTITION_SUBTYPE_DATA_LITTLEFS) {
            o["k"] = "fs";
            o["used"] = fs ? LittleFS.usedBytes() : 0;
        } else if(strcmp(p->label, "audio") == 0) {
            o["k"] = "audio";
            o["used"] = speechPackBytes();
        } else {
            o["k"] = "data";
            o["used"] = 0;
        }
    }
    esp_partition_iterator_release(it);
}

String getSystemInfoJson(IPAddress requesterIp) {
    // Ändert sich zur Laufzeit nicht: einmal ermitteln (getSketchSize liest sonst den Flash)
    static bool staticReady = false;
    static uint32_t sketchSize = 0, sketchFree = 0, flashSize = 0;
    static const char* resetReason = "unknown";
    if(!staticReady) {
        sketchSize = ESP.getSketchSize();
        sketchFree = ESP.getFreeSketchSpace();
        flashSize = ESP.getFlashChipSize();
        resetReason = resetReasonToString(esp_reset_reason());
        staticReady = true;
    }

    // Treiberwerte nur aus dem Zwischenspeicher (hier läuft der Webserver-Task, nicht loop()).
    // Die Abfrage weckt die Messung in systemInfoLoop(); war sie lange nicht nötig, ist der Speicher veraltet
    // → "fresh": false, die Oberfläche fragt dann kurz darauf erneut.
    s_lastRequestMs = millis() | 1;
    xSemaphoreTake(s_cacheMutex, portMAX_DELAY);
    const DriverValues v = s_cache;
    const unsigned long cacheAt = s_cacheAtMs;
    xSemaphoreGive(s_cacheMutex);
    const bool fresh = cacheAt != 0 && millis() - cacheAt < SYSTEM_INFO_ACTIVE_MS;

    JsonDocument doc;
    doc["fresh"] = fresh; // false: rssi/apClients/tempC/rtcHz stammen von früher (oder fehlen)
    doc["uptimeMs"] = millis();
    doc["cpuLoad"] = measureCpuLoad();
    doc["cpuMhz"] = getCpuFrequencyMhz(); // aktueller Takt (platformio.ini: board_build.f_cpu)
    doc["heapTotal"] = ESP.getHeapSize();
    doc["heapFree"] = ESP.getFreeHeap();
    doc["heapMinFree"] = ESP.getMinFreeHeap();
    doc["heapMaxAlloc"] = ESP.getMaxAllocHeap();
    const bool fs = fsAvailable(); // während eines Oberflächen-Updates ausgehängt (ota.cpp)
    doc["fsTotal"] = fs ? LittleFS.totalBytes() : 0;
    doc["fsUsed"] = fs ? LittleFS.usedBytes() : 0;
    doc["sketchSize"] = sketchSize;
    doc["sketchFree"] = sketchFree;
    doc["flashSize"] = flashSize;
    doc["rssi"] = v.rssi;
    fillApClients(doc["apClients"].to<JsonArray>(), v, requesterIp);
    doc["tempC"] = round1(v.tempC);
    // RTC-Takt (läuft auch im Deep Sleep): Quelle, Nennfrequenz und gemessene Frequenz (systemInfoLoop)
    doc["rtcSrc"] = rtc_clk_slow_src_get() == SOC_RTC_SLOW_CLK_SRC_XTAL32K ? "xtal" : "rc";
    doc["rtcNomHz"] = rtc_clk_slow_freq_get_hz();
    doc["rtcHz"] = round1(v.rtcHz);
    doc["resetReason"] = resetReason;
    doc["fwVersion"] = FW_VERSION;
    doc["wifiMsgDropped"] = wifiMsgDropped(); // verworfene WLAN-Nachrichten (Queue voll), sollte 0 sein
    doc["audioSound"] = audioCurrentSound();   // Klang, der gerade läuft (0 = keiner)
    doc["audioUnderruns"] = audioUnderruns();  // Unterläufe des Tons seit dem Start, sollte 0 sein
    // Zusammenfassung des letzten Absturzes (Core-Dump, bleibt bis zum nächsten Absturz); fehlt = keiner
    if(lastCrashText()[0] != '\0')
        doc["lastCrash"] = lastCrashText();
    fillClockSyncJson(doc["clock"].to<JsonObject>()); // Systemzeit und Uhr-Abgleiche
    fillMemoryJson(doc["mem"].to<JsonObject>(), sketchSize); // RAM-Arten und Flash-Partitionen

    String out;
    serializeJson(doc, out);
    return out;
}
