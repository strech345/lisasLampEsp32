#ifndef EVENTS_H
#define EVENTS_H
// Push-Nachrichten an die Weboberfläche (Server-Sent Events, Endpunkt /events).
// Statt dass jeder offene Tab alle paar Sekunden nachfragt, meldet loop() Änderungen selbst:
//   "lamp"   {"state","activeSet","brightness"} — Zustand, Szene oder Helligkeit geändert (z. B. Drehknopf)
//   "config" {"rev"}     — Lampenkonfiguration geändert (ohne Szene/Helligkeit) → UI lädt /get_config neu
//   "log"    {"lastSeq"} — neue Einträge im Ereignisprotokoll → UI holt /get_event_log?since=…
//   "ping"   {}          — alle 30 s, damit tote Verbindungen auffallen und geschlossen werden
// Höchstens MAX_SSE_CLIENTS gleichzeitige Verbindungen; die UI fragt ohne Verbindung weiter per Polling.

#include <ESPAsyncWebServer.h>
#include "types.h"

// Registriert /events am Webserver (einmal in setUpWebserver(), vor onNotFound)
void setUpEvents(AsyncWebServer& server);

// Aus loop() aufrufen: prüft alle 200 ms auf Änderungen und sendet die Nachrichten
void eventsLoop(const LampState* lampState);

#endif // EVENTS_H
