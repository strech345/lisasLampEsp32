// Absturzdiagnose — Implementierung (siehe crash_info.h)
#include "crash_info.h"
#include <esp_core_dump.h>
#include "debug_utils.h"
#include "event_log.h"
#include "store.h"
#include "system_info.h"

#define CRASH_TEXT_LEN 96
static char s_lastCrash[CRASH_TEXT_LEN] = "";

const char* lastCrashText() {
    return s_lastCrash;
}

void initCrashInfo() {
    // Liegt ein (gültiger) Core-Dump vom letzten Absturz in der Flash-Partition?
    if(esp_core_dump_image_check() == ESP_OK) {
        esp_core_dump_summary_t* summary = (esp_core_dump_summary_t*)malloc(sizeof(esp_core_dump_summary_t));
        if(summary != nullptr && esp_core_dump_get_summary(summary) == ESP_OK) {
            // Zeitpunkt unbekannt (Uhr steht beim Start evtl. noch nicht) → Neustart-Grund dazuschreiben
            char text[CRASH_TEXT_LEN];
            snprintf(text, sizeof(text), "%s: task %.15s pc 0x%08lx ra 0x%08lx cause %lu", resetReasonName(),
                     summary->exc_task, (unsigned long)summary->exc_pc, (unsigned long)summary->ex_info.ra,
                     (unsigned long)summary->ex_info.mcause);
            saveCrashText(text); // NVS-Schreiben nur nach einem Absturz
            serialPrint(String("Absturz (Core-Dump): ") + text);
            char ev[52];
            snprintf(ev, sizeof(ev), "Crash: %.15s pc %08lx", summary->exc_task, (unsigned long)summary->exc_pc);
            logEvent(ev);
        }
        free(summary);
        esp_core_dump_image_erase(); // nur einmal melden; die Zusammenfassung steht im NVS
    }
    loadCrashText(s_lastCrash, sizeof(s_lastCrash));
}
