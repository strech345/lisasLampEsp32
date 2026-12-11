#ifndef SLEEP_CALC_H
#define SLEEP_CALC_H
// Reine Rechenlogik für die Deep-Sleep-Dauer (ohne Arduino, auf dem Rechner testbar: test/native).

#include <stdint.h>

struct SleepParams {
    uint32_t maxSleepMs;     // höchstens so lange (nächster Zeitabgleich)
    int64_t msToAlarm;       // bis zum nächsten Wecker; -1 = keiner, 0 = läuft gerade
    int64_t msToCelebration; // bis zum nächsten Feier-Modus; -1 = keiner
    uint32_t leadMs;         // feste Vorlaufzeit vor Ereignissen (5 min)
    uint32_t driftPpm;       // Genauigkeit des RTC-Takts (RC ≈ 15000, Quarz 100)
    uint32_t minSleepMs;     // kürzere Fenster lohnen nicht (2 min)
};

// Schlafdauer in ms oder 0 = nicht schlafen. Vor einem Ereignis wird um Vorlauf + RTC-Drift über die
// Schlafdauer früher aufgewacht; liegt ein Ereignis schon im Vorlauffenster, wird nicht geschlafen.
uint32_t calcSleepMs(const SleepParams& p);

#endif // SLEEP_CALC_H
