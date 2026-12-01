#ifndef AUDIO_MELODY_H
#define AUDIO_MELODY_H
// Melodien für den Lautsprecher (doc/plan-lautsprecher.md → P4.7/P4.8, doc/audio.md → „Melodien“): kleiner
// Synthesizer mit 4 Stimmen und drei Instrumenten (Spieluhr, Glocke, Flöte), gesteuert von einem Notentext.
// Nur Ganzzahlen (keine FPU), ohne Arduino, auf dem Rechner testbar (test/native).
//
// Notentext (Groß-/Kleinschreibung egal, Leerzeichen und | trennen nur):
//   t=90            Tempo: Viertel je Minute (30–240), Standard 90
//   i=spieluhr      Instrument: spieluhr, glocke, floete (auch „flöte“), Standard spieluhr
//   p=3             Pause vor der Wiederholung in Sekunden (0–60), Standard 3
//   C5/4            Note: Buchstabe A–G (H = B), dann # oder b, Oktave 2–7, /Länge 1 2 4 8 16 32, . = punktiert;
//                   Oktave und Länge dürfen fehlen (dann wie die Note davor; am Anfang 4 und /4)
//   ./4 oder -/4    Pause
//   [C4 E4 G4]/2    Akkord (höchstens 4 Töne)
// Am Ende beginnt das Stück nach der Pause von vorn.

#include <stdint.h>

#define MELODY_VOICES 4      // Töne gleichzeitig (Akkord + Nachklang)
#define MELODY_TEXT_MAX 256  // eigenes Stück: Zeichen höchstens (mit abschließender 0; FullConfig.melody)

enum MelodyInstrument : uint8_t { MELODY_MUSICBOX, MELODY_BELL, MELODY_FLUTE };

// Eine klingende Stimme
struct MelodyVoice {
    uint32_t ph[3];   // Phasen: Grundton, 2. und 3. Teilton (Glocke: Träger, Modulator)
    uint32_t inc[3];
    int32_t env;      // Hüllkurve der Lautstärke (Q30), 0 = frei
    int32_t env2;     // Spieluhr: Obertöne (Q30); Glocke: Modulationsindex (Q30)
    int32_t peak;     // Spitze dieses Tons (Q30, tiefe Töne leiser — Schutz kleiner Lautsprecher)
    uint32_t gate;    // Flöte: Proben bis zum Loslassen
    uint16_t age;     // Proben seit dem Anschlag (sättigt), für den weichen Einsatz
    uint8_t instr;    // MelodyInstrument
};

// Zustand eines laufenden Stücks
struct MelodyState {
    const char* text;  // Notentext (bleibt im Flash bzw. in der Konfiguration; wird nur gelesen)
    uint16_t maxLen;   // höchstens so viele Zeichen lesen
    uint16_t pos;      // Lese-Position
    uint32_t wait;     // Proben bis zum nächsten Ereignis
    uint32_t whole;    // Proben je ganze Note (aus dem Tempo)
    uint32_t pause;    // Pause vor der Wiederholung (Proben)
    uint8_t instr;
    uint8_t octave;    // zuletzt benutzte Oktave
    uint8_t div;       // zuletzt benutzte Länge
    bool dotted;
    uint8_t nextVoice; // reihum vergeben
    uint8_t tick;      // alle 8 Proben Hüllkurven fortschreiben
    MelodyVoice v[MELODY_VOICES];
};

// Ergebnis der Prüfung eines Notentexts
struct MelodyCheck {
    bool ok;
    uint16_t errorPos;  // Zeichen (ab 0), an dem der Fehler steht
    const char* error;  // Grund (deutsch), nullptr wenn ok
    uint16_t notes;     // Noten und Akkorde
    uint32_t durationMs; // Länge eines Durchlaufs (ohne Pause)
};

// Prüft einen Notentext (höchstens maxLen Zeichen). Ein Text ohne Noten gilt als Fehler.
MelodyCheck melodyCheck(const char* text, uint16_t maxLen);

// Startet ein Stück (Text muss so lange gültig bleiben, wie es spielt)
void melodyInit(MelodyState& m, const char* text, uint16_t maxLen);

// Füllt n Mono-Proben (±32767); ungültige Stellen im Text werden übersprungen
void melodyRender(MelodyState& m, int16_t* out, int n);

// Eingebautes Stück zur Klang-Nummer (audio_sounds.h), nullptr wenn es keins ist
const char* melodyBuiltin(uint8_t sound);

#endif // AUDIO_MELODY_H
