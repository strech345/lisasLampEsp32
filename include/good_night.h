// Gute-Nacht-Modus: dimmt die Lampe linear von der aktuellen Helligkeit auf 0
// über eine konfigurierbare Dauer und schaltet sie dann in den Sleep-Modus.
#ifndef GOOD_NIGHT_H
#define GOOD_NIGHT_H

#include <Arduino.h> // for byte
#include <stdbool.h>
#include "lamp_model.h" // LevelCurve

void activateGoodNightMode(bool test = false); // Startet den Gute-Nacht-Modus (test: Dauer TEST_RUN_MINUTES)
bool isGoodNightTest();                         // true, solange der Testlauf läuft
// Dauer des laufenden Gute-Nacht-Modus in Minuten: im Testlauf TEST_RUN_MINUTES (alarm.h), sonst `configured`
uint16_t goodNightDurationMin(uint16_t configured);
void stopGoodNightMode();
void checkGoodNightMode(uint16_t durationMinutes);                     // Beendet Modus automatisch nach Ablauf der Dauer
bool isGoodNightModeActive();
uint32_t goodNightElapsedMs(); // ms seit Beginn von Gute Nacht (0, wenn nicht aktiv)
// Helligkeit 0–7 nach der Kurve goodNightLightCurve über die Dauer, höchstens currentBrightness (die eingestellte
// Helligkeit: Gute Nacht macht die Lampe nie heller); 0, wenn nicht aktiv
uint16_t getGoodNightBrightness(const LevelCurve& curve, byte currentBrightness, uint16_t durationMinutes); // feine Stufe (· 256)

#endif // GOOD_NIGHT_H
