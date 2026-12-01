#ifndef SPEECH_PLAN_H
#define SPEECH_PLAN_H
// Welche Ansage-Bausteine bei welchem Ereignis gesprochen werden (doc/plan-lautsprecher.md → P4.6, doc/audio.md →
// „Ansagen“). Reine Logik ohne Arduino, auf dem Rechner testbar (test/native). Neue Ereignisse und Bausteine nur an
// die Tabelle in speechPlanFor() anhängen.

#include <stdint.h>

// Ein Baustein einer Ansage: Kennung (speech_ids.h) und Teil (0 bei einteiligen Kennungen, sonst Uhrzeit-Teil)
struct SpeechPart {
    const char* id;
    uint16_t part;
};

#define SPEECH_PLAN_MAX 8 // Bausteine je Ansage höchstens (= AUDIO_CLIP_MAX)

// Ereignisse mit Ansage
enum SpeechEvent : uint8_t {
    SPEECH_EVENT_ALARM_START,  // Wecker beginnt: Gruß, Uhrzeit, Wochentag
    SPEECH_EVENT_ALARM_GETUP,  // Wecker läuft seit alarmAnnounceMin Minuten: Aufstehen, Uhrzeit
    SPEECH_EVENT_GOOD_NIGHT,   // Gute Nacht beginnt
    SPEECH_EVENT_TIME,         // nur die Uhrzeit (Anhören in der Oberfläche, Befehlszeile)
};

// Uhrzeit für die Ansage; known = false → die Uhrzeit-Bausteine fallen weg
struct SpeechTime {
    bool known;
    uint8_t hour;    // 0–23
    uint8_t minute;  // 0–59
    uint8_t weekday; // 1 = Montag … 7 = Sonntag
};

// Wochentag 1 = Montag … 7 = Sonntag aus tm_wday (0 = Sonntag)
uint8_t speechWeekdayFromTm(int tmWday);

// Füllt out (Platz für max Bausteine) mit den Bausteinen des Ereignisses, liefert ihre Anzahl. Uhrzeit: „Es ist“,
// Stunde, Minute (bei voller Stunde ohne Minute), beim Wecker-Beginn danach der Wochentag.
uint8_t speechPlanFor(SpeechEvent ev, const SpeechTime& t, SpeechPart* out, uint8_t max);

#endif // SPEECH_PLAN_H
