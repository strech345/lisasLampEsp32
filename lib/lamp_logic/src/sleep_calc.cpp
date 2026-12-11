// Reine Rechenlogik für die Deep-Sleep-Dauer — Implementierung (siehe sleep_calc.h)
#include "sleep_calc.h"

// Drift des RTC-Takts über eine Dauer (z. B. 5 h bei 15000 ppm → 4,5 min)
static uint32_t driftMs(uint32_t ms, uint32_t ppm) {
    return (uint32_t)((uint64_t)ms * ppm / 1000000ULL);
}

uint32_t calcSleepMs(const SleepParams& p) {
    if(p.msToAlarm == 0) // Wecker läuft gerade
        return 0;
    uint32_t sleepMs = p.maxSleepMs;
    const int64_t events[2] = {p.msToAlarm, p.msToCelebration};
    // Ereignis im Vorlauffenster → nicht schlafen
    for(int64_t ms : events)
        if(ms > 0 && ms < (int64_t)p.leadMs)
            return 0;
    // Sonst rechtzeitig vor dem Ereignis aufwachen: Vorlauf + Drift über die Wartezeit
    for(int64_t ms : events) {
        if(ms <= 0)
            continue;
        uint32_t raw = ms > 0xFFFFFFFFLL ? 0xFFFFFFFFu : (uint32_t)ms;
        uint32_t lead = p.leadMs + driftMs(raw, p.driftPpm);
        if(raw <= lead)
            return 0; // Ereignis liegt innerhalb Vorlauf + Drift → wach bleiben (sonst würde es übersehen)
        uint32_t candidate = raw - lead;
        if(candidate < sleepMs)
            sleepMs = candidate;
    }
    return sleepMs < p.minSleepMs ? 0 : sleepMs;
}
