#ifndef AUDIO_SYNTH_H
#define AUDIO_SYNTH_H
// Klangerzeuger des Lautsprechers: rechnet Proben nur mit Ganzzahlen (der ESP32-C3 hat keine FPU).
// Ohne Arduino, auf dem Rechner testbar (test/native). Benutzt vom Audio-Task (src/audio.cpp).

#include <stdint.h>
#include "audio_sounds.h"

// Zustand eines laufenden Klangs. Felder nur, wenn ein Klang sie braucht.
struct SynthState {
    uint8_t sound;        // Klang-Nummer (audio_sounds.h)
    uint32_t rng;         // Zufallszahl (für Rauschklänge; gleicher Startwert → gleiche Ausgabe)
    uint32_t phase1;      // Phase Grundton (32 Bit = eine Schwingung)
    uint32_t phase2;      // Phase Oberton
    uint32_t inc1, inc2;  // Phasenschritt je Probe (einmal in synthInit berechnet)
    int32_t env;          // Hüllkurve Q31 (2^31 − 1 = voll)
    uint32_t sampleCount; // Proben seit dem letzten Anschlag
};

// Setzt den Zustand für einen Klang auf Anfang (füllt beim ersten Aufruf die Sinustabelle)
void synthInit(SynthState& s, uint8_t sound, uint32_t seed);

// Füllt n Mono-Proben (±32767). SOUND_OFF und unbekannte Klänge liefern Stille.
void synthRender(SynthState& s, int16_t* out, int n);

#endif // AUDIO_SYNTH_H
