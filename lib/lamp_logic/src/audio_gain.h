#ifndef AUDIO_GAIN_H
#define AUDIO_GAIN_H
// Lautstärke des Lautsprechers: Stufe → Q15, Obergrenze aus Ohm und Belastbarkeit, lineare Blende.
// Ohne Arduino, auf dem Rechner testbar (test/native). Benutzt vom Audio-Task (src/audio.cpp).
// Herleitung der Zahlen: doc/plan-lautsprecher.md → 2.3 (Grenze) und 3.2 (Stufen).

#include <stdint.h>
#include "lamp_model.h" // LevelCurve

#define GAIN_FULL_Q15 32767 // Verstärkung 1,0

// Lautstärke-Stufe 0–7 → Q15: −56, −48, … −8, 0 dB (8 dB je Stufe). Größere Stufen werden auf 7 begrenzt.
int32_t volumeQ15(uint8_t volume);

// Obergrenze aus Lautsprecher und Belastbarkeit (speakerPower 0–7 = 0,25 · 0,5 · 0,75 · 1 · 1,5 · 2 · 2,5 · 3 W):
// min(1, sqrt(W / P_max)) mit P_max = 3,0 W an 4 Ω bzw. 1,6 W an 8 Ω (MAX98357A an 5 V), als Q15.
int32_t speakerLimitQ15(bool ohm4, uint8_t power);

// Gesamtverstärkung aus Stufe und Grenze (Q15)
int32_t levelQ15(uint8_t volume, bool ohm4, uint8_t power);

// Verstärkung (Q15) mal Grenze des Lautsprechers (speakerLimitQ15), gerundet
int32_t limitQ15(int32_t gainQ15, bool ohm4, uint8_t power);

// Kurven-Stufe 0–7 → dB: 0 = still (CURVE_SILENT_DB), 1 … 7 = −56 … 0 dB (gleiche Abstände, ≈ 9,3 dB)
#define CURVE_SILENT_DB -90.0f // „still“ als Rechenwert: dorthin wird in dB geblendet, am Ziel genau 0
float curveLevelDb(uint8_t level);
// Verstärkung (Q15, vor der Grenze) einer einzelnen Kurven-Stufe 0–7 (Vorschau beim Ziehen im Diagramm)
int32_t curveStepGainQ15(uint8_t level);
// Verstärkung (Q15, vor der Grenze) der Kurve nach elapsedMs von totalMs: Anfang → Mitte (bei (midPos+1)/9) → Ende,
// dazwischen gleichmäßig in dB; nach totalMs gilt das Ende. Rechnet mit float (einmal je loop(), nicht je Probe).
int32_t curveGainQ15(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs);

// Ansagen gegenüber dem Klang: Stufe 0–8 = −12 … +12 dB (3 dB je Stufe, VOICE_BOOST_ZERO = 0 dB) auf die
// Klang-Verstärkung gainQ15 (vor der Grenze); höchstens 1,0 — die Grenze des Lautsprechers gilt danach wie beim Klang
#define VOICE_BOOST_DB_STEP 3
#define VOICE_BOOST_ZERO 4
#define VOICE_BOOST_MAX 8
int32_t voiceGainQ15(int32_t gainQ15, uint8_t boost);

// Verlauf von `from` nach `to` (Q15) über `total` Proben — linear (kurze Blenden) oder in dB (lange Blenden: Das Ohr
// hört logarithmisch; linear über Minuten bliebe es lange fast still und würde am Ende plötzlich laut)
struct Fade {
    int32_t from, to;
    uint32_t total, done;
    bool db;              // true: gleichmäßig in dB (0,5-dB-Tabelle −45 … 0 dB, darunter Stille)
    int16_t fromIdx, toIdx; // nur bei db: Tabellenplätze ×256 (−256 = Stille)
};

// Startet einen linearen Verlauf; total = 0 → sofort am Ziel
void fadeStart(Fade& f, int32_t from, int32_t to, uint32_t total);
// Startet einen Verlauf gleichmäßig in dB (für lange Blenden: Wecker, Gute Nacht); total = 0 → sofort am Ziel
void fadeStartDb(Fade& f, int32_t from, int32_t to, uint32_t total);

#define DB_STEPS 91 // Tabelle −45 … 0 dB in 0,5-dB-Schritten
// Verstärkung (Q15) für Tabellenplatz 0 … 90 (−45 … 0 dB)
int32_t dbStepQ15(int idx);
// Aktueller Wert des Verlaufs
int32_t fadeValue(const Fade& f);
// Schreitet um n Proben fort (höchstens bis zum Ende) und liefert den Wert danach
int32_t fadeNext(Fade& f, uint32_t n);
// true, wenn der Verlauf sein Ziel erreicht hat
bool fadeDone(const Fade& f);

#endif // AUDIO_GAIN_H
