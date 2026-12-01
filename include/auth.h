#ifndef AUTH_H
#define AUTH_H
// Anmeldung für den Zugriff über das Heimnetz.
// Über den eigenen Hotspot braucht niemand ein Token (wer verbunden ist, kennt dessen Passwort). Über das
// Heimnetz nur, wenn der Hotspot ein Passwort hat: Dann meldet man sich einmal mit diesem Passwort an
// (POST /login) und bekommt ein Token, das die Oberfläche im Browser speichert und bei jeder Anfrage im
// Header "X-Lamp-Token" mitschickt (/events: Parameter ?token=, EventSource kann keine Header setzen).
// Das Token ist unbegrenzt gültig; ändert sich das Hotspot-Passwort, entsteht ein neues (alle Geräte
// abgemeldet). Ohne Hotspot-Passwort ist die Oberfläche auch im Heimnetz ohne Anmeldung erreichbar.
// Ist der Schalter „Heimnetz mit dem Hotspot verbinden“ aus (Standard) oder läuft der Hotspot nicht, antwortet
// die Lampe im Heimnetz gar nicht (403) — wie vor der Einführung des Heimnetz-Zugangs.
// Reine Logik (Vergleich, Sperre nach Fehlversuchen): lib/lamp_logic/src/auth_logic.h

#include <Arduino.h>

class AsyncWebServerRequest;

// Einmal in setup() (nach dem WLAN-Start, damit der Zufallsgenerator echtes Rauschen hat): Token aus dem NVS
// laden; fehlt es oder gehört es zu einem anderen Passwort, ein neues erzeugen und speichern
void initAuth(const char* apPassword);
// Aus loop() nach dem Speichern der Einstellungen: bei geändertem Hotspot-Passwort neues Token
void authPasswordChanged(const char* apPassword);

// Über das Heimnetz ist die Lampe nur bedienbar, wenn „Heimnetz mit dem Hotspot verbinden“ an ist und der
// Hotspot läuft (sonst ist sie dort nur kurz für den Zeitabgleich verbunden → 403, wie früher).
// true = Anfrage kam über den Hotspot oder Bedienung übers Heimnetz ist erlaubt.
bool homeAccessOpen(AsyncWebServerRequest* request);
// true, wenn die Anfrage über den Hotspot kam, oder — solange der Hotspot läuft — der Hotspot kein Passwort hat
// oder ein gültiges Token dabei ist
bool requestAuthorized(AsyncWebServerRequest* request);
// true, wenn im Heimnetz eine Anmeldung nötig ist (Hotspot hat ein Passwort)
bool authLoginRequired();

enum class LoginResult : uint8_t { OK, WRONG, LOCKED };
// Prüft das Passwort (Sperre nach LOGIN_MAX_FAILS Fehlversuchen); bei OK steht das Token in tokenOut
// (mindestens 33 Byte). Aus dem Webserver-Task erlaubt.
LoginResult authLogin(const char* password, char* tokenOut, size_t tokenLen);

#endif // AUTH_H
