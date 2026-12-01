// Reine Rechenlogik des Ereignis-Ringpuffers (siehe event_ring.h) — ohne Arduino/FreeRTOS.
#include "event_ring.h"

// Index des i-ten Eintrags (0 = ältester) im Ringspeicher
static inline uint16_t slot(const EventLog& log, uint16_t i) {
    return (uint16_t)((log.head + i) % EVENT_LOG_SIZE);
}

// Schreibt einen Eintrag ans Ende; überschreibt bei vollem Ring den ältesten
static void pushEntry(EventLog& log, uint8_t type, uint16_t gap) {
    if (log.count < EVENT_LOG_SIZE) {
        log.e[slot(log, log.count)] = EventEntry{type, gap};
        log.count++;
    } else {
        log.e[log.head] = EventEntry{type, gap};
        log.head = (uint16_t)((log.head + 1) % EVENT_LOG_SIZE);
    }
    log.nextSeq++;
}

// Leert das Protokoll
void ringReset(EventLog& log) {
    log.anchorMin = 0;
    log.nextSeq = 1;
    log.head = 0;
    log.count = 0;
}

// Prüft Indizes, Zähler und Typen eines (aus dem RTC-Speicher gelesenen) Protokolls
bool ringValid(const EventLog& log, bool (*known)(uint8_t)) {
    if (log.head >= EVENT_LOG_SIZE || log.count > EVENT_LOG_SIZE || log.nextSeq < log.count) return false;
    for (uint16_t i = 0; i < log.count; i++) {
        uint8_t t = log.e[slot(log, i)].type;
        if (t != EV_TIME_JUMP && !(known && known(t))) return false;
    }
    return true;
}

// Hängt einen Eintrag mit dem Abstand zum bisher neuesten an (Details in event_ring.h)
void ringAppend(EventLog& log, uint8_t type, uint32_t nowMin) {
    uint32_t gap;  // Abstand in Minuten; GAP_UNKNOWN als Sonderwert
    if (log.count == 0) gap = 0;
    else if (nowMin >= log.anchorMin) gap = nowMin - log.anchorMin;
    else gap = GAP_UNKNOWN;  // Zähler zurückgesetzt (sollte nicht vorkommen)

    uint32_t rest = gap;
    if (gap != GAP_UNKNOWN) {
        while (rest > GAP_MAX) {  // zu großer Abstand: Zeitsprünge einschieben
            pushEntry(log, EV_TIME_JUMP, GAP_MAX);
            rest -= GAP_MAX;
        }
    }
    pushEntry(log, type, (uint16_t)rest);
    log.anchorMin = nowMin;  // abgerundete Minuten des Zählers: kein Rest geht verloren
}

// Alter von Eintrag i in Minuten vor nowMin: (jetzt - Anker) plus Abstände der jüngeren Einträge
uint32_t ringAgeAt(const EventLog& log, uint16_t i, uint32_t nowMin) {
    if (i >= log.count || nowMin < log.anchorMin) return AGE_UNKNOWN;
    uint32_t age = nowMin - log.anchorMin;
    for (uint16_t k = log.count - 1; k > i; k--) {  // vom neuesten rückwärts bis i
        uint16_t gap = log.e[slot(log, k)].gapMin;
        if (gap == GAP_UNKNOWN) return AGE_UNKNOWN;
        age += gap;
    }
    return age;
}

// true, wenn vor Eintrag i eine unbekannte Lücke liegt
bool ringGapBefore(const EventLog& log, uint16_t i) {
    return i > 0 && i < log.count && log.e[slot(log, i)].gapMin == GAP_UNKNOWN;
}

// Typ von Eintrag i (0 = ältester)
uint8_t ringTypeAt(const EventLog& log, uint16_t i) { return log.e[slot(log, i)].type; }

// Fortlaufende Nummer von Eintrag i (0 = ältester)
uint32_t ringSeqAt(const EventLog& log, uint16_t i) { return log.nextSeq - log.count + i; }
