#ifndef AUTH_LOGIC_H
#define AUTH_LOGIC_H
// Reine Logik der Anmeldung im Heimnetz (ohne Arduino, auf dem Rechner testbar: test/native):
// Vergleich in gleichbleibender Zeit und Sperre nach zu vielen Fehlversuchen.
// Der Rest (Token erzeugen/speichern, Anfragen prüfen) steht in src/auth.cpp.

#include <stddef.h>
#include <stdint.h>

// Nach so vielen falschen Passwörtern in Folge …
#define LOGIN_MAX_FAILS 5
// … ist die Anmeldung so lange gesperrt (ms)
#define LOGIN_LOCK_MS 60000UL

// Vergleicht zwei Texte, ohne früh abzubrechen: Die Laufzeit hängt nur von der Länge von b ab, nicht davon,
// wie viele Zeichen am Anfang stimmen (sonst ließe sich ein Passwort/Token Zeichen für Zeichen erraten).
// nullptr zählt wie "". true = gleich.
bool constTimeEquals(const char* a, const char* b);

// Fehlversuche und Sperre (ms-Zeitstempel wie millis(), Überlauf-sicher über Differenzen)
struct LoginGuard {
    uint8_t fails;        // falsche Passwörter in Folge
    bool locked;          // gerade gesperrt
    uint32_t lockedAtMs;  // Beginn der Sperre
};

// Gesperrt? Hebt eine abgelaufene Sperre auf (Zähler beginnt neu).
bool loginLocked(LoginGuard& g, uint32_t nowMs);
// Falsches Passwort: zählt mit, ab LOGIN_MAX_FAILS gesperrt. true = jetzt gesperrt.
bool loginFailed(LoginGuard& g, uint32_t nowMs);
// Richtiges Passwort: Zähler zurück
void loginSucceeded(LoginGuard& g);

// Schreibt len Zufallsbytes als Kleinbuchstaben-Hex in out (2*len Zeichen + Endnull, outSize muss reichen)
void bytesToHex(const uint8_t* bytes, size_t len, char* out, size_t outSize);

#endif // AUTH_LOGIC_H
