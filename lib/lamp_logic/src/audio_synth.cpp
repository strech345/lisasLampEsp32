// Klangerzeuger des Lautsprechers — Implementierung (siehe audio_synth.h)
// Nur Ganzzahl-/Festkomma-Rechnung im Tonpfad; Gleitkomma einmalig beim Füllen der Tabelle und der Phasenschritte.
#include "audio_synth.h"
#include <math.h>

// Eine Sinusschwingung in 256 Schritten, Q15 (Amplitude 32767)
static int16_t SINE[256];
static bool s_sineReady = false;

// --- Sanfter Ton (SOUND_CHIME) ---
// Grundton C5 und Oberton eine Oktave höher (30 %), Anschlag alle 4 s, Abklingen mit Zeitkonstante 1 s.
static const double CHIME_F1 = 523.25;
static const double CHIME_F2 = 1046.5;
static const int32_t CHIME_A1 = 23000; // Anteil Grundton (Q15)
static const int32_t CHIME_A2 = 7000;  // Anteil Oberton (Q15); zusammen ≈ −3 dBFS Spitze
static const uint32_t CHIME_PERIOD = 4 * AUDIO_SAMPLE_RATE; // neu anschlagen nach 4 s
static const int32_t ENV_FULL = 0x7FFFFFFF;                // Hüllkurve voll (Q31)
// Abklingfaktor je Probe als Q31: exp(−1 / (1 s · 24000)). Q15 reicht dafür nicht (der Faktor läge so nah an 1,
// dass er auf 32767/32768 rundet und der Ton nach ≈ 75 ms verklänge) — daher Q31 mit 64-Bit-Produkt.
static const int32_t CHIME_DECAY_Q31 = 2147394171;

// Phasenschritt für eine Frequenz: eine Schwingung = 2^32
static uint32_t phaseInc(double f) {
    return (uint32_t)(f * 4294967296.0 / AUDIO_SAMPLE_RATE);
}

void synthInit(SynthState& s, uint8_t sound, uint32_t seed) {
    if(!s_sineReady) {
        for(int i = 0; i < 256; i++)
            SINE[i] = (int16_t)lround(32767.0 * sin(2.0 * M_PI * i / 256.0));
        s_sineReady = true;
    }
    s = SynthState{};
    s.sound = sound;
    s.rng = seed != 0 ? seed : 1; // 0 wäre ein Fixpunkt eines Xorshift-Generators
    if(sound == SOUND_CHIME) {
        s.inc1 = phaseInc(CHIME_F1);
        s.inc2 = phaseInc(CHIME_F2);
        s.env = ENV_FULL;
    }
}

// Begrenzt auf den 16-Bit-Bereich (±32767, symmetrisch)
static int16_t clamp16(int32_t v) {
    if(v > 32767)
        return 32767;
    if(v < -32767)
        return -32767;
    return (int16_t)v;
}

// Eine Probe des Sanften Tons; schreitet Phasen und Hüllkurve fort
static int16_t chimeSample(SynthState& s) {
    if(s.sampleCount >= CHIME_PERIOD) { // neu anschlagen
        s.sampleCount = 0;
        s.env = ENV_FULL;
    }
    const int32_t sin1 = SINE[s.phase1 >> 24]; // Tabellenindex = oberste 8 Bit der Phase
    const int32_t sin2 = SINE[s.phase2 >> 24];
    s.phase1 += s.inc1;
    s.phase2 += s.inc2;
    const int32_t mix = (sin1 * CHIME_A1 + sin2 * CHIME_A2) >> 15; // ±30000
    const int32_t out = (int32_t)(((int64_t)mix * s.env) >> 31);
    s.env = (int32_t)(((int64_t)s.env * CHIME_DECAY_Q31) >> 31);
    s.sampleCount++;
    return clamp16(out);
}

void synthRender(SynthState& s, int16_t* out, int n) {
    for(int i = 0; i < n; i++)
        out[i] = s.sound == SOUND_CHIME ? chimeSample(s) : 0;
}
