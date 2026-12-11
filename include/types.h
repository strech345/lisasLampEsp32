#ifndef TYPES_H
#define TYPES_H
// Zentrale Typdefinitionen: Datenstrukturen für Konfiguration, Zustand, WiFi und Routen.

#include <Arduino.h>
#include "lamp_model.h" // Wecker- und TSF-Strukturen (ohne Arduino, auch für die Host-Tests)

// RGB, Alarm, MAX_ALARMS: siehe lamp_model.h


// Anzahl der LEDs im Streifen (in der Weboberfläche einstellbar, gespeichert in SystemSettings)
#define DEFAULT_LED_COUNT 4
#define MAX_LED_COUNT 16 // Strombedarf: bis ca. 80 mA pro RGBW-LED bei voller Helligkeit

// RGB, LightSet, MAX_LIGHT_SETS, LightConfig, AlarmConfig: siehe lamp_model.h

// Maximale Längen für SSID und Passwort (WiFi-Spezifikation)
constexpr size_t SSID_MAX_LEN = 32;
constexpr size_t PWD_MAX_LEN = 64;

// Ein Party-Tag (Feier-Modus ab 7:00 Uhr), jedes Jahr wiederkehrend
struct CelebrationDay {
    uint8_t month; // 1–12
    uint8_t day;   // 1–31
};

#define MAX_CELEBRATIONS 8
#define LAMP_NAME_MAX_LEN 20
#define MAX_DURATION_MIN 1440 // Gute-Nacht- und Weckdauer höchstens 24 h

// Größte erlaubte POST-Anfrage (captive_portal.cpp). Die UI schickt bei /set_config höchstens alle Wecker
// (≈ 80 Byte je Wecker) und alle Szenen (≈ 70 Byte je Szene) plus ≈ 200 Byte Rest — das muss hineinpassen.
#define MAX_BODY_SIZE 4096
static_assert(MAX_ALARMS * 80 + MAX_LIGHT_SETS * 70 + 200 <= MAX_BODY_SIZE,
              "MAX_BODY_SIZE zu klein für eine volle /set_config-Anfrage (MAX_ALARMS/MAX_LIGHT_SETS erhöht?)");

// Hotspot-Laufzeit und Zeitabgleich (Minuten, in der Weboberfläche einstellbar).
// Standardwerte = bisheriges festes Verhalten: Hotspot 10 min ohne Bedienung, Zeitabgleich alle 5 h.
#define DEFAULT_AP_TIMEOUT_MIN 10      // 0 = Hotspot bleibt an, bis er von Hand ausgeschaltet wird
#define MAX_AP_TIMEOUT_MIN 1440        // höchstens 24 h
#define DEFAULT_SYNC_INTERVAL_MIN 300  // nach erfolgreichem Abgleich: alle 5 h
#define DEFAULT_SYNC_RETRY_MIN 300     // nach Fehlschlag: neuer Versuch nach 5 h
#define MIN_SYNC_INTERVAL_MIN 5        // kürzer lohnt nicht (Deep Sleep braucht ≥ 2 min Fenster)
#define MAX_SYNC_INTERVAL_MIN 720      // höchstens 12 h: NTP-Zeit gilt nach 24 h als veraltet
// Wiederholungen je WLAN bei einem Abgleich (Heimnetz, dann Ersatz-WLAN); insgesamt gilt STA_SYNC_TIMEOUT_MS
#define DEFAULT_STA_RETRIES 3
#define MIN_STA_RETRIES 0
#define MAX_STA_RETRIES 10
// Funkwerte (vom Benutzer gewählt, Messhilfe: „Verbindung optimieren“): Sendeleistung in 0,25 dBm (wifi_power_t,
// eine für Hotspot und Heimnetz) und je Schnittstelle eine Bandbreite (0 = Treiber-Standard, 20 = HT20, 40 = HT40):
// apBandwidth = Hotspot (Handy ↔ Lampe), staBandwidth = Heimnetz (Lampe ↔ Router)
#define DEFAULT_TX_POWER 34 // 8,5 dBm: Lampe steht nah am Router; schon ab 15 dBm litt die Strecke zum Handy (Messung 24.11.2026)
#define DEFAULT_AP_BANDWIDTH 40 // Hotspot HT40: bisher fest so, im Test die beste Einstellung
#define DEFAULT_STA_BANDWIDTH 0
// Töne: Lautsprecher-Stufen 0–7 (je 3 Bit in SystemSettings); Standard 8 Ω, 1 W, mittlere Lautstärke
#define SPEAKER_LEVEL_MAX 7
#define DEFAULT_SPEAKER_POWER 3 // 1 W
#define DEFAULT_VOLUME 3
#define DEFAULT_VOICE_BOOST 6 // +6 dB: Ansagen waren neben den Klängen zu leise (10.12.2026)
// Lautstärke-Kurven (Stufe 0 = still, 1 = −56 dB … 7 = 0 dB; Mitte an Position 0–7 = 1/9 … 8/9 der Dauer):
// Wecker wird lauter, Gute Nacht klingt bis zur Stille aus
#define CURVE_LEVEL_MAX 7
#define DEFAULT_ALARM_CURVE {2, 4, 5, 2}      // Mitte bei 3/9 ≈ 33 %
#define DEFAULT_GOOD_NIGHT_CURVE {3, 2, 0, 3} // Mitte bei 4/9 ≈ 44 %
// Helligkeits-Kurven (Stufe 0 = aus … 7): wie bisher — Wecker 1 → voll nach ≈ 2/3 der Dauer, Gute Nacht linear bis aus
#define DEFAULT_GETUP_PCT {25, 50, 75} // Aufsteh-Ansagen bei 25 / 50 / 75 % der Weckdauer
#define DEFAULT_ALARM_LIGHT_CURVE {1, 7, 7, 5}      // Mitte bei 6/9 ≈ 67 %
#define DEFAULT_GOOD_NIGHT_LIGHT_CURVE {7, 4, 0, 3} // Mitte bei 4/9 ≈ 44 %
// true, wenn v ein gültiger Bandbreiten-Wert ist (0 = Treiber-Standard, 20, 40)
inline bool isBandwidth(int v) {
    return v == 0 || v == 20 || v == 40;
}
// Alle Sendeleistungen des Treibers ab 2 dBm (wifi_power_t, 0,25 dBm), aufsteigend: 2 · 5 · 7 · 8,5 · 11 · 13 · 15 ·
// 17 · 18,5 · 19 · 19,5 · 20 · 20,5 · 21 dBm. Messraster der Optimierung und erlaubte Werte für txPower.
#define TX_LEVEL_COUNT 14
static const int8_t TX_LEVELS[TX_LEVEL_COUNT] = {8, 20, 28, 34, 44, 52, 60, 68, 74, 76, 78, 80, 82, 84};
// true, wenn q eine der Stufen aus TX_LEVELS ist
inline bool isTxLevel(int q) {
    for(int8_t l : TX_LEVELS)
        if(l == q)
            return true;
    return false;
}
// NTP-Server: Komma-Liste mit 1–NTP_SERVER_MAX_COUNT Rechnernamen oder IPs (in der Weboberfläche
// einstellbar, insgesamt höchstens NTP_SERVER_MAX_LEN Zeichen); kein fester Rückfallserver
#define NTP_SERVER_MAX_LEN 63
#define NTP_SERVER_MAX_COUNT 3 // mehr kann SNTP nicht (CONFIG_LWIP_SNTP_MAX_SERVERS)
#define DEFAULT_NTP_SERVER "pool.ntp.org"
// Dauer „Gute Nacht“ und Wecker (Minuten) nach dem Zurücksetzen
#define DEFAULT_DURATION_MIN 30
#define DEFAULT_ANIMATION_SPEED 200 // ms je Durchlauf (Atmen, Flamme)
#define MIN_ANIMATION_SPEED 10
#define MAX_ANIMATION_SPEED 65535
// RDS: neuer Abgleich so lange nach einem Erfolg (nach „kein Sender“ fest nach 1 h, rds_clock.cpp)
#define DEFAULT_RDS_INTERVAL_MIN 1440  // 24 h
#define MIN_RDS_INTERVAL_MIN 60
#define MAX_RDS_INTERVAL_MIN 1440      // höchstens 24 h: eine Zeitquelle über 24 h alt gilt als veraltet

// Systemeinstellungen: eigener Hotspot (AP), zwei externe WLANs (mit Fallback), Schalter,
// persönliche Daten (Name, Party-Tage), Debug-Optionen und Zeiten für Hotspot/Zeitabgleich.
struct SystemSettings {
    char internalSSID[SSID_MAX_LEN + 1]; // Eigener Hotspot-Name
    char internalPW[PWD_MAX_LEN + 1];
    char externalSSID[SSID_MAX_LEN + 1]; // Primäres externes WLAN
    char externalPW[PWD_MAX_LEN + 1];
    char externalSSID2[SSID_MAX_LEN + 1]; // Fallback-WLAN (optional)
    char externalPW2[PWD_MAX_LEN + 1];
    bool warningsEnabled;
    bool deepSleepEnabled;
    bool tsfFallbackEnabled;
    bool rdsClockEnabled;
    uint16_t rdsLastChannel; // Frequenz in 10kHz-Einheiten, z.B. 1011 = 101.1 MHz; 0 = nicht gesetzt
    bool rtcCrystalEnabled;  // Benutzer-Einstellung: externen 32-kHz-Quarz verwenden
    bool rtcCrystalAvailable; // Quarz vorhanden (bei jedem Einschalten gemessen, intern gesetzt)
    uint8_t ledCount;         // Anzahl der LEDs im Streifen (1–MAX_LED_COUNT)
    uint16_t animationSpeed;  // Tempo der Animationen (WS2812FX-Geschwindigkeit, ms je Durchlauf; 10–65535;
                              // bis 12.2026 in der Lampen-Konfiguration)
    // --- Persönlich (Standardwerte aus secrets.h) ---
    char lampName[LAMP_NAME_MAX_LEN + 1];            // Name der Lampe, z. B. "Liza"
    uint8_t celebrationCount;                         // Anzahl Party-Tage (0–MAX_CELEBRATIONS)
    CelebrationDay celebrations[MAX_CELEBRATIONS];
    // --- Debug ---
    bool statusLedEnabled; // blaue Status-LED auf dem Board
    bool serialLogEnabled; // serielle Logs (serialPrint)
    bool eventLogEnabled;  // Ereignisprotokoll aufzeichnen
    bool logToUsb;         // serielle Logs über USB statt UART (RX/TX)
    // --- Hotspot und Zeitabgleich (Minuten) ---
    uint16_t apTimeoutMin;    // Hotspot aus nach so vielen Minuten ohne Bedienung; 0 = unbegrenzt
    bool homeWithHotspot;     // Heimnetz mit dem Hotspot verbinden (Oberfläche auch über die Heimnetz-Adresse;
                              // Hotspot nutzt dann den Kanal des Routers)
    uint16_t syncIntervalMin; // nächster Zeitabgleich nach erfolgreichem Sync
    uint16_t syncRetryMin;    // nächster Versuch, wenn der letzte Sync fehlgeschlagen ist
    // --- NTP und RDS ---
    char ntpServer[NTP_SERVER_MAX_LEN + 1]; // NTP-Server (Rechnername oder IP)
    uint16_t rdsIntervalMin;                // RDS: neuer Abgleich so lange nach einem Erfolg
    uint8_t staRetries;                     // Wiederholungen je WLAN bei einem Abgleich (0–10)
    // --- Funkparameter: Sendeleistung (Hotspot und Heimnetz), Bandbreite je Schnittstelle ---
    int8_t txPower;        // Sendeleistung für Hotspot UND Heimnetz (ein Funkteil), 0,25 dBm (z. B. 34 = 8,5 dBm)
    uint8_t apBandwidth;   // Hotspot: 0 = Treiber-Standard, 20 = HT20, 40 = HT40
    uint8_t staBandwidth;  // Heimnetz: 0 = Treiber-Standard, 20 = HT20, 40 = HT40
    // --- Töne: Lautsprecher (MAX98357A an G5–G7, schließt RDS aus), zusammen ein Byte ---
    uint8_t speakerOn    : 1; // 1 = Lautsprecher verwenden (nie zusammen mit rdsClockEnabled)
    uint8_t speaker4Ohm  : 1; // 1 = 4 Ω, 0 = 8 Ω
    uint8_t speakerPower : 3; // Belastbarkeit Stufe 0–7 (0,25 · 0,5 · 0,75 · 1 · 1,5 · 2 · 2,5 · 3 W)
    uint8_t volume       : 3; // Lautstärke Stufe 0–7 der Szenen-Klänge, Probeton und Klang-Probe (0 = leiseste,
                              // 7 = Grenze des Lautsprechers)
    uint8_t voiceBoost   : 4; // Ansagen gegenüber dem Klang: Stufe 0–8 = −12 … +12 dB, 4 = gleich (audio_gain.h)
    LevelCurve alarmCurve;     // Wecker: Lautstärke über die Weckdauer, für Klang und Ansagen (lamp_model.h)
    LevelCurve goodNightCurve; // Gute Nacht: Lautstärke über die Gute-Nacht-Dauer, für Klang und Ansagen
    LevelCurve alarmLightCurve;     // Wecker: Helligkeit (Stufe 0–7) über die Weckdauer
    LevelCurve goodNightLightCurve; // Gute Nacht: Helligkeit über die Dauer, höchstens die eingestellte Helligkeit
    // --- Wecker und Schlafen (Einstellungen → Wecker / Schlafen; bis 12.2026 in der Lampen-Konfiguration) ---
    uint16_t alarmDuration;     // Dauer Weckalarm in Minuten (1–MAX_DURATION_MIN)
    uint16_t goodNightDuration; // Dauer Gute-Nacht-Modus in Minuten (1–MAX_DURATION_MIN)
    uint8_t getupPct[3];        // Aufsteh-Ansagen Stufe 1–3 bei so viel % der Weckdauer (0–100, aufsteigend)
    bool getupEnabled;          // Aufsteh-Ansagen sprechen (Standard an); aus → auch keine Uhrzeit danach
    bool getupSayTime;          // nach jeder Aufsteh-Ansage die Uhrzeit sagen (Standard an)
    LightSet alarmScene;     // Wecker: Lichtfarbe, Animation und Klang wie eine Szene (Lautstärke nach alarmCurve,
                             // Helligkeit nach alarmLightCurve)
    LightSet goodNightScene; // Gute Nacht: ebenso (goodNightCurve, goodNightLightCurve)
};

// Messwerte der WLAN-Optimierung je Kombination aus Sendeleistung (TX_LEVELS) und Bandbreite (HT20, HT40),
// summiert über alle Läufe bis zum Löschen (liegt binär im NVS, Schlüssel "wifiTune1"; passt die Größe nach einem
// Update nicht, beginnt die Tabelle leer)
#define WIFI_TUNE_BW_COUNT 2 // 0 = HT20, 1 = HT40
#define WIFI_TUNE_COMBOS (TX_LEVEL_COUNT * WIFI_TUNE_BW_COUNT)
struct WifiTuneStat {
    uint16_t ok;       // Versuche mit IP-Adresse
    uint16_t tries;    // Versuche insgesamt
    uint32_t msSum;    // Summe der Zeiten bis zur IP (nur erfolgreiche)
    int32_t rssiSum;   // Summe des Router-Signals (dBm, nur erfolgreiche)
    uint8_t lastReason; // Trennungsgrund des letzten Fehlversuchs (0 = keiner)
    // Ping an den Router nach erfolgreichem Verbinden → Verlust = 1 − pingRecv / pingSent, Ping = pingRttSum / pingRecv
    uint16_t pingSent;
    uint16_t pingRecv;
    uint32_t pingRttSum; // ms, Summe der Antwortzeiten
    // Handy-Phase (nur HT40-Kombinationen und nur Läufe, bei deren Start ein Gerät am Hotspot war): gleich nach
    // dem Heimnetz-Versuch lädt die Weboberfläche bei derselben Sendeleistung Testdaten (GET /wifi_speedtest),
    // die Lampe zählt mit und pingt das Handy an
    uint16_t apTries;  // Handy-Phasen insgesamt
    uint16_t apOk;     // davon Phasen mit Gerät am Hotspot, in denen Testdaten ankamen (≥ TUNE_AP_MIN_BYTES)
    uint32_t apBytes;  // gesendete Testdaten, Summe aller Phasen (Byte)
    uint32_t apMs;     // Dauer aller Phasen (ms) → Durchsatz = apBytes / apMs
    uint16_t apPingSent; // Pings ans Handy (0 = Adresse unbekannt, nicht gepingt)
    uint16_t apPingRecv;
    uint32_t apPingRttSum; // ms
};
struct WifiTuneStats {
    uint16_t runs; // Anzahl abgeschlossener Läufe
    uint8_t ch;    // Funkkanal des Routers beim letzten Lauf (Start: zuletzt bekannter, ab der ersten Verbindung
                   // der tatsächliche; 0 = unbekannt). Hotspot und Heimnetz teilen sich im Lauf diesen Kanal.
    WifiTuneStat c[WIFI_TUNE_COMBOS]; // Index = Stufe * WIFI_TUNE_BW_COUNT + Bandbreite
};

// MAX_TSF_ENTRIES, TsfEntry: siehe lamp_model.h

// Auftrag für STATE_CHANGE_PLAY_SPEECH: Kennung und Variante (ab 1)
struct SpeechRequest {
    char id[17];
    uint16_t n;
};

// Vorschau beim Ziehen eines Punkts im Diagramm (STATE_CHANGE_CURVE_PREVIEW): Helligkeit bzw. Lautstärke der Stufe
#define CURVE_PREVIEW_STOP 0
#define CURVE_PREVIEW_LIGHT 1
#define CURVE_PREVIEW_VOLUME 2
struct CurvePreview {
    uint8_t kind;  // CURVE_PREVIEW_STOP / _LIGHT / _VOLUME
    uint8_t level; // Stufe 0–7
    uint8_t sound; // Klang für die Lautstärke-Vorschau (audio_sounds.h; SOUND_OFF → Probeton)
};

// Uhrzeit des Browsers für STATE_CHANGE_SET_TIME: Date.now() und Empfangszeitpunkt (esp_timer_get_time)
struct ClientTime {
    int64_t unixMs;
    int64_t receivedMonoUs;
};

// Art der Zustandsänderung / des Auftrags vom Webserver an die loop().
// Der Callback queueWebCommand (web_commands.cpp) läuft im async_tcp-Task und legt nur einen Auftrag
// ab; ausgeführt wird er in loop(). Datentyp von `data` je Eintrag in Klammern.
enum StateChangeType {
    STATE_CHANGE_CONFIG,        // Teil-Update der Lampenkonfiguration als JSON (queueJsonCommand)
    STATE_CHANGE_SYSTEM_CONFIG, // Teil-Update der Systemeinstellungen als JSON (queueJsonCommand) -> ggf. WLAN-Neustart
    STATE_CHANGE_WARNINGS,      // (bool*) Systemwarnungen an/aus
    STATE_CHANGE_DEEP_SLEEP,    // (bool*) Deep Sleep an/aus
    STATE_CHANGE_TSF_FALLBACK,  // (bool*) TSF-Uhrzeit-Fallback an/aus (kein WLAN-Neustart)
    STATE_CHANGE_RDS_CLOCK,     // (bool*) RDS-Uhrzeit an/aus (kein WLAN-Neustart)
    STATE_CHANGE_RTC_CRYSTAL,   // (bool*) RTC-Quarz an/aus, danach verzögerter Neustart
    STATE_CHANGE_NTP_RESYNC,    // (nullptr) NTP-Resync auslösen
    STATE_CHANGE_RDS_SYNC,      // (nullptr) RDS-Suchlauf von Hand starten
    STATE_CHANGE_SET_TIME,      // (ClientTime*) Uhrzeit des verbundenen Geräts übernehmen
    STATE_CHANGE_RESTART,       // (nullptr) verzögerter Neustart
    STATE_CHANGE_FACTORY_RESET, // (nullptr) verzögerter Werksreset + Neustart
    STATE_CHANGE_LED_COUNT,     // (uint8_t*) Anzahl der LEDs, wird sofort angewendet und gespeichert
    STATE_CHANGE_STATUS_LED,    // (bool*) Debug: Status-LED an/aus
    STATE_CHANGE_SERIAL_LOG,    // (bool*) Debug: serielle Logs an/aus
    STATE_CHANGE_EVENT_LOG,     // (bool*) Debug: Ereignisprotokoll aufzeichnen
    STATE_CHANGE_LOG_USB,       // (bool*) Debug: serielle Logs über USB (sonst UART RX/TX)
    STATE_CHANGE_SPEAKER,       // (bool*) Lautsprecher an/aus (an nur, wenn RDS aus ist)
    STATE_CHANGE_SPEAKER_TEST,  // (nullptr) Probeton 3 s abspielen (nur, wenn RDS aus ist)
    STATE_CHANGE_PLAY_SPEECH,   // (SpeechRequest*) eine Ansage-Variante abspielen (/play_speech)
    STATE_CHANGE_PLAY_SOUND,    // (uint8_t*) Klang 20 s probehören; SOUND_OFF beendet die Probe (/play_sound)
    STATE_CHANGE_TEST_RUN,      // (uint8_t*) Testlauf 1 min: TestRun aus lamp_state.h, TEST_RUN_NONE = beenden
    STATE_CHANGE_CURVE_PREVIEW  // (CurvePreview*) Vorschau beim Ziehen im Diagramm (/curve_preview)
};

// Aktueller Betriebszustand der Lampe — bestimmt welcher LED-Effekt aktiv ist
enum LampState {
    LAMP_STATE_DEFAULT     = 0,
    LAMP_STATE_ALARM       = 1,
    LAMP_STATE_GOOD_NIGHT  = 2,
    LAMP_STATE_ERROR       = 3, // Kurzer Hinweis: rot
    LAMP_STATE_SUCCESS     = 4, // Kurzer Hinweis: grün
    LAMP_STATE_WARNING     = 5, // Kurzer Hinweis: gelb
    LAMP_STATE_SLEEP       = 6, // Lampe aus, wartet auf Nutzer-Eingriff
    LAMP_STATE_CELEBRATION = 7,
    LAMP_STATE_SYS_ERROR   = 8, // Dauerhaft (nur bei Lampe an): keine Systemzeit — Lampe rot
    LAMP_STATE_SYS_WARNING = 9, // Dauerhaft (nur bei Lampe an): Zeitquelle > 24 h alt — Lampe gelb
    LAMP_STATE_AP_WAITING  = 10 // Hotspot an, noch kein Gerät verbunden — blauer Komet
};

// Status-Snapshot für die Web-API
struct WiFiStatus {
    String currentTime;
    unsigned long timeSinceLastTestMs;
    unsigned long timeSinceLastSucceededTestMs;
    unsigned long lastStaConnectionTime;
    unsigned long systemTime;
    bool clockSynced;
    bool staConfigValid;  // Heimnetz verbunden (mit IP) — nur kurz während des Abgleichs
    bool staActive;       // Heimnetz gerade an (Verbindung oder Aufbau)
    bool lastSyncOk;      // letzter Abgleich-Versuch erfolgreich
    bool everSynced;      // seit dem Start mindestens einmal per NTP abgeglichen
    long nextSyncInMs;    // Restzeit bis zum nächsten Abgleich; 0 = läuft gerade, -1 = kein Heimnetz
};

// Interner Tracker für WiFi/NTP-Zustand (läuft im Hintergrund)
struct WiFiTestTracker {
    unsigned long lastTestTime = 0;
    unsigned long lastSucceededTestTime = 0;
    unsigned long lastStaConnectionTime = 0;
    bool clockSynced = false;
    bool staConfigValid = false;
};

// Vorwärts-Deklaration für den Webserver
class AsyncWebServerRequest;

// Callback-Typ für Zustandsänderungen aus dem Webserver
typedef void (*GenericStateUpdateCallback)(StateChangeType type, void* data);

// Eine Route: URL-Pfad, HTTP-Methode und Handler-Funktion. open = auch ohne Anmeldung erreichbar (Seite,
// Bilder, /login); alle anderen brauchen im Heimnetz ein Token (auth.h), über den Hotspot nie
struct Route {
    const char* uri;
    int method; // HTTP_GET / HTTP_POST (WebRequestMethod; captive_portal.cpp castet für server.on)
    void (*handler)(AsyncWebServerRequest*, const String&);
    bool open = false;
};

// Zuletzt bekannte Netzwerkdaten (NVS "netLast1"), damit die Oberfläche Kanal und Adresse auch zeigen kann,
// wenn Hotspot bzw. Heimnetz gerade aus sind. Geschrieben nur bei Änderung.
struct NetLast {
    uint32_t staIp;  // IPv4 im Heimnetz (wie IPAddress, 0 = noch nie verbunden)
    uint8_t staCh;   // Kanal des Routers (0 = unbekannt)
    uint8_t apCh;    // Kanal, auf dem der Hotspot zuletzt lief (0 = unbekannt)
    uint8_t staBw;   // tatsächlich genutzte Bandbreite zum Router: 20 / 40 MHz (0 = unbekannt)
};

#endif // TYPES_H
