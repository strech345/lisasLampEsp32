#pragma once
// Lautsprecher (MAX98357A an G5–G7): I²S-Treiber, Audio-Task und Befehls-Queue.
// Alle Funktionen sind threadsicher — sie legen nur einen Befehl in die Queue; der Audio-Task rechnet die Proben
// (lib/lamp_logic/src/audio_synth.cpp) und schreibt sie per I²S. I²S und die Pins werden erst beim ersten Ton
// angefasst und nach dem Stoppen wieder freigegeben (Pins dann Ausgang LOW = Verstärker stumm).
// Aufbau und Messwerte: doc/plan-lautsprecher.md (P1.2).
#include <stdint.h>
#include "types.h"

// Queue und Task anlegen (nach initRdsClock). settings: speakerOn/rdsClockEnabled entscheiden, wem die Pins gehören.
void initAudio(const SystemSettings* settings);
// Klang starten (audio_sounds.h) mit der eingestellten Lautstärke (volume · Grenze aus speaker4Ohm/speakerPower,
// lib/lamp_logic/src/audio_gain.h); blendet über fadeInMs ein (mindestens 10 ms). Tut nichts, wenn RDS an ist.
// Liefert false, wenn der Klang nicht gestartet wurde (RDS an, unbekannter Klang, Queue voll).
bool audioPlay(uint8_t sound, uint32_t fadeInMs);
// Ein Bereich der Partition „audio“ (Paketfolge eines Ansage-Bausteins: uint16 Länge + Opus-Paket …, Ende 0)
#define AUDIO_CLIP_MAX 4 // Bausteine je Ansage höchstens
struct AudioClipRange {
    uint32_t offset; // ab Partitionsanfang
    uint32_t length;
};
// Spielt Ansage-Bausteine nacheinander (80 ms Pause) mit der eingestellten Lautstärke · volumeQ12/4096. Ein laufender
// Klang blendet dafür kurz aus (die Szenen-Steuerung startet ihn danach neu). false bei RDS an, ohne Partition oder
// wenn schon eine Ansage wartet.
bool audioPlayClips(const AudioClipRange* ranges, uint8_t count, uint16_t volumeQ12);
// Prototyp P4.1: spielt den eingebauten Opus-Testclip (src/opus_test_clip.h, erzeugt von
// scripts/make_opus_test_clip.py) und loggt Rechenzeit, Heap und Stack. false, wenn der Clip nicht eingebaut ist,
// RDS an ist oder schon ein Ton läuft.
bool audioOpusTest();
// Klang beenden: über fadeOutMs ausblenden (mindestens 10 ms), 100 ms Stille, dann I²S aus und Pins LOW.
// Eine geänderte Lautstärke wirkt auch während eines Tons (Übergang 300 ms).
void audioStop(uint32_t fadeOutMs);
// true, solange ein Ton läuft oder ansteht (auch beim Ausklingen) — dann kein Deep Sleep
bool isAudioBusy();
// Klang, der gerade läuft (SOUND_OFF = keiner)
uint8_t audioCurrentSound();
// Unterläufe seit dem Start: der DMA-Puffer lief leer, bevor neue Proben kamen (hörbar als Aussetzer)
uint32_t audioUnderruns();
// Größe des Ansage-Bereichs im Flash (Partition „audio“, partitions.csv) in Byte; 0 = fehlt
uint32_t audioPackPartitionSize();
// Vor dem Deep Sleep: Ton beenden und G5–G7 als Ausgang LOW einfrieren (nur bei eingeschaltetem Lautsprecher,
// sonst gehören die Pins RDS). Gelöst wird der Hold in initAudio().
void audioPrepareDeepSleep();
