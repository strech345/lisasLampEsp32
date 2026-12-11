// Ansage-Bausteine je Ereignis — Implementierung (siehe speech_plan.h)
#include "speech_plan.h"
#include "speech_ids.h"

uint8_t speechWeekdayFromTm(int tmWday) {
    return tmWday == 0 ? 7 : (uint8_t)tmWday;
}

SpeechEvent speechGetupEvent(uint8_t level) {
    return level == 3 ? SPEECH_EVENT_ALARM_GETUP3 : level == 2 ? SPEECH_EVENT_ALARM_GETUP2 : SPEECH_EVENT_ALARM_GETUP;
}

const char* speechGetupId(uint8_t level) {
    return level == 3 ? "aufstehen3" : level == 2 ? "aufstehen2" : "aufstehen";
}

uint8_t speechGetupLevel(uint32_t elapsedMs, uint32_t totalMs, const uint8_t pct[SPEECH_GETUP_LEVELS]) {
    if(totalMs == 0)
        return 0;
    // Spätester Zeitpunkt: SPEECH_GETUP_END_MS vor dem Ende (sehr kurze Dauer: das Ende), damit auch 100 % noch
    // gesprochen wird. Alle früheren Marker kommen genau bei ihrem Anteil — wie die Zeitlinie im Diagramm zeigt.
    const uint64_t latest = totalMs > 2 * SPEECH_GETUP_END_MS ? totalMs - SPEECH_GETUP_END_MS : totalMs;
    uint8_t level = 0;
    for(uint8_t i = 0; i < SPEECH_GETUP_LEVELS; i++) {
        // Zeitpunkt = pct % der Dauer, höchstens latest (64 Bit: totalMs · 100 passt nicht immer in 32 Bit)
        uint64_t at = (uint64_t)totalMs * pct[i] / 100;
        if(at > latest)
            at = latest;
        if(elapsedMs >= at)
            level = i + 1;
    }
    return level;
}

// Hängt einen Baustein an, solange Platz ist
static void add(SpeechPart* out, uint8_t max, uint8_t& n, const char* id, uint16_t part) {
    if(n < max)
        out[n++] = {id, part};
}

// „Es ist“ + Stunde + Minute (volle Stunde: ohne Minute)
static void addTime(const SpeechTime& t, SpeechPart* out, uint8_t max, uint8_t& n) {
    if(!t.known || t.hour > 23 || t.minute > 59)
        return;
    add(out, max, n, "uhrzeit", SPEECH_PART_ES_IST);
    add(out, max, n, "uhrzeit", SPEECH_PART_HOUR(t.hour));
    if(t.minute > 0)
        add(out, max, n, "uhrzeit", SPEECH_PART_MINUTE(t.minute));
}

uint8_t speechPlanFor(SpeechEvent ev, const SpeechTime& t, SpeechPart* out, uint8_t max) {
    uint8_t n = 0;
    switch(ev) {
    case SPEECH_EVENT_ALARM_GETUP:
    case SPEECH_EVENT_ALARM_GETUP2:
    case SPEECH_EVENT_ALARM_GETUP3:
        add(out, max, n, speechGetupId(ev == SPEECH_EVENT_ALARM_GETUP3 ? 3 : ev == SPEECH_EVENT_ALARM_GETUP2 ? 2 : 1), 0);
        addTime(t, out, max, n);
        break;
    case SPEECH_EVENT_GOOD_NIGHT:
        add(out, max, n, "nacht", 0);
        break;
    case SPEECH_EVENT_TIME:
        addTime(t, out, max, n);
        break;
    }
    return n;
}
