#ifndef CONFIG_SANITIZE_H
#define CONFIG_SANITIZE_H
// Plausibilisierung von Licht und Weckzeiten nach dem Laden (ohne Arduino, getestet in test/native).
// Kein Umbau alter Formate — nur unmögliche Werte auf sichere Werte klemmen (z. B. nach einem Speicherfehler
// oder halb geschriebenen NVS-Eintrag), damit kein Modul mit kaputten Indizes oder Bereichen arbeitet.

#include "lamp_model.h"

// Korrigiert an Ort und Stelle; true = es wurde etwas geändert.
// Licht: 1–6 Szenen (0 → eine Neutralweiß-Szene), Farbe 0–4, Animation 0–2, Klang gültig, aktive Szene
// vorhanden, Helligkeit 0–7.
bool sanitizeLightConfig(LightConfig& config);
// Weckzeiten: Plätze mit unmöglichen Werten (Tag > 7, Stunde > 23, Minute > 59, ungültiges Datum) → leer.
bool sanitizeAlarmConfig(AlarmConfig& config);

#endif // CONFIG_SANITIZE_H
