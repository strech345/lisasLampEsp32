#ifndef AUDIO_UPSAMPLE_H
#define AUDIO_UPSAMPLE_H
// Verdoppelt die Abtastrate (24 → 48 kHz) für den Verstärker: Der MAX98357A unterstützt laut Datenblatt 24 kHz
// NICHT (unterstützt: 8, 16, 32, 44,1, 48, 88,2, 96 kHz) — mit 24 kHz klangen Töne verzerrt/scheppernd. Die Klänge
// werden weiter mit 24 kHz gerechnet (audio_synth, Opus), erst die Ausgabe läuft mit 48 kHz.
// Halbband-Filter (31 Taps, Kaiser β = 8): Durchlass bis 8 kHz flach (< 0,01 dB), Spiegelungen ab 16 kHz um mehr als
// 73 dB gedämpft. Gerade Ausgangsproben = Eingang (verzögert), ungerade = Mittelwert über 16 Nachbarn.
// Ohne Arduino, auf dem Rechner testbar (test/native).

#include <stdint.h>

#define UPSAMPLE_TAPS 8 // Koeffizienten je Seite der ungeraden Phase (16 Eingangsproben je Zwischenwert)

// Verlauf über Blockgrenzen hinweg (die letzten 15 Eingangsproben); mit {} anlegen = Stille
struct Upsampler {
    int32_t hist[2 * UPSAMPLE_TAPS - 1];
};

// in: n Proben (24 kHz, Q30, |x| ≤ 2^30); out: 2n Proben (48 kHz, Q30, auf ±2^30 begrenzt).
// Verzögerung 8 Eingangsproben (0,33 ms).
void upsample2(Upsampler& u, const int32_t* in, int n, int32_t* out);

#endif // AUDIO_UPSAMPLE_H
