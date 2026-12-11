#ifndef LEVEL_CURVE_H
#define LEVEL_CURVE_H
// Helligkeit nach einer Kurve (LevelCurve, lamp_model.h): Stufe 0–7 über die Dauer von Wecker bzw. Gute Nacht.
// Ohne Arduino, auf dem Rechner getestet (test/native). Benutzt von src/alarm.cpp und src/good_night.cpp.

#include <stdint.h>
#include "lamp_model.h"

// Lage der Mitte als Anteil der Dauer: Position 0–7 → 1/9 … 8/9
float curveMidFraction(const LevelCurve& c);

// Stufe der Kurve nach elapsedMs von totalMs: Anfang → Mitte → Ende linear in Stufen, gerundet; nach totalMs (oder
// bei totalMs = 0) das Ende. Das Ergebnis ist höchstens `cap` (Gute Nacht: nie heller als beim Start eingestellt).
uint8_t curveLevelAt(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs, uint8_t cap = 7);

#endif // LEVEL_CURVE_H
