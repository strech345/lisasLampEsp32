// Ansage-Bausteine je Ereignis — Implementierung (siehe speech_plan.h)
#include "speech_plan.h"
#include "speech_ids.h"

uint8_t speechWeekdayFromTm(int tmWday) {
    return tmWday == 0 ? 7 : (uint8_t)tmWday;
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
    case SPEECH_EVENT_ALARM_START:
        add(out, max, n, "morgen", 0);
        addTime(t, out, max, n);
        if(t.known && t.weekday >= 1 && t.weekday <= 7)
            add(out, max, n, "uhrzeit", SPEECH_PART_WEEKDAY(t.weekday));
        break;
    case SPEECH_EVENT_ALARM_GETUP:
        add(out, max, n, "aufstehen", 0);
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
