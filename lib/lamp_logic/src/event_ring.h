#ifndef EVENT_RING_H
#define EVENT_RING_H
// Reine Rechenlogik des Ereignis-Ringpuffers (ohne Arduino/FreeRTOS, getestet in test/native).
// Jeder Eintrag speichert nur Typ und Abstand zum vorigen Eintrag in ganzen Minuten. Die Zeit wird relativ
// zu jetzt gemessen: über den RTC-Zähler (esp_rtc_get_time_us(), läuft über Neustart, Absturz und Deep Sleep
// weiter und ist vom Stellen der Uhr unberührt). Der Anker ist der Zählerstand (Minuten) beim neuesten
// Eintrag; das Alter eines Eintrags ist (jetzt - Anker) plus die Abstände der jüngeren Einträge.
// Mutex und den Zähler selbst holt die Hülle in src/event_log.cpp.

#include <stdint.h>
#include <stdbool.h>

#define EVENT_LOG_SIZE 200
#define GAP_UNKNOWN 0xFFFF   // Abstand nicht messbar (Zähler wurde zurückgesetzt — sollte nicht vorkommen)
#define GAP_MAX     0xFFFE   // größter speicherbarer Abstand in Minuten (≈45,5 Tage)
#define AGE_UNKNOWN 0xFFFFFFFFu  // Alter nicht berechenbar
#define EV_TIME_JUMP 250     // Typ "Zeitsprung" (muss Ev::TIME_JUMP entsprechen)

struct __attribute__((packed)) EventEntry {
    uint8_t  type;    // Ereignistyp (Ev)
    uint16_t gapMin;  // Minuten seit dem vorigen Eintrag (abgerundet), GAP_UNKNOWN = unbekannt
};

struct EventLog {
    uint32_t anchorMin;  // RTC-Zähler in Minuten beim neuesten Eintrag
    uint32_t nextSeq;    // Nummer des nächsten Eintrags (ab 1)
    uint16_t head;       // Index des ältesten Eintrags
    uint16_t count;      // Anzahl gültiger Einträge
    EventEntry e[EVENT_LOG_SIZE];
};

// Leert das Protokoll: kein Eintrag, Anker 0, nächste Nummer 1.
void ringReset(EventLog& log);

// Plausibilitätsprüfung (z. B. nach Neustart aus RTC-Speicher): Indizes im Bereich, Zähler stimmig,
// jeder Eintrag ein von known() anerkannter Typ oder EV_TIME_JUMP.
bool ringValid(const EventLog& log, bool (*known)(uint8_t));

// Hängt einen Eintrag an. nowMin = RTC-Zähler in ganzen Minuten (abgerundet). Abstand zum Vorgänger:
// 0 bei leerem Ring, nowMin - Anker, bei zurückgesetztem Zähler (nowMin < Anker) GAP_UNKNOWN. Abstände
// über GAP_MAX werden mit EV_TIME_JUMP-Einträgen aufgeteilt; ist der Ring voll, fällt der älteste weg.
void ringAppend(EventLog& log, uint8_t type, uint32_t nowMin);

// Alter von Eintrag i (0 = ältester … count-1 = neuester) in Minuten vor nowMin. AGE_UNKNOWN, wenn nicht
// berechenbar (unbekannte Lücke zwischen i und dem neuesten, nowMin < Anker oder i außerhalb).
uint32_t ringAgeAt(const EventLog& log, uint16_t i, uint32_t nowMin);

// true, wenn vor Eintrag i (i > 0) eine unbekannte Lücke liegt.
bool ringGapBefore(const EventLog& log, uint16_t i);

// Typ von Eintrag i (0 = ältester).
uint8_t ringTypeAt(const EventLog& log, uint16_t i);

// Fortlaufende Nummer von Eintrag i (0 = ältester).
uint32_t ringSeqAt(const EventLog& log, uint16_t i);

#endif // EVENT_RING_H
