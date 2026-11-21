#ifndef LAMP_MODEL_H
#define LAMP_MODEL_H
// Gemeinsame Datenstrukturen ohne Arduino-Abhängigkeit: Lampen-Konfiguration (Szenen, Wecker) und
// TSF-Bezugspunkte.
// Werden von der Firmware (über types.h) und von den Host-Tests (test/native) genutzt.
// Achtung: FullConfig (mit Alarm) liegt binär im NVS — Größe/Reihenfolge nicht ändern (Reset beim Update).

#include <stdint.h>

// Ein Wecker-Eintrag: wöchentlich (Wochentag) oder einmalig (Datum), Uhrzeit, aktiv/inaktiv.
// Ein Platz ist belegt, wenn day > 0 (wöchentlich) oder once (einmalig).
struct Alarm {
    uint8_t day;    // wöchentlich: 1–7 (Montag–Sonntag); 0 = kein wöchentlicher Wecker
    uint8_t hour;
    uint8_t minute;
    bool active;
    bool once;          // true = einmaliger Termin am Datum unten (day wird ignoriert)
    uint8_t onceDay;       // 1–31
    uint8_t onceMonth;     // 1–12
    uint16_t onceYear;  // z. B. 2026
};

#define MAX_ALARMS 16

// Farbe als 3 Byte (Rot, Grün, Blau)
struct RGB {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

// Ein Szene: Lichtfarbe + Animation (in der Weboberfläche anlegbar, per Drücken + Drehen wählbar)
struct LightSet {
    uint8_t colorMode;     // 0=Kaltweiß, 1=Neutralweiß, 2=Warmweiß, 3=Eigene Farbe, 4=Kerzenlicht
    uint8_t animationMode; // 0=Statisch, 1=Atmen, 2=Flamme
    RGB color;          // nur bei colorMode 3 (Eigene Farbe)
};

#define MAX_LIGHT_SETS 6

// Vollständige Lampen-Konfiguration (wird im Flash gespeichert)
struct FullConfig {
    LightSet sets[MAX_LIGHT_SETS];
    uint8_t setCount;  // Anzahl angelegter Sets (1–MAX_LIGHT_SETS)
    uint8_t activeSet; // Index des aktiven Sets (0 … setCount-1)
    uint8_t brightnessMode;
    Alarm alarms[MAX_ALARMS];
    uint16_t goodNightDuration; // Dauer Gute-Nacht-Modus in Minuten
    uint16_t alarmDuration;     // Dauer Weckalarm in Minuten
    uint16_t animationSpeed;
};

#define MAX_TSF_ENTRIES 16

// TSF-Bezugspunkt eines Access Points: Zählerstand und Uhrzeit zum selben Moment.
// gen = Herkunft der Uhrzeit: 0 = direkt aus NTP (genauester Anker), n > 0 = aus einer TSF-Berechnung
// neu basiert, die Bezüge der Generation n−1 (oder besser) benutzt hat. Damit lassen sich abgeleitete
// Bezüge von NTP-Ankern trennen, und Fehler addieren sich nicht unbemerkt über mehrere Berechnungen.
// Gangkorrektur: drift_ppb = wie viel schneller (+) oder langsamer (−) der AP-Zähler gegenüber echter Zeit
// läuft, in Milliardstel. Gemessen zwischen zwei NTP-Snapshots (Messpunkt rate_*, Abstand ≥ 2 h).
#define TSF_DRIFT_UNKNOWN INT32_MIN
#define TSF_DRIFT_HIST 4 // so viele Gangmessungen je AP bleiben gespeichert (zur Beobachtung der Stabilität)

struct TsfEntry {
    uint8_t  bssid[6];
    uint64_t tsf_us;       // TSF-Wert zum Messzeitpunkt (Mikrosekunden)
    uint64_t unix_us;      // Unix-Zeit zum Messzeitpunkt (Mikrosekunden)
    int8_t   rssi;         // Empfangsstärke bei der Messung (dBm)
    uint8_t  gen;          // Generation (siehe oben)
    int32_t  drift_ppb;    // Gangabweichung des AP-Zählers; TSF_DRIFT_UNKNOWN = noch nicht gemessen
    uint64_t rate_tsf_us;  // NTP-Messpunkt für die nächste Gangmessung: Zählerstand …
    uint64_t rate_unix_us; // … und Unix-Zeit dazu; 0 = kein gültiger Messpunkt (z. B. nach AP-Neustart)
    int32_t  drift_hist[TSF_DRIFT_HIST]; // letzte gemessene Gänge (ppb), neueste zuerst; TSF_DRIFT_UNKNOWN = leer
};


#endif // LAMP_MODEL_H
