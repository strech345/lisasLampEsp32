#ifndef TSF_MATH_H
#define TSF_MATH_H
// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks (ohne Arduino, auf dem Rechner testbar: test/native).

#include <stdint.h>
#include "lamp_model.h"

#define TSF_DRIFT_MIN_SPAN_US (2ULL * 3600ULL * 1000000ULL) // Gang erst ab 2 h Abstand messen (NTP-Schwankung ~ms)
#define TSF_DRIFT_MAX_PPB 200000                              // > 200 ppm ist kein plausibler Quarz → verwerfen

// Uhrzeit (µs) beim Empfang eines Beacons mit Zählerstand tsfNow, gerechnet aus dem Bezugspunkt e.
// Mit bekannter Gangabweichung wird die Zählerdifferenz auf echte Zeit umgerechnet (Gangkorrektur).
// Voraussetzung: tsfNow >= e.tsf_us (sonst wurde der AP neu gestartet).
uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow);

// Gangmessung beim Snapshot eines schon bekannten APs: neu = frischer NTP-Bezugspunkt (rate_* = er selbst,
// Gang unbekannt), alt = gespeicherter Eintrag. Übernimmt Gang und Verlauf von alt; mit Messpunkt ≥ 2 h
// zurück und ohne AP-Neustart wird der Gang gemessen und mit dem bisherigen gemittelt. Zu kurzer Abstand:
// alter Messpunkt bleibt. Rückgabe true = neue Messung (measuredPpb, spanUs gesetzt, z. B. fürs Protokoll).
bool tsfUpdateDrift(const TsfEntry& old, TsfEntry& neu, int64_t* measuredPpb, uint64_t* spanUs);

#endif // TSF_MATH_H
