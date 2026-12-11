#ifndef CRASH_INFO_H
#define CRASH_INFO_H
// Absturzdiagnose: Nach einem Absturz (Panic, Watchdog) liegt ein Core-Dump in der Flash-Partition
// "coredump". initCrashInfo() fasst ihn beim nächsten Start zusammen (Task, PC, RA, Ursache), schreibt die
// Zusammenfassung ins Ereignisprotokoll und ins NVS (für den Systemmonitor, bis zum nächsten Absturz) und
// löscht den Dump. PC und RA lassen sich am Rechner auflösen:
//   riscv32-esp-elf-addr2line -pfiaC -e .pio/build/esp32c3/firmware.elf <PC> <RA>

#include <Arduino.h>

// In setup() nach eventLogBoot() aufrufen
void initCrashInfo();

// Zusammenfassung des letzten Absturzes ("" = keiner bekannt)
const char* lastCrashText();

#endif // CRASH_INFO_H
