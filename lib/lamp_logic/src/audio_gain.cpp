// Lautstärke des Lautsprechers — Implementierung (siehe audio_gain.h)
// Feste Tabellen statt Rechnung zur Laufzeit (der ESP32-C3 hat keine FPU). Werte erzeugt mit
// round(32767 · 10^(dB/20)) bzw. min(32767, round(32767 · sqrt(W / P_max))).
#include "audio_gain.h"

static const int16_t VOLUME_Q15[8] = {1304, 2067, 3277, 5193, 8231, 13045, 20675, 32767}; // −28 … 0 dB

// [ohm4][power]: Zeile 0 = 8 Ω (P_max 1,6 W), Zeile 1 = 4 Ω (P_max 3,0 W)
static const int16_t LIMIT_Q15[2][8] = {
    {12952, 18317, 22434, 25905, 31727, 32767, 32767, 32767},
    {9459, 13377, 16384, 18918, 23170, 26754, 29912, 32767},
};

int32_t volumeQ15(uint8_t volume) {
    return VOLUME_Q15[volume > 7 ? 7 : volume];
}

int32_t speakerLimitQ15(bool ohm4, uint8_t power) {
    return LIMIT_Q15[ohm4 ? 1 : 0][power > 7 ? 7 : power];
}

int32_t levelQ15(uint8_t volume, bool ohm4, uint8_t power) {
    // durch 32767 teilen (= 1,0), damit voll · voll wieder genau voll ergibt; gerundet
    return (volumeQ15(volume) * speakerLimitQ15(ohm4, power) + GAIN_FULL_Q15 / 2) / GAIN_FULL_Q15;
}

void fadeStart(Fade& f, int32_t from, int32_t to, uint32_t total) {
    f.from = from;
    f.to = to;
    f.total = total;
    f.done = 0;
}

int32_t fadeValue(const Fade& f) {
    if(f.done >= f.total)
        return f.to;
    return f.from + (int32_t)(((int64_t)(f.to - f.from) * f.done) / f.total);
}

int32_t fadeNext(Fade& f, uint32_t n) {
    f.done = f.total - f.done < n ? f.total : f.done + n;
    return fadeValue(f);
}

bool fadeDone(const Fade& f) {
    return f.done >= f.total;
}
