#ifndef AUDIO_SOUNDS_H
#define AUDIO_SOUNDS_H
// Klang-Nummern und Abtastrate des Lautsprechers (ohne Arduino, auf dem Rechner testbar: test/native).
//
// Nummern 0 … 15 (4 Bit in der Konfiguration). Neu nummeriert am 04.12.2026 (Rauschen, Lieder entfernt).
// Die Weboberfläche nennt die Klänge "sound.<nr>" in de.js/en.js. Liste: doc/plan-lautsprecher.md → 3.1.

#define SOUND_OFF 0     // Aus
#define SOUND_WAVES 1   // Wellen
#define SOUND_RAIN 2    // Regen
#define SOUND_STORM 3   // Gewitter (Regen + fernes Donnergrollen)
#define SOUND_HANDPAN 4 // Handpan (ruhige Melodie in D-Kurd, mit den Fingern gespielt)
#define SOUND_WIND 5    // Sturm unter einem Baum (Wind in Böen, raschelnde Blätter)
// Angeschlagene Instrumente (audio_synth.cpp, „Modal“-Stimmen):
#define SOUND_BOWL 6    // Klangschale: lang ausklingend, schwebend, alle 12–20 s angeschlagen
#define SOUND_KALIMBA 7 // Kalimba: gezupfte, ruhige Melodie in C-Pentatonik
#define SOUND_CHIMES 8  // Windspiel: Röhren, vom Wind in Böen angestoßen (12–17 Anschläge je Minute)
#define SOUND_COUNT 9   // höchste wählbare Nummer + 1
// Nur intern (nicht wählbar, nicht gespeichert): Probeton „Sanfter Ton“ für /speaker_test
#define SOUND_CHIME 15

#define AUDIO_SAMPLE_RATE 24000 // Proben pro Sekunde, 16 bit, mono (L = R)

#endif // AUDIO_SOUNDS_H
