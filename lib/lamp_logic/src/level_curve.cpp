// Helligkeit nach einer Kurve — Implementierung (siehe level_curve.h)
#include "level_curve.h"

float curveMidFraction(const LevelCurve& c) {
    return (float)(c.midPos + 1) / (float)(CURVE_MID_POSITIONS + 1);
}

uint8_t curveLevelAt(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs, uint8_t cap) {
    float level;
    if(totalMs == 0 || elapsedMs >= totalMs) {
        level = c.end;
    } else {
        const float t = (float)elapsedMs / (float)totalMs; // 0 … 1
        const float m = curveMidFraction(c);
        if(t < m)
            level = c.start + (c.mid - (float)c.start) * (t / m);
        else
            level = c.mid + (c.end - (float)c.mid) * ((t - m) / (1.0f - m));
    }
    uint8_t l = (uint8_t)(level + 0.5f); // runden (level ist nie negativ)
    if(l > 7)
        l = 7;
    return l < cap ? l : cap;
}
