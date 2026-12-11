#pragma once
// Klang je Lampenmodus: entscheidet in loop(), ob und welcher Klang spielen soll (Vorrang Wecker > Gute Nacht >
// Szene), und schickt nur bei einer Änderung Befehle an den Audio-Task (audio.cpp). Aufbau: doc/audio.md.
#include "types.h"

// Einmal je loop()-Durchlauf nach updateLed() aufrufen. Grundzustand (ohne Hinweis-Überlagerung) Wecker → alarmScene.sound,
// Gute Nacht → goodNightScene.sound, Normalbetrieb/Systemwarnung mit Helligkeit > 0 → Klang der aktiven Szene.
void audioControlLoop(const LightConfig& config, const SystemSettings& settings);

// Vorschau beim Ziehen eines Lautstärke-Punkts im Diagramm (web_commands.cpp): Klang und Ansagen mit der Lautstärke
// der Kurven-Stufe 0–7 statt der des Zustands; -1 = keine Vorschau
void audioControlPreviewLevel(int8_t level);
