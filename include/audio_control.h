#pragma once
// Klang je Szene: entscheidet in loop(), ob und welcher Klang spielen soll, und schickt nur bei einer Änderung
// einen Befehl an den Audio-Task (audio.cpp). Aufbau: doc/audio.md → „Klang je Szene“.
#include "types.h"

// Einmal je loop()-Durchlauf nach updateLed() aufrufen.
// Ein Klang spielt, wenn der Lautsprecher an ist, die Lampe im Grundzustand (ohne Hinweis-Überlagerung) normal oder
// mit Systemwarnung leuchtet (Helligkeit > 0) und die aktive Szene einen Klang hat.
void audioControlLoop(const FullConfig& config, const SystemSettings& settings);
