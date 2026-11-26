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

#define MAX_TSF_ENTRIES 24 // so viele Router merkt sich der TSF-Fallback (je Router ein Eintrag)

// TSF-Bezugspunkt eines Routers: Zählerstand und Uhrzeit zum selben Moment (32 Byte, liegt binär im NVS).
// Platzsparend: Zählerstand 48 Bit (≈ 8,9 Jahre Router-Laufzeit), Uhrzeit in ms ab 2020 in 40 Bit (bis 2054),
// vom Router nur die letzten 3 Bytes der BSSID (die ersten 3 nennen nur den Hersteller; zwei Router mit gleichen
// letzten 3 Bytes sind in Reichweite sehr unwahrscheinlich, und ein Fehlgriff fiele als Ausreißer > 30 s raus).
// Damit die ms-Uhrzeit nichts an Genauigkeit kostet, wird beim Speichern der Zählerstand um denselben
// Rundungsrest (< 1 ms) mitverschoben: Das Paar bleibt ein exakter Punkt auf der Zähler-Zeit-Geraden.
// Setzen nur über tsfInitEntry()/tsfSetRef(), Lesen der Uhrzeit über tsfUnixUs() (tsf_math.h).
// gen = Herkunft der Uhrzeit: 0 = direkt aus NTP (genauester Anker), n > 0 = aus einer TSF-Berechnung
// neu basiert, die Bezüge der Generation n−1 (oder besser) benutzt hat (höchstens TSF_GEN_MAX).
// Gangkorrektur: drift = wie viel schneller (+) oder langsamer (−) der Router-Zähler gegenüber echter Zeit
// läuft, in Schritten von 10 ppb (Milliardstel). Gemessen zwischen zwei NTP-Snapshots (Messpunkt, ≥ 2 h).
// Der Messpunkt steht als Abstand zum Bezug drin (rate_*): spart gegenüber zwei absoluten Werten 8 Byte.
// Zugriffe auf Gang und Messpunkt nur über die Funktionen in tsf_math.h (Einheiten, „unbekannt“).
#define TSF_DRIFT_HIST 3          // so viele Gangmessungen je Router bleiben gespeichert (Stabilität beobachten)
#define TSF_DRIFT_STEP_PPB 10     // Einheit von drift/drift_hist: 10 ppb (≈ 0,9 ms pro Tag)
#define TSF_DRIFT16_UNKNOWN INT16_MIN // drift/drift_hist: noch nicht gemessen bzw. leer
#define TSF_RATE_NONE UINT32_MAX  // rate_span: kein gültiger Messpunkt (z. B. nach Router-Neustart)
#define TSF_RATE_UNIT_US 2        // Einheit von rate_span: 2 µs (reicht bis 2,4 h; gespeichert wird höchstens 2 h)
#define TSF_GEN_MAX 15            // gen hat 4 Bit
#define TSF_MAX_US ((1ULL << 48) - 1000) // größter speicherbarer Zählerstand (48 Bit, Platz für die ms-Rundung)
#define TSF_UNIX_BASE_MS 1577836800000ULL // 2020-01-01: Nullpunkt von unix_ms

struct TsfEntry {
    uint64_t tsf_us   : 48; // TSF-Zählerstand beim Bezug (Mikrosekunden) = Laufzeit des Routers
    uint8_t  channel  : 4;  // Funkkanal beim letzten Empfang (1–14): dort sucht der Fallback zuerst
    uint8_t  gen      : 4;  // Generation (siehe oben), 0–TSF_GEN_MAX
    int8_t   rssi;          // Empfangsstärke bei der Messung (dBm)
    uint64_t unix_ms  : 40; // Unix-Zeit beim Bezug in ms ab TSF_UNIX_BASE_MS (lesen mit tsfUnixUs())
    uint64_t bssid_id : 24; // Kennung des Routers: letzte 3 Bytes einer seiner BSSIDs (tsfBssidId())
    uint32_t rate_span;     // Messpunkt liegt so viele TSF_RATE_UNIT_US vor dem Bezug (0 = der Bezug selbst); TSF_RATE_NONE = keiner
    int32_t  rate_dev_us;   // Zählerlauf minus Zeitspanne vom Messpunkt bis zum Bezug (µs)
    int16_t  drift;         // Gang in TSF_DRIFT_STEP_PPB; TSF_DRIFT16_UNKNOWN = noch nicht gemessen
    int16_t  drift_hist[TSF_DRIFT_HIST]; // letzte gemessene Gänge, neueste zuerst; TSF_DRIFT16_UNKNOWN = leer
};
static_assert(sizeof(TsfEntry) == 32, "TsfEntry liegt binär im NVS: Größe bewusst ändern (neuer NVS-Schlüssel)");

// Ergebnis des Genauigkeitstests beim letzten Snapshot (TSF-Uhrzeit aus den alten Bezügen gegen NTP).
// Liegt als Anhang hinter den TsfEntry-Einträgen im selben NVS-Wert ("tsfData6"), damit es Deep Sleep und
// Stromausfall übersteht; ein Wert ohne Anhang (Länge durch 32 teilbar) heißt: noch kein Test.
// Die Zeit des letzten Snapshots braucht keinen Platz: Sie ist der neueste NTP-Bezug (gen 0) der Liste.
struct TsfCheck {
    uint32_t errMs; // so weit hätte der Fallback danebengelegen (Median der Router, ohne Ausreißer)
    uint32_t spanS; // mittleres Alter der verglichenen Bezüge (s)
    uint8_t  aps;   // Anzahl verglichener Router (0 = noch kein Test)
    uint8_t  pad[3];
};
static_assert(sizeof(TsfCheck) == 12 && sizeof(TsfCheck) % sizeof(TsfEntry) != 0,
              "TsfCheck wird an der Länge des NVS-Werts erkannt: darf kein Vielfaches von TsfEntry sein");


#endif // LAMP_MODEL_H
