// Gute-Nacht-Modus — Implementierung
#include <stdint.h>

#include "good_night.h"
#include <Arduino.h>
#include <debug_utils.h>
#include "alarm.h" // TEST_RUN_MINUTES
#include "level_curve.h" // curveFineAt

static bool goodNightModeActive = false;
static unsigned long goodNightStartTimeMs = 0;
static bool goodNightTest = false; // Testlauf (Einstellungen → Töne): Dauer TEST_RUN_MINUTES

// Startet den Gute-Nacht-Modus und merkt den Startzeitpunkt
void activateGoodNightMode(bool test) {
    goodNightModeActive = true;
    goodNightTest = test;
    goodNightStartTimeMs = millis();
    serialPrint(test ? "Good night mode started (test, 1 min)" : "Good night mode started");
}

bool isGoodNightTest() {
    return goodNightModeActive && goodNightTest;
}

uint16_t goodNightDurationMin(uint16_t configured) {
    return isGoodNightTest() ? TEST_RUN_MINUTES : configured;
}

uint32_t goodNightElapsedMs() {
    return goodNightModeActive ? (uint32_t)(millis() - goodNightStartTimeMs) : 0;
}

void stopGoodNightMode() {
    goodNightModeActive = false;
    goodNightTest = false;
    goodNightStartTimeMs = 0;
}

bool isGoodNightModeActive() {
    return goodNightModeActive;
}

// Helligkeit nach der Kurve über die Gute-Nacht-Dauer als feine Stufe (Stufe · 256, level_curve.cpp), höchstens
// die eingestellte Helligkeit
uint16_t getGoodNightBrightness(const LevelCurve& curve, byte currentBrightness, uint16_t durationMinutes) {
    if(!goodNightModeActive) {
        return 0;
    }
    return curveFineAt(curve, goodNightElapsedMs(), (uint32_t)goodNightDurationMin(durationMinutes) * 60000u,
                        currentBrightness);
}

// Prüft, ob die Dauer abgelaufen ist, und stoppt den Modus dann (jeden Durchlauf: der Testlauf dauert nur 1 min)
void checkGoodNightMode(uint16_t durationMinutes) {
    unsigned long durationMs = (unsigned long)goodNightDurationMin(durationMinutes) * 60 * 1000;
    if(goodNightModeActive && (millis() - goodNightStartTimeMs > durationMs)) {
        stopGoodNightMode();
    }
}
