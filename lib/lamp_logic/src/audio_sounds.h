#ifndef AUDIO_SOUNDS_H
#define AUDIO_SOUNDS_H
// Klang-Nummern und Abtastrate des Lautsprechers (ohne Arduino, auf dem Rechner testbar: test/native).
//
// REGEL wie bei den Ereignistypen: Nummern NIE ändern, nur anhängen (4 Bit → höchstens 16 Klänge).
// Die Weboberfläche nennt die Klänge "sound.<nr>" in de.js/en.js. Liste: doc/plan-lautsprecher.md → 3.1.

#define SOUND_OFF 0   // Aus
#define SOUND_CHIME 1      // Sanfter Ton (auch Probeton)
#define SOUND_PINK_NOISE 2 // Rauschen (rosa)
#define SOUND_WAVES 3      // Wellen
#define SOUND_RAIN 4       // Regen
#define SOUND_STORM 5      // Gewitter (Regen + fernes Donnergrollen)
#define SOUND_HANDPAN 6    // Handpan (ruhige Melodie in D-Kurd, mit den Fingern gespielt)
#define SOUND_WIND 7       // Sturm unter einem Baum (Wind in Böen, raschelnde Blätter)
// Melodien (audio_melody.cpp): Notentext, wiederholt mit Pause
#define SOUND_LULLABY 8        // Brahms: Wiegenlied (Spieluhr)
#define SOUND_MORNING 9        // Grieg: Morgenstimmung (Flöte)
#define SOUND_STAR 10          // Funkel, funkel, kleiner Stern (Spieluhr)
#define SOUND_JOY 11           // Beethoven: Ode an die Freude (Glocke)
#define SOUND_MELODY_CUSTOM 12 // Eigenes Stück (Notentext aus FullConfig.melody)
#define SOUND_COUNT 13     // höchste vergebene Nummer + 1
// Nur intern (nicht wählbar, nicht gespeichert): Notentext aus dem Editor probehören (audioPlayMelodyPreview)
#define SOUND_MELODY_PREVIEW 15

#define AUDIO_SAMPLE_RATE 24000 // Proben pro Sekunde, 16 bit, mono (L = R)

#endif // AUDIO_SOUNDS_H
