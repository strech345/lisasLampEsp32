#pragma once
// Klang je Lampenmodus: entscheidet in loop(), ob und welcher Klang spielen soll (Vorrang Wecker > Gute Nacht >
// Szene), und schickt nur bei einer Änderung Befehle an den Audio-Task (audio.cpp). Aufbau: doc/audio.md.
#include "types.h"

// Einmal je loop()-Durchlauf nach updateLed() aufrufen. Grundzustand (ohne Hinweis-Überlagerung) Wecker → alarmSound,
// Gute Nacht → goodNightSound, Normalbetrieb/Systemwarnung mit Helligkeit > 0 → Klang der aktiven Szene.
void audioControlLoop(const FullConfig& config, const SystemSettings& settings);
