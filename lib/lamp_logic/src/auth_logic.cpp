// Reine Logik der Anmeldung im Heimnetz — Implementierung (siehe auth_logic.h)
#include "auth_logic.h"
#include <string.h>

bool constTimeEquals(const char* a, const char* b) {
    if(a == nullptr)
        a = "";
    if(b == nullptr)
        b = "";
    const size_t lenA = strlen(a);
    const size_t lenB = strlen(b);
    // Über b laufen; a wird bei Bedarf zyklisch gelesen (kein Lesen hinter dem Ende), die Längen fließen
    // am Ende mit ein
    unsigned char diff = lenA == lenB ? 0 : 1;
    for(size_t i = 0; i < lenB; i++) {
        const unsigned char ca = lenA ? (unsigned char)a[i % lenA] : 0;
        diff |= (unsigned char)(ca ^ (unsigned char)b[i]);
    }
    return diff == 0;
}

bool loginLocked(LoginGuard& g, uint32_t nowMs) {
    if(g.locked && (uint32_t)(nowMs - g.lockedAtMs) >= LOGIN_LOCK_MS) {
        g.locked = false;
        g.fails = 0;
    }
    return g.locked;
}

bool loginFailed(LoginGuard& g, uint32_t nowMs) {
    if(g.locked)
        return true;
    if(g.fails < 255)
        g.fails++;
    if(g.fails >= LOGIN_MAX_FAILS) {
        g.locked = true;
        g.lockedAtMs = nowMs;
    }
    return g.locked;
}

void loginSucceeded(LoginGuard& g) {
    g.fails = 0;
    g.locked = false;
}

void bytesToHex(const uint8_t* bytes, size_t len, char* out, size_t outSize) {
    static const char HEX_DIGITS[] = "0123456789abcdef";
    if(outSize == 0)
        return;
    size_t o = 0;
    for(size_t i = 0; i < len && o + 2 < outSize; i++) {
        out[o++] = HEX_DIGITS[bytes[i] >> 4];
        out[o++] = HEX_DIGITS[bytes[i] & 0x0f];
    }
    out[o] = '\0';
}
