// Gute-Nacht-Modus: dimmt die Lampe linear von der aktuellen Helligkeit auf 0
// über eine konfigurierbare Dauer und schaltet sie dann in den Sleep-Modus.
#ifndef GOOD_NIGHT_H
#define GOOD_NIGHT_H

#include <Arduino.h> // for byte
#include <stdbool.h>

void activateGoodNightMode();                                          // Startet den Gute-Nacht-Modus
void stopGoodNightMode();
void checkGoodNightMode(uint16_t durationMinutes);                     // Beendet Modus automatisch nach Ablauf der Dauer
bool isGoodNightModeActive();
uint32_t goodNightElapsedMs(); // ms seit Beginn von Gute Nacht (0, wenn nicht aktiv)
byte getGoodNightBrightness(byte startBrightness, uint16_t durationMinutes); // Helligkeit nimmt linear bis 0 ab

#endif // GOOD_NIGHT_H
