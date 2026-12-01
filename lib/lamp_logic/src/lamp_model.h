#ifndef LAMP_MODEL_H
#define LAMP_MODEL_H
// Gemeinsame Datenstrukturen ohne Arduino-Abhängigkeit: Lampen-Konfiguration (Szenen, Wecker) und
// TSF-Bezugspunkte.
// Werden von der Firmware (über types.h) und von den Host-Tests (test/native) genutzt.
// Achtung: FullConfig (mit Alarm) liegt binär im NVS — Größe/Reihenfolge nicht ändern (Reset beim Update).

#include "audio_melody.h" // MELODY_TEXT_MAX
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

// Eine Szene: Lichtfarbe + Animation + Klang (in der Weboberfläche anlegbar, per Drücken + Drehen wählbar).
// animationMode und sound teilen sich ein Byte (Bitfelder): Die Szene bleibt 5 Byte groß, gespeicherte Szenen
// von vorher lesen sich unverändert (sound im oberen Halbbyte war 0). Bitfelder haben keine Adresse — für
// Referenzen einen Zwischenwert nehmen.
struct LightSet {
    uint8_t colorMode;         // 0=Kaltweiß, 1=Neutralweiß, 2=Warmweiß, 3=Eigene Farbe, 4=Kerzenlicht
    uint8_t animationMode : 4; // 0=Statisch, 1=Atmen, 2=Flamme
    uint8_t sound         : 4; // Klang der Szene (audio_sounds.h), SOUND_OFF = keiner
    RGB color;                 // nur bei colorMode 3 (Eigene Farbe)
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
    // Klang je Modus (audio_sounds.h, SOUND_OFF = keiner); Lautstärke ist die eine aus den Systemeinstellungen
    uint8_t alarmSound     : 4; // Wecker: blendet über 70 % der Weckdauer ein
    uint8_t goodNightSound : 4; // Gute Nacht: blendet über die Gute-Nacht-Dauer aus
    uint8_t alarmAnnounceMin;   // Wecker: „Aufstehen“ + Uhrzeit ansagen nach so vielen Minuten (0 = aus, 1–60)
    char melody[MELODY_TEXT_MAX]; // eigenes Stück (SOUND_MELODY_CUSTOM) als Notentext, audio_melody.h; mit 0 am Ende
};

#define MAX_TSF_ENTRIES 24 // so viele Router merkt sich der TSF-Fallback (je Router ein Eintrag)

// TSF-Bezugspunkt eines Routers mit Gang-Schätzung (32 Byte, liegt binär im NVS "tsfData7").
// Erste 16 Byte: Zählerstand und Uhrzeit zum selben Moment. Platzsparend: Zählerstand 48 Bit (≈ 8,9 Jahre
// Router-Laufzeit), Uhrzeit in ms ab 2020 in 40 Bit (bis 2054), vom Router nur die letzten 3 Bytes der BSSID.
// Damit die ms-Uhrzeit nichts an Genauigkeit kostet, wird beim Speichern der Zählerstand um denselben
// Rundungsrest (< 1 ms) mitverschoben: Das Paar bleibt ein exakter Punkt auf der Zähler-Zeit-Geraden.
// gen = Herkunft der Uhrzeit: 0 = aus NTP (gefiltert), n > 0 = aus einer TSF-Berechnung neu basiert, die
// Bezüge der Generation n−1 (oder besser) benutzt hat (höchstens TSF_GEN_MAX).
// Zweite 16 Byte: Zustand des Kalman-Filters je Router (doc/plan-gangmessung.md, tsfKalmanStep() in tsf_math.h):
// Phase (= Zählerstand − Uhrzeit, steckt im Bezug), Gang und deren Unsicherheit, dazu die Prüfzustände für
// Gangänderungen (CUSUM) und verworfene Messungen. Zugriffe nur über die Funktionen in tsf_math.h.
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
    int32_t  drift_cppb;    // Gang in 0,01 ppb: + = Zähler läuft schneller als die echte Zeit
    uint16_t sd_phase;      // Unsicherheit der Phase (Wurzel der Varianz), logarithmisch kodiert
    uint16_t sd_drift;      // Unsicherheit des Gangs, logarithmisch kodiert
    int8_t   rho;           // Korrelation Phase/Gang × 127
    uint8_t  cusum_p;       // CUSUM der Innovationen nach oben (0,1er-Schritte)
    uint8_t  cusum_n;       // CUSUM nach unten
    uint8_t  rej_n;         // so viele Messungen in Folge verworfen
    uint16_t rej_min;       // erste davon: Minuten nach dem Bezug ...
    int16_t  rej_ms;        // ... und ihre Abweichung von der Vorhersage (ms)
};
static_assert(sizeof(TsfEntry) == 32, "TsfEntry liegt binär im NVS: Größe bewusst ändern (neuer NVS-Schlüssel)");

// Zusammenfassung nach dem letzten NTP-Snapshot. Liegt als Anhang hinter den TsfEntry-Einträgen im selben NVS-Wert
// ("tsfData7"), damit es Deep Sleep und Stromausfall übersteht; ohne Anhang (Länge durch 32 teilbar): noch keine.
// Die Zeit des letzten Snapshots braucht keinen Platz: Sie ist der neueste NTP-Bezug (gen 0) der Liste.
struct TsfCheck {
    uint32_t reachS;   // so lange reicht TSF ab dem Snapshot, bis die Uhr um TSF_REACH_ERR_S danebenliegen kann (s)
    uint16_t nisX100;  // Ehrlichkeit des Modells: geglättetes Mittel von ν²/S × 100 (≈ 100 = Annahmen stimmen)
    uint8_t  aps;      // Router mit bekanntem Gang, aus denen die Reichweite stammt (0 = noch keine)
    uint8_t  pad;
};
static_assert(sizeof(TsfCheck) == 8 && sizeof(TsfCheck) % sizeof(TsfEntry) != 0,
              "TsfCheck wird an der Länge des NVS-Werts erkannt: darf kein Vielfaches von TsfEntry sein");


#endif // LAMP_MODEL_H
