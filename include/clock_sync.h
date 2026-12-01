#ifndef CLOCK_SYNC_H
#define CLOCK_SYNC_H
// Zeitpunkte der letzten Uhr-Abgleiche je Quelle und geschätzte Genauigkeit der Uhr (für den Systemmonitor).
// Absolut: NTP (Internet), RDS (UKW-Radio) und die Uhrzeit des verbundenen Geräts (Knopf in der
// Weboberfläche) liefern die echte Uhrzeit.
// Relativ: TSF rechnet die Uhrzeit aus den Beacon-Zählern bekannter WLANs hoch.
// Die Werte liegen im RTC_NOINIT-Speicher: Sie überstehen Deep Sleep, Neustart, Watchdog und Absturz
// (die Systemzeit läuft dabei weiter), nicht aber einen Stromausfall.

#include <Arduino.h>
#include <ArduinoJson.h>

enum ClockSyncSource : uint8_t { CLOCK_SYNC_NTP = 0, CLOCK_SYNC_RDS = 1, CLOCK_SYNC_TSF = 2, CLOCK_SYNC_CLIENT = 3 };
#define CLOCK_SYNC_SOURCES 4

// Worauf sich die Uhrzeit gerade stützt (jüngster Abgleich seit dem Einschalten)
enum ClockRef : uint8_t {
    CLOCK_REF_NTP = 0,
    CLOCK_REF_RDS = 1,
    CLOCK_REF_TSF = 2,
    CLOCK_REF_CLIENT = 3, // Uhrzeit des verbundenen Geräts (Browser) übernommen
    CLOCK_REF_NVS = 4,    // noch kein Abgleich seit dem Einschalten: Stand vor dem Stromausfall aus dem NVS
    CLOCK_REF_NONE = 5,   // Uhrzeit unbekannt (vor 2020)
};

// Grob geschätzte Grundfehler direkt nach dem Abgleich (ms)
#define CLOCK_BASE_ERR_NTP_MS 50   // NTP übers WLAN: halbe Laufzeit + Schwankung, meist deutlich besser
#define CLOCK_BASE_ERR_RDS_MS 1000 // RDS-CT: Minutenpaket, Sekunden auf 0 gesetzt; Sender liegen oft daneben
#define CLOCK_BASE_ERR_CLIENT_MS 500 // Gerät: dessen Uhr (meist per NTP gestellt) + Laufzeit der Anfrage
// Gang der Systemuhr im Wachbetrieb (Hauptquarz 40 MHz) in ppm; im Deep Sleep gilt der RTC-Takt (sleep_manager)
#define CLOCK_AWAKE_PPM 20

// Stand der Uhr für den Systemmonitor
struct ClockState {
    ClockRef ref;   // Bezug der Uhrzeit
    time_t refAt;   // Zeitpunkt dieses Abgleichs (Unix-Sekunden); 0 bei NVS/NONE
    uint8_t refGen; // nur TSF: Generation der verwendeten Bezüge (0 = NTP-Anker)
    long errMs;     // geschätzte größte Abweichung jetzt (ms); -1 = unbekannt
};

// In setup() direkt nach initClock(): nach dem Einschalten (oder wenn die Uhr zurückgesprungen ist) alle
// Zeitpunkte und den Fehlerzähler auf 0 setzen, sonst die Werte der vorigen Laufzeit übernehmen und die
// Schlafdauer eines Deep Sleeps in die Fehlerschätzung einrechnen
void initClockSync();

// Gescheiterte Abgleiche seit dem Einschalten, solange noch keine Quelle die Uhr gestellt hat
// (Backoff in nextSyncIntervalMs); ein erfolgreicher Abgleich setzt den Zähler zurück
uint8_t clockSyncFailsSincePowerOn();
void noteClockSyncFailed();

// Direkt nach settimeofday() aufrufen: merkt sich die (neue) Uhrzeit als Zeitpunkt des Abgleichs,
// die Quelle als Bezug der Uhr und deren Grundfehler (ms). gen: nur TSF, Generation der Bezüge.
void noteClockSync(ClockSyncSource source, uint32_t baseErrMs, uint8_t gen = 0);
// Uhrzeit des verbundenen Geräts übernehmen (nur aus loop()): unixMs = Date.now() des Browsers,
// receivedMonoUs = esp_timer_get_time() beim Empfang der Anfrage (die Wartezeit bis loop() wird aufgeschlagen).
// false bei unplausibler Zeit (vor 2020 oder nach 2100).
bool setClockFromClient(int64_t unixMs, int64_t receivedMonoUs);
// Direkt vor esp_deep_sleep_start(): Beginn und Takt-Genauigkeit (ppm) des Schlafs merken
void noteDeepSleepStart(uint32_t rtcPpm);
// Zeitpunkt (Unix-Sekunden) des letzten Abgleichs dieser Quelle; 0 = seit dem Einschalten noch nie
time_t lastClockSyncAt(ClockSyncSource source);
// true, wenn seit dem Einschalten mindestens eine Quelle die Uhr gestellt hat. false = die Uhrzeit stammt
// nur aus dem NVS (Stand vor dem Stromausfall) oder ist unbekannt → Zeitabgleich bald wiederholen.
bool clockSyncedSincePowerOn();
// Bezug der Uhr, seit wann und geschätzte Abweichung jetzt (Grundfehler + Gang wach/Schlaf seitdem)
ClockState getClockState();

// Füllt das "clock"-Objekt für /get_system_info: now, ntpAt, rdsAt, tsfAt (Unix-Sekunden, 0 = noch nie),
// clientAt, ref ("ntp"/"rds"/"tsf"/"client"/"nvs"/"none"), refAt, refGen, errMs (-1 = unbekannt), lastSyncOk, staActive,
// nextSyncInMs (0 = läuft gerade, -1 = kein Heimnetz), rdsNextInS (siehe rdsNextAttemptInS)
void fillClockSyncJson(JsonObject obj);

#endif // CLOCK_SYNC_H
