#ifndef AUDIO_SYNTH_H
#define AUDIO_SYNTH_H
// Klangerzeuger des Lautsprechers: rechnet Proben nur mit Ganzzahlen (der ESP32-C3 hat keine FPU).
// Ohne Arduino, auf dem Rechner testbar (test/native). Benutzt vom Audio-Task (src/audio.cpp).

#include <stdint.h>
#include "audio_sounds.h"

#define SYNTH_PINK_ROWS 8 // Zeilen des Rosa-Rauschens (Voss-McCartney)
#define SYNTH_RAIN_DROPS 4 // höchstens so viele Tropfen gleichzeitig
#define SYNTH_PAN_VOICES 9 // Handpan: Stimmen insgesamt (6 klingen nach, der Rest blendet gerade aus)

// Eine Welle (SOUND_WAVES): schwillt gleichmäßig an und ab; Periode und Stärke variieren je Welle leicht
struct SynthWave {
    uint32_t phase;    // Phase der Hüllkurve (32 Bit = eine Periode), läuft ohne Sprung weiter
    uint32_t inc;      // Phasenschritt je Probe (je Periode leicht neu ausgewürfelt)
    uint32_t baseSamples; // mittlere Periode in Proben (die Welle schwankt ±10 % darum)
    int32_t amp;       // Stärke dieser Welle (Q15), je Periode neu
    int32_t brown;     // braunes Grundrauschen
    int32_t low;       // Tiefpass über dem Grundrauschen (dumpf im Tal, heller am Kamm)
    int32_t low2;      // zweiter Tiefpass (weicher)
    int32_t sprayLp;   // Tiefpass des Gischt-Rauschens (Gischt = Rauschen minus Tiefpass)
};

// Ein Regentropfen (SOUND_RAIN, SOUND_STORM): kurzer, gefilterter Rauschstoß
struct SynthDrop {
    int32_t env; // Hüllkurve Q15, 0 = frei
    int32_t lp;  // Tiefpass des Tropfens
};

// Fernes Donnergrollen (SOUND_STORM): schwillt an, klingt langsam ab, dann Pause bis zum nächsten
struct SynthThunder {
    uint32_t wait;    // Proben bis zum nächsten Donner (0 = Donner läuft)
    int64_t env;      // Hüllkurve Q31
    int64_t target;   // Spitze dieses Donners (Q31)
    int64_t attack;   // Zuwachs je Probe beim Anschwellen (0 = klingt ab)
    int32_t decayQ31; // Abklingfaktor je Probe (Q31)
    int32_t brown;    // braunes Rauschen (Quelle des Grollens)
    int32_t lp1, lp2; // zwei Tiefpässe (dumpf, fern)
    int32_t hp, hp2;  // Tiefpässe, die abgezogen werden (Hochpass: kein Tiefbass, den der Lautsprecher nicht kann)
    int32_t roll;     // langsame Schwankung der Lautstärke (Rollen)
};

// Ein angeschlagener Handpan-Ton: Grundton, Oktave (zwei leicht verstimmte Schwingungen → Schweben) und
// Duodezime (3 × Grundton); jeder Teilton klingt unterschiedlich lange nach
struct SynthPanVoice {
    uint32_t phase[4]; // Grundton, Oktave A, Oktave B, Duodezime
    uint32_t inc[4];
    int32_t env[3];    // Hüllkurve je Teilton (Q31), 0 = still
    int32_t amp[3];    // daraus abgeleitete Lautstärke (Q15), alle 8 Proben neu
    uint16_t attack;   // Proben seit dem Anschlag (weicher Einsatz)
    uint16_t release;  // > 0: Stimme blendet aus (verbleibende Proben), weil ein neuer Ton Platz braucht
};

// Handpan: spielt ruhige Phrasen; höchstens SYNTH_PAN_VOICES Töne klingen gleichzeitig nach
struct SynthHandpan {
    SynthPanVoice voices[SYNTH_PAN_VOICES];
    uint32_t wait;   // Proben bis zum nächsten Ton (bzw. bis zum Ende der Pause)
    uint32_t beat;   // Proben je Schlag (Tempo 60–72 je Minute, je Start)
    uint8_t left;    // Töne, die in der laufenden Phrase noch kommen (0 = Pause)
    uint8_t note;    // aktueller Ton (Index in die Tonleiter)
    uint8_t tick;    // zählt Proben; alle 8 werden die Hüllkurven fortgeschrieben
    int32_t hpIn;    // Hochpass (Schutz kleiner Lautsprecher): letzter Eingang …
    int32_t hpOut;   // … und letzter Ausgang
};

// Wind in einem Baum (SOUND_WIND): Böen und raschelnde Blätter
struct SynthWind {
    int32_t gust;       // aktuelle Böenstärke (Q15, geglättet)
    int32_t gustTarget; // Ziel der laufenden Böe
    uint32_t gustWait;  // Proben bis zum nächsten Böen-Ziel
    int32_t bodyLp, bodyLp2; // Tiefpässe des Windrauschens
    int32_t leafLp;     // Tiefpass für den Hochpass der Blätter
    int32_t leafSoft;   // Tiefpass über den Blättern (weich)
    int32_t flutter;    // schnelles Flattern der Blätter (Tiefpass über Rauschen)
};

// Eine Stimme eines angeschlagenen Instruments (Klangschale, Kalimba, Windspiel): bis zu 4 Teiltöne mit eigener
// Hüllkurve; Abklingen je Teilton steht im Instrument (SynthModal::decay8)
#define SYNTH_MODE_PARTIALS 4
#define SYNTH_MODE_VOICES 6
struct SynthModeVoice {
    uint32_t phase[SYNTH_MODE_PARTIALS];
    uint32_t inc[SYNTH_MODE_PARTIALS];
    int32_t env[SYNTH_MODE_PARTIALS]; // Q31, 0 = still
    uint16_t attack;  // Proben seit dem Anschlag (weicher Einsatz)
    uint16_t release; // > 0: blendet aus (verdrängt)
};

// Zustand der angeschlagenen Instrumente
struct SynthModal {
    SynthModeVoice v[SYNTH_MODE_VOICES];
    int32_t decay8[SYNTH_MODE_PARTIALS]; // Abklingfaktor je 8 Proben (Q31) je Teilton
    uint16_t attackLen;  // Einsatz in Proben (Schlägel weich/hart)
    uint32_t wait;       // Proben bis zum nächsten Anschlag
    uint32_t beat;       // Kalimba: Proben je Schlag
    uint8_t left;        // Kalimba: Töne der laufenden Phrase
    uint8_t note;        // zuletzt gespielter Ton (Index)
    uint8_t tick;        // alle 8 Proben Hüllkurven fortschreiben
    int32_t pluck;       // Kalimba: Zupfgeräusch, Hüllkurve (Q15)
    int32_t pluckLp;     // … dessen Tiefpass
    int32_t gust;        // Windspiel: Windstärke (Q15, geglättet)
    int32_t gustTarget;  // … Ziel der laufenden Böe
    uint32_t gustWait;   // … Proben bis zum nächsten Böen-Ziel
};

// Zustand eines laufenden Klangs. Felder nur, wenn ein Klang sie braucht.
struct SynthState {
    uint8_t sound;        // Klang-Nummer (audio_sounds.h)
    uint32_t rng;         // Zufallszahl (xorshift32; gleicher Startwert → gleiche Ausgabe)
    // Sanfter Ton
    uint32_t phase1;      // Phase Grundton (32 Bit = eine Schwingung)
    uint32_t phase2;      // Phase Oberton
    uint32_t inc1, inc2;  // Phasenschritt je Probe (einmal in synthInit berechnet)
    int32_t env;          // Hüllkurve Q31 (2^31 − 1 = voll)
    uint32_t sampleCount; // Proben seit dem letzten Anschlag
    // Rosa Rauschen (Regen)
    int32_t pinkRows[SYNTH_PINK_ROWS];
    int32_t pinkSum;      // Summe der Zeilen
    uint32_t pinkCount;   // Probenzähler; die Zeile ctz(Zähler) wird neu ausgewürfelt
    // Wellen
    SynthWave waves[2];
    // Regen (auch im Gewitter)
    int32_t rainLp;       // Tiefpass über dem Rosa-Rauschen
    int32_t rainLp2;      // zweiter Tiefpass (weicher)
    SynthDrop drops[SYNTH_RAIN_DROPS];
    // Gewitter
    SynthThunder thunder;
    // Handpan
    SynthHandpan pan;
    // Wind in Blättern
    SynthWind wind;
    // Klangschale, Kalimba, Windspiel
    SynthModal modal;
};

// Füllt Sinustabelle und Handpan-Tabellen (einmalig). Kostet auf dem ESP32-C3 ≈ 100 ms Gleitkomma in Software —
// deshalb beim Start in initAudio() aufrufen, nicht erst beim ersten Ton (lief I²S schon, gab es Aussetzer).
void synthPrepareTables();

// Setzt den Zustand für einen Klang auf Anfang (ruft synthPrepareTables(), falls noch nicht geschehen)
void synthInit(SynthState& s, uint8_t sound, uint32_t seed);


// Füllt n Mono-Proben (±32767). SOUND_OFF und unbekannte Klänge liefern Stille.
void synthRender(SynthState& s, int16_t* out, int n);

#endif // AUDIO_SYNTH_H
