#ifndef AUDIO_GAIN_H
#define AUDIO_GAIN_H
// Lautstärke des Lautsprechers: Stufe → Q15, Obergrenze aus Ohm und Belastbarkeit, lineare Blende.
// Ohne Arduino, auf dem Rechner testbar (test/native). Benutzt vom Audio-Task (src/audio.cpp).
// Herleitung der Zahlen: doc/plan-lautsprecher.md → 2.3 (Grenze) und 3.2 (Stufen).

#include <stdint.h>

#define GAIN_FULL_Q15 32767 // Verstärkung 1,0

// Lautstärke-Stufe 0–7 → Q15: −56, −48, … −8, 0 dB (8 dB je Stufe). Größere Stufen werden auf 7 begrenzt.
int32_t volumeQ15(uint8_t volume);

// Obergrenze aus Lautsprecher und Belastbarkeit (speakerPower 0–7 = 0,25 · 0,5 · 0,75 · 1 · 1,5 · 2 · 2,5 · 3 W):
// min(1, sqrt(W / P_max)) mit P_max = 3,0 W an 4 Ω bzw. 1,6 W an 8 Ω (MAX98357A an 5 V), als Q15.
int32_t speakerLimitQ15(bool ohm4, uint8_t power);

// Gesamtverstärkung aus Stufe und Grenze (Q15)
int32_t levelQ15(uint8_t volume, bool ohm4, uint8_t power);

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
