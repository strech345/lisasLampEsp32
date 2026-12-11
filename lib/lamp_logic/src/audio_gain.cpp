// Lautstärke des Lautsprechers — Implementierung (siehe audio_gain.h)
// Feste Tabellen statt Rechnung zur Laufzeit (der ESP32-C3 hat keine FPU). Werte erzeugt mit
// round(32767 · 10^(dB/20)) bzw. min(32767, round(32767 · sqrt(W / P_max))).
#include "audio_gain.h"
#include "level_curve.h" // curveMidFraction
#include <math.h>

// −56 … 0 dB in 8-dB-Schritten (vorher −28 … 0 in 4 dB: die leiseste Stufe war dem Benutzer zu laut, 01.12.2026)
static const int16_t VOLUME_Q15[8] = {52, 130, 328, 823, 2067, 5193, 13045, 32767};

// [ohm4][power]: Zeile 0 = 8 Ω (P_max 1,6 W), Zeile 1 = 4 Ω (P_max 3,0 W)
static const int16_t LIMIT_Q15[2][8] = {
    {12952, 18317, 22434, 25905, 31727, 32767, 32767, 32767},
    {9459, 13377, 16384, 18918, 23170, 26754, 29912, 32767},
};

// −45 … 0 dB in 0,5-dB-Schritten: round(32767 · 10^(dB/20))
static const int16_t DB_Q15[DB_STEPS] = {
    184, 195, 207, 219, 232, 246, 260, 276, 292, 309, 328, 347, 368, 389, 413, 437, 463, 490, 519, 550, 583, 617,
    654, 693, 734, 777, 823, 872, 923, 978, 1036, 1098, 1163, 1232, 1304, 1382, 1464, 1550, 1642, 1740, 1843, 1952,
    2067, 2190, 2320, 2457, 2603, 2757, 2920, 3093, 3277, 3471, 3677, 3894, 4125, 4370, 4628, 4903, 5193, 5501,
    5827, 6172, 6538, 6925, 7336, 7770, 8231, 8718, 9235, 9782, 10362, 10976, 11626, 12315, 13045, 13818, 14636,
    15504, 16422, 17395, 18426, 19518, 20675, 21900, 23197, 24572, 26028, 27570, 29204, 30934, 32767
};

int32_t dbStepQ15(int idx) {
    return DB_Q15[idx < 0 ? 0 : (idx >= DB_STEPS ? DB_STEPS - 1 : idx)];
}

// Tabellenplatz ×256 zu einer Verstärkung (Q15): 0 → −256 (Stille), sonst zwischen zwei Plätzen interpoliert
static int16_t dbIndex256(int32_t q15) {
    if(q15 <= 0)
        return -256;
    if(q15 >= DB_Q15[DB_STEPS - 1])
        return (DB_STEPS - 1) * 256;
    if(q15 < DB_Q15[0]) // leiser als −45 dB: zwischen Stille und dem ersten Platz
        return (int16_t)(-256 + (q15 * 256) / DB_Q15[0]);
    int i = 0;
    while(DB_Q15[i + 1] <= q15)
        i++;
    return (int16_t)(i * 256 + ((q15 - DB_Q15[i]) * 256) / (DB_Q15[i + 1] - DB_Q15[i]));
}

// Verstärkung (Q15) zu einem Tabellenplatz ×256 (Umkehrung von dbIndex256)
static int32_t dbValue256(int32_t idx256) {
    if(idx256 <= -256)
        return 0;
    if(idx256 < 0) // unter −45 dB: linear zur Stille
        return (DB_Q15[0] * (idx256 + 256)) >> 8;
    const int i = idx256 >> 8;
    if(i >= DB_STEPS - 1)
        return DB_Q15[DB_STEPS - 1];
    const int32_t frac = idx256 & 255;
    return DB_Q15[i] + (((DB_Q15[i + 1] - DB_Q15[i]) * frac) >> 8);
}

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

int32_t limitQ15(int32_t gainQ15, bool ohm4, uint8_t power) {
    return (gainQ15 * speakerLimitQ15(ohm4, power) + GAIN_FULL_Q15 / 2) / GAIN_FULL_Q15;
}

float curveLevelDb(uint8_t level) {
    if(level == 0)
        return CURVE_SILENT_DB;
    return -56.0f * (float)(7 - (level > 7 ? 7 : level)) / 6.0f;
}

// dB → Q15 (unter −89 dB: 0, damit „still“ wirklich still ist)
static int32_t dbToQ15(float db) {
    if(db <= CURVE_SILENT_DB + 1.0f)
        return 0;
    const int32_t q = (int32_t)lroundf(32767.0f * powf(10.0f, db / 20.0f));
    return q > GAIN_FULL_Q15 ? GAIN_FULL_Q15 : q;
}

int32_t curveStepGainQ15(uint8_t level) {
    return dbToQ15(curveLevelDb(level));
}

int32_t curveGainQ15(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs) {
    if(totalMs == 0 || elapsedMs >= totalMs)
        return dbToQ15(curveLevelDb(c.end));
    const float t = (float)elapsedMs / (float)totalMs;         // 0 … 1
    const float m = curveMidFraction(c); // Lage der Mitte, 1/9 … 8/9
    float a, b, u; // Stufen-dB links/rechts und Anteil dazwischen
    if(t < m) {
        a = curveLevelDb(c.start);
        b = curveLevelDb(c.mid);
        u = t / m;
    } else {
        a = curveLevelDb(c.mid);
        b = curveLevelDb(c.end);
        u = (t - m) / (1.0f - m);
    }
    return dbToQ15(a + (b - a) * u);
}

int32_t voiceGainQ15(int32_t gainQ15, uint8_t boost) {
    const int b = boost > VOICE_BOOST_MAX ? VOICE_BOOST_MAX : boost;
    const float db = (float)((b - VOICE_BOOST_ZERO) * VOICE_BOOST_DB_STEP);
    const int32_t q = (int32_t)lroundf((float)gainQ15 * powf(10.0f, db / 20.0f));
    return q > GAIN_FULL_Q15 ? GAIN_FULL_Q15 : q;
}

void fadeStart(Fade& f, int32_t from, int32_t to, uint32_t total) {
    f.from = from;
    f.to = to;
    f.total = total;
    f.done = 0;
    f.db = false;
}

void fadeStartDb(Fade& f, int32_t from, int32_t to, uint32_t total) {
    fadeStart(f, from, to, total);
    f.db = true;
    f.fromIdx = dbIndex256(from);
    f.toIdx = dbIndex256(to);
}

int32_t fadeValue(const Fade& f) {
    if(f.done >= f.total)
        return f.to;
    if(f.db) {
        const int32_t idx = f.fromIdx + (int32_t)(((int64_t)(f.toIdx - f.fromIdx) * f.done) / f.total);
        return dbValue256(idx);
    }
    return f.from + (int32_t)(((int64_t)(f.to - f.from) * f.done) / f.total);
}

int32_t fadeNext(Fade& f, uint32_t n) {
    f.done = f.total - f.done < n ? f.total : f.done + n;
    return fadeValue(f);
}

bool fadeDone(const Fade& f) {
    return f.done >= f.total;
}
