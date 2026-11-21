#ifndef EVENT_LOG_H
#define EVENT_LOG_H
// Ereignisprotokoll: speichert bis zu 200 Einträge im RAM-Ringpuffer,
// thread-sicher per FreeRTOS-Mutex, abrufbar als JSON über die Web-API.
// Jeder Eintrag hat eine fortlaufende Nummer (seq, ab 1 seit dem Start): Die UI holt mit
// GET /get_event_log?since=<seq> nur die neuen Einträge. Die Antwort wird gestreamt (kein großer Puffer).

#include <Arduino.h>

class AsyncWebServerRequest;

// Als Erstes in setup() aufrufen (vor jedem logEvent): übernimmt die letzten Einträge der vorigen Laufzeit
// aus dem RTC-Speicher (überstehen Deep Sleep, Neustart, Watchdog und Absturz, nicht den Stromausfall) und
// trägt danach den Neustart-Grund ein (resetReason, z. B. "panic"). So fehlt nach einem Absturz nicht die
// Vorgeschichte, und das Protokoll reißt beim Deep Sleep nicht ab.
void eventLogBoot(const char* resetReason);

// Schreibt eine Meldung mit Uptime-ms und Unix-Zeitstempel in den Ringpuffer
void logEvent(const char* message);

// Nummer des neuesten Eintrags (0 = noch keiner)
uint32_t eventLogNewestSeq();

// Beantwortet GET /get_event_log[?since=<seq>] als gestreamtes JSON (neueste zuerst):
// {"uptimeMs","unixTime","lastSeq","events":[{"seq","uptimeMs","unixTime","msg"}]}
// Nur Einträge mit seq > since. Läuft im Webserver-Task; der Ringpuffer wird eintragsweise unter dem
// Mutex gelesen.
void sendEventLog(AsyncWebServerRequest* request, uint32_t since);

// Ereignisprotokoll an/aus (bestehende Einträge bleiben)
void setEventLogEnabled(bool enabled);

#endif // EVENT_LOG_H
