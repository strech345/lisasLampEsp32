#ifndef LEVEL_CURVE_H
#define LEVEL_CURVE_H
// Helligkeit nach einer Kurve (LevelCurve, lamp_model.h): Stufe 0–7 über die Dauer von Wecker bzw. Gute Nacht —
// fein in 1/256-Stufen gerechnet, damit die Lampe ohne sichtbare Sprünge heller bzw. dunkler wird — und die
// Umrechnung einer feinen Stufe in den PWM-Wert der LEDs.
// Ohne Arduino, auf dem Rechner getestet (test/native). Benutzt von src/alarm.cpp, src/good_night.cpp, src/led.cpp.

#include <stdint.h>
#include "lamp_model.h"

#define LEVEL_FINE_ONE 256                    // eine ganze Stufe in feinen Stufen
#define LEVEL_FINE_MAX (7 * LEVEL_FINE_ONE)   // Stufe 7 (volle Helligkeit)

// Lage der Mitte als Anteil der Dauer: Position 0–7 → 1/9 … 8/9
float curveMidFraction(const LevelCurve& c);

// Feine Stufe (Stufe · 256, 0–LEVEL_FINE_MAX) der Kurve nach elapsedMs von totalMs: Anfang → Mitte → Ende linear,
// gerundet auf 1/256 Stufe; nach totalMs (oder bei totalMs = 0) das Ende. Höchstens Stufe `cap` (Gute Nacht: nie
// heller als beim Start eingestellt).
uint16_t curveFineAt(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs, uint8_t cap = 7);

// PWM-Wert (0–255) einer feinen Stufe: auf ganzen Stufen genau die bisherige Tabelle {0, 20, 31, 47, 71, 108,
// 166, 255} (Faktor ≈ 1,53 je Stufe, wirkt fürs Auge gleich groß); dazwischen geometrisch (gleiche Verhältnisse,
// also gleichmäßig empfunden), zwischen 0 und 1 linear. Steigt mit fine nie ab.
uint8_t levelFineToPwm(uint16_t fine);

#endif // LEVEL_CURVE_H
