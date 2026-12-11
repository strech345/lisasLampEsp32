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
    SPEECH_EVENT_ALARM_START,  // Wecker beginnt: Uhrzeit, Wochentag
    SPEECH_EVENT_ALARM_GETUP,  // Aufstehen Stufe 1 (25 % der Weckdauer): aufstehen, Uhrzeit
    SPEECH_EVENT_GOOD_NIGHT,   // Gute Nacht beginnt
    SPEECH_EVENT_TIME,         // nur die Uhrzeit (Anhören in der Oberfläche, Befehlszeile)
    SPEECH_EVENT_ALARM_GETUP2, // Aufstehen Stufe 2 (50 %): aufstehen2, Uhrzeit
    SPEECH_EVENT_ALARM_GETUP3, // Aufstehen Stufe 3 (75 %): aufstehen3, Uhrzeit
};

// Ereignis und Kennung der Aufsteh-Stufe 1–3 (andere Werte → Stufe 1)
SpeechEvent speechGetupEvent(uint8_t level);
const char* speechGetupId(uint8_t level);

// Höchste erreichte Aufsteh-Stufe (0 = noch keine) nach elapsedMs von totalMs Wecker: Stufe n ab pct[n−1] % der
// Dauer (Einstellungen → Wecker, Standard 25 / 50 / 75; aufsteigend, 0–100). Gerechnet wird über die Dauer minus
// SPEECH_GETUP_END_MS, damit auch 100 % noch vor dem Ende des Weckers gesprochen wird. totalMs = 0: keine.
#define SPEECH_GETUP_END_MS 5000
#define SPEECH_GETUP_LEVELS 3
uint8_t speechGetupLevel(uint32_t elapsedMs, uint32_t totalMs, const uint8_t pct[SPEECH_GETUP_LEVELS]);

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
// Stunde, Minute (bei voller Stunde ohne Minute), beim Wecker-Beginn danach der Wochentag (ohne Uhrzeit: nichts).
uint8_t speechPlanFor(SpeechEvent ev, const SpeechTime& t, SpeechPart* out, uint8_t max);

#endif // SPEECH_PLAN_H
