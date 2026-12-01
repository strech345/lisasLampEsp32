#ifndef AUDIO_SYNTH_H
#define AUDIO_SYNTH_H
// Klangerzeuger des Lautsprechers: rechnet Proben nur mit Ganzzahlen (der ESP32-C3 hat keine FPU).
// Ohne Arduino, auf dem Rechner testbar (test/native). Benutzt vom Audio-Task (src/audio.cpp).

#include <stdint.h>
#include "audio_sounds.h"

#define SYNTH_PINK_ROWS 8 // Zeilen des Rosa-Rauschens (Voss-McCartney)
#define SYNTH_RAIN_DROPS 4 // höchstens so viele Tropfen gleichzeitig

// Eine Welle (SOUND_WAVES): schwillt über eine zufällige Periode von 7–13 s an und ab
struct SynthWave {
    uint32_t phase;  // Phase der Hüllkurve (32 Bit = eine Periode)
    uint32_t inc;    // Phasenschritt je Probe (je Periode neu ausgewürfelt)
    int32_t brown;   // braunes Grundrauschen
    int32_t low;     // Tiefpass über dem Grundrauschen (dumpf im Tal, hell am Kamm)
    int32_t sprayLp; // Tiefpass des Gischt-Rauschens (Gischt = Rauschen minus Tiefpass)
};

// Ein Regentropfen (SOUND_RAIN): kurzer, gefilterter Rauschstoß
struct SynthDrop {
    int32_t env; // Hüllkurve Q15, 0 = frei
    int32_t lp;  // Tiefpass des Tropfens
};

// Zustand eines laufenden Klangs. Felder nur, wenn ein Klang sie braucht.
struct SynthState {
    uint8_t sound;        // Klang-Nummer (audio_sounds.h)
    uint32_t rng;         // Zufallszahl (xorshift32; gleicher Startwert → gleiche Ausgabe)
    // Sanfter Ton
    uint32_t phase1;      // Phase Grundton (32 Bit = eine Schwingung)
    uint32_t phase2;      // Phase Oberton
    uint32_t inc1, inc2;  // Phasenschritt je Probe (einmal in synthInit berechnet)
    int32_t env;          // Hüllkurve Q31 (2^31 − 1 = voll)
    uint32_t sampleCount; // Proben seit dem letzten Anschlag
    // Rosa Rauschen (Rauschen und Regen)
    int32_t pinkRows[SYNTH_PINK_ROWS];
    int32_t pinkSum;      // Summe der Zeilen
    uint32_t pinkCount;   // Probenzähler; die Zeile ctz(Zähler) wird neu ausgewürfelt
    // Wellen
    SynthWave waves[2];
    // Regen
    int32_t rainLp;       // Tiefpass über dem Rosa-Rauschen
    SynthDrop drops[SYNTH_RAIN_DROPS];
};

// Setzt den Zustand für einen Klang auf Anfang (füllt beim ersten Aufruf die Sinustabelle)
void synthInit(SynthState& s, uint8_t sound, uint32_t seed);

// Füllt n Mono-Proben (±32767). SOUND_OFF und unbekannte Klänge liefern Stille.
void synthRender(SynthState& s, int16_t* out, int n);

#endif // AUDIO_SYNTH_H
