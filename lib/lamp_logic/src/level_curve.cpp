// Helligkeit nach einer Kurve — Implementierung (siehe level_curve.h)
#include "level_curve.h"
#include <math.h>

float curveMidFraction(const LevelCurve& c) {
    return (float)(c.midPos + 1) / (float)(CURVE_MID_POSITIONS + 1);
}

uint16_t curveFineAt(const LevelCurve& c, uint32_t elapsedMs, uint32_t totalMs, uint8_t cap) {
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
    uint32_t f = (uint32_t)(level * LEVEL_FINE_ONE + 0.5f); // runden (level ist nie negativ)
    if(f > LEVEL_FINE_MAX)
        f = LEVEL_FINE_MAX;
    const uint32_t capFine = (uint32_t)(cap > 7 ? 7 : cap) * LEVEL_FINE_ONE;
    return (uint16_t)(f < capFine ? f : capFine);
}

uint8_t levelFineToPwm(uint16_t fine) {
    static const uint8_t PWM[8] = {0, 20, 31, 47, 71, 108, 166, 255};
    if(fine >= LEVEL_FINE_MAX)
        return 255;
    const uint8_t l = fine / LEVEL_FINE_ONE;
    const float u = (float)(fine % LEVEL_FINE_ONE) / LEVEL_FINE_ONE; // Anteil bis zur nächsten Stufe
    const float a = PWM[l], b = PWM[l + 1];
    const float v = l == 0 ? b * u : a * powf(b / a, u); // aus → Stufe 1 linear, sonst geometrisch
    return (uint8_t)(v + 0.5f);
}
