#ifndef SPEECH_IDS_H
#define SPEECH_IDS_H
// Kennungen der Ansagen (Bausteine im Ansage-Paket, doc/plan-lautsprecher.md → P4.3). Ohne Arduino, auf dem Rechner
// testbar (test/native).
//
// REGEL wie bei den Ereignistypen: Kennungen NIE umbenennen oder entfernen, nur anhängen — sonst passen vorhandene
// Ansage-Ordner nicht mehr. Höchstens 15 Zeichen, nur a–z, 0–9, _. Die Weboberfläche nennt sie speech.<kennung> in
// de.js/en.js und liest die Liste aus GET /get_speech ("known").

#include <stdint.h>

#define SPEECH_ID_MAX 15     // Zeichen einer Kennung höchstens (im Paket 16 Byte mit Nullen aufgefüllt)
#define SPEECH_TIME_PARTS 91 // Teile einer Uhrzeit-Stimme

// Eine Kennung und wie viele Teile eine Variante hat (1 = ein Clip, 91 = Uhrzeit-Stimme)
struct SpeechIdInfo {
    const char* id;
    uint8_t parts;
};

// Bekannte Kennungen — nur anhängen
static const SpeechIdInfo SPEECH_IDS[] = {
    {"morgen", 1},                    // Wecker beginnt: Gruß („Guten Morgen“)
    {"aufstehen", 1},                 // Wecker läuft schon eine Weile („Zeit aufzustehen“)
    {"nacht", 1},                     // Gute Nacht beginnt („Schlaf schön“)
    {"uhrzeit", SPEECH_TIME_PARTS},   // Uhrzeit und Wochentag: eine ganze Stimme aus 91 Teilen
};
#define SPEECH_ID_COUNT ((int)(sizeof(SPEECH_IDS) / sizeof(SPEECH_IDS[0])))

// Reihenfolge der 91 Uhrzeit-Teile (fest): 0 = es_ist, 1–24 = h00–h23, 25–83 = m01–m59, 84–90 = wd1–wd7 (Mo–So)
#define SPEECH_PART_ES_IST 0
#define SPEECH_PART_HOUR(h) (1 + (h))      // h 0–23
#define SPEECH_PART_MINUTE(m) (24 + (m))   // m 1–59 (volle Stunde: kein Minutenteil)
#define SPEECH_PART_WEEKDAY(d) (83 + (d))  // d 1–7, 1 = Montag

// Teile je Variante für eine Kennung; 0 = unbekannte Kennung
uint8_t speechIdParts(const char* id);

// Name eines Uhrzeit-Teils („es_ist“, „h07“, „m30“, „wd1“) in buf (mind. 8 Byte); false bei ungültigem Index
bool speechPartName(int part, char* buf, int bufSize);

#endif // SPEECH_IDS_H
