// Absturzdiagnose — Implementierung (siehe crash_info.h)
#include "crash_info.h"
#include <esp_core_dump.h>
#include "debug_utils.h"
#include "event_log.h"
#include "store.h"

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
            // mcause ist nur bei einer CPU-Ausnahme ein gültiger Code (< 32); bei einem Watchdog-Abbruch steht dort
            // kein Fehlercode → weglassen. Den Neustart-Grund nicht dazuschreiben: Der Dump wird oft erst bei einem
            // späteren Start gelesen (z. B. nach dem Flashen), dessen Grund mit dem Absturz nichts zu tun hat.
            char text[CRASH_TEXT_LEN];
            int n = snprintf(text, sizeof(text), "task %.15s pc 0x%08lx ra 0x%08lx", summary->exc_task,
                             (unsigned long)summary->exc_pc, (unsigned long)summary->ex_info.ra);
            if(summary->ex_info.mcause < 32 && n > 0 && (size_t)n < sizeof(text))
                snprintf(text + n, sizeof(text) - n, " cause %lu", (unsigned long)summary->ex_info.mcause);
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
