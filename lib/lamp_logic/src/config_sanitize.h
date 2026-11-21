#ifndef CONFIG_SANITIZE_H
#define CONFIG_SANITIZE_H
// Plausibilisierung der gespeicherten Lampen-Konfiguration (ohne Arduino, getestet in test/native).
// Kein Umbau alter Formate — nur unmögliche Werte auf sichere Werte klemmen (z. B. nach einem Speicherfehler
// oder halb geschriebenen NVS-Eintrag), damit kein Modul mit kaputten Indizes oder Bereichen arbeitet.

#include "lamp_model.h"

// Korrigiert config an Ort und Stelle; true = es wurde etwas geändert.
// Regeln: 1–6 Szenen (0 → eine Neutralweiß-Szene), Farbe 0–4, Animation 0–2, aktive Szene vorhanden,
// Helligkeit 0–7, Wecker mit unmöglichen Werten (Tag > 7, Stunde > 23, Minute > 59, ungültiges Datum) →
// leerer Platz, Dauern 1–1440 min (sonst 30), Animationsgeschwindigkeit ≥ 10 (sonst 200).
bool sanitizeFullConfig(FullConfig& config);

#endif // CONFIG_SANITIZE_H
