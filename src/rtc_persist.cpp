// Zentrale Gültigkeit der RTC_NOINIT-Daten — Implementierung
// Kennung = erste 4 Byte der Image-SHA256 der laufenden Firmware, im RTC-Speicher abgelegt.
#include "rtc_persist.h"
#include <string.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_app_desc.h>

RTC_NOINIT_ATTR static uint32_t s_fwId; // Kennung der Firmware, die zuletzt lief
static bool s_valid = false;            // RTC-Daten dieser Firmware vorhanden
static bool s_fwChanged = false;        // Firmware wurde seit dem letzten Start gewechselt

// Vergleicht die gespeicherte Kennung mit der laufenden Firmware und merkt das Ergebnis
void rtcPersistInit() {
    uint32_t id = 0;
    memcpy(&id, esp_app_get_description()->app_elf_sha256, sizeof(id));
    const bool powerOn = esp_reset_reason() == ESP_RST_POWERON; // nach dem Einschalten ist der Speicher zufällig
    s_valid = !powerOn && s_fwId == id;
    s_fwChanged = !powerOn && s_fwId != id;
    s_fwId = id;
}

bool rtcDataValid() {
    return s_valid;
}

bool rtcFirmwareChanged() {
    return s_fwChanged;
}

void rtcPersistInvalidate() {
    s_fwId = 0; // passt zu keiner Firmware → beim nächsten Start ungültig
    s_valid = false;
}
