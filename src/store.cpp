// Persistenzschicht — Implementierung
// Alle Struct-Daten werden als binäre Byte-Blöcke im NVS-Namespace "lisas_lamp_cfg" abgelegt.
#include "store.h"

#include <Preferences.h>
#include <nvs_flash.h>
#include <esp_mac.h>

#include "debug_utils.h"
#include "event_log.h"
#include "audio_sounds.h"
#include "config_sanitize.h"

#include "types.h"
#include <Arduino.h>

// Zugangsdaten-Standardwerte: eigene Werte aus include/secrets.h (gitignored), sonst die Vorlage
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// Compile-Zeit-Prüfung der Standardwerte (sizeof eines String-Literals = Länge + 1).
// Verhindert eine Firmware, deren Hotspot nach einem Werksreset nicht starten könnte.
#define SECRET_LEN(s) (sizeof(s) - 1)
#define SECRET_PW_OK(s) (SECRET_LEN(s) == 0 || (SECRET_LEN(s) >= 8 && SECRET_LEN(s) <= 63))
static_assert(SECRET_LEN(SECRET_AP_SSID) >= 1 && SECRET_LEN(SECRET_AP_SSID) <= SSID_MAX_LEN,
              "secrets.h: SECRET_AP_SSID muss 1-32 Zeichen lang sein");
static_assert(SECRET_LEN(SECRET_EXT_SSID) <= SSID_MAX_LEN && SECRET_LEN(SECRET_EXT_SSID2) <= SSID_MAX_LEN,
              "secrets.h: externe SSIDs duerfen hoechstens 32 Zeichen lang sein");
static_assert(SECRET_LEN(SECRET_LAMP_NAME) >= 1 && SECRET_LEN(SECRET_LAMP_NAME) <= LAMP_NAME_MAX_LEN,
              "secrets.h: SECRET_LAMP_NAME muss 1-20 Zeichen lang sein");
static const CelebrationDay DEFAULT_CELEBRATIONS[] = SECRET_CELEBRATIONS;
static_assert(sizeof(DEFAULT_CELEBRATIONS) / sizeof(DEFAULT_CELEBRATIONS[0]) <= MAX_CELEBRATIONS,
              "secrets.h: hoechstens 8 Party-Tage (SECRET_CELEBRATIONS)");
static_assert(SECRET_PW_OK(SECRET_AP_PASSWORD) && SECRET_PW_OK(SECRET_EXT_PASSWORD)
                  && SECRET_PW_OK(SECRET_EXT_PASSWORD2),
              "secrets.h: Passwoerter muessen leer oder 8-63 Zeichen lang sein");

static Preferences preferences;

static const char* const PREF_NAMESPACE = "lisas_lamp_cfg";
static const char* const LIGHT_KEY = "lightConfig"; // Szenen, aktive Szene, Helligkeit
static const char* const ALARM_KEY = "alarmConfig"; // Weckzeiten
static const char* const OLD_CONFIG_KEY = "fullConfig"; // bis 12.2026 Szenen + Wecker zusammen: wird gelöscht

// Generischer Helfer: speichert ein beliebiges Struct in den Flash-Speicher
template<typename T>
static bool saveStruct(const char* key, const T& data) {
    if(!preferences.begin(PREF_NAMESPACE, false)) {
        serialPrint("Failed to open preferences for writing");
        return false;
    }
    size_t written = preferences.putBytes(key, &data, sizeof(T));
    preferences.end();
    if(written == sizeof(T)) {
        serialPrintf("%s saved successfully", key);
        return true;
    }
    serialPrintf("%s save failed, bytes written: %u", key, (unsigned)written);
    return false;
}

static LightConfig pendingLight;
static unsigned long lastSaveRequestTime = 0;

// Speichert das Licht; mit debounce=true wird der Schreibvorgang um 5 Sekunden verzögert
// (verhindert Flash-Verschleiß bei häufigem Drehen am Encoder)
bool saveLightConfig(const LightConfig& config, bool debounce) {
    if(debounce) {
        pendingLight = config;
        lastSaveRequestTime = millis();
        return true;
    }
    lastSaveRequestTime = 0;
    return saveStruct(LIGHT_KEY, config);
}

bool saveAlarmConfig(const AlarmConfig& config) {
    return saveStruct(ALARM_KEY, config);
}

// Führt verzögerten Schreibvorgang aus wenn 5 Sekunden seit letzter Änderung vergangen sind
void checkToSave() {
    if(lastSaveRequestTime != 0) {
        if(millis() - lastSaveRequestTime >= 5000) {
            serialPrint("Debounced: Saving lightConfig after 5s");
            saveLightConfig(pendingLight, false);
        }
    }
}

// Schreibt ein per Debounce ausstehendes Licht sofort (no-op wenn nichts aussteht).
// Muss vor Deep Sleep und vor ESP.restart() aufgerufen werden, sonst geht die Änderung verloren.
void flushPendingSave() {
    if(lastSaveRequestTime == 0)
        return; // nichts ausstehend
    serialPrint("Flush: Saving pending lightConfig immediately");
    saveLightConfig(pendingLight, false); // setzt lastSaveRequestTime wieder auf 0
}

// Liest ein Struct aus dem Flash; false, wenn es fehlt oder die Größe nicht passt
template<typename T>
static bool loadStruct(const char* key, T& data) {
    if(!preferences.begin(PREF_NAMESPACE, true)) {
        serialPrint("Failed to open preferences for reading");
        return false;
    }
    size_t bytesRead = preferences.getBytes(key, &data, sizeof(T));
    preferences.end();
    if(bytesRead == sizeof(T)) {
        serialPrintf("%s loaded successfully!", key);
        return true;
    }
    serialPrintf("Failed to load %s. Bytes read: %u", key, (unsigned)bytesRead);
    return false;
}

// Standard-Licht: 1 Neutralweiß statisch, 2 Warmweiß atmend (aktiv), 3 Kerzenlicht als Flamme, volle Helligkeit
LightConfig getDefaultLightConfig() {
    LightConfig c;
    memset(&c, 0, sizeof(c));
    c.sets[0] = {1, 0, SOUND_OFF, {255, 255, 255}};
    c.sets[1] = {2, 1, SOUND_OFF, {255, 255, 255}};
    c.sets[2] = {4, 2, SOUND_OFF, {255, 255, 255}};
    c.setCount = 3;
    c.activeSet = 1;
    c.brightnessMode = 7;
    return c;
}

// Standard-Weckzeiten: alle Plätze leer
AlarmConfig getDefaultAlarmConfig() {
    AlarmConfig c;
    memset(&c, 0, sizeof(c));
    return c;
}

bool resetLightConfig() {
    serialPrint("Resetting lightConfig to defaults...");
    return saveLightConfig(getDefaultLightConfig(), false);
}

bool resetAlarmConfig() {
    serialPrint("Resetting alarmConfig to defaults...");
    return saveAlarmConfig(getDefaultAlarmConfig());
}

// Prüft ob ein Struct im Flash existiert und die richtige Größe hat; bei Abweichung Reset aufrufen
static bool ensureStructExists(const char* key, size_t expectedSize, bool (*resetFn)()) {
    if(!preferences.begin(PREF_NAMESPACE, true)) {
        preferences.end();
        return resetFn();
    }
    size_t storedSize = preferences.getBytesLength(key);
    preferences.end();
    if(storedSize == 0) {
        return resetFn();
    } else if(storedSize != expectedSize) {
        // Größenänderung durch Firmware-Update → neu initialisieren
        return resetFn();
    }
    return true;
}

// Entfernt den alten gemeinsamen Eintrag "fullConfig" (Szenen + Wecker bis 12.2026), falls er noch da ist
static void removeOldConfigKey() {
    if(!preferences.begin(PREF_NAMESPACE, false))
        return;
    if(preferences.isKey(OLD_CONFIG_KEY)) {
        preferences.remove(OLD_CONFIG_KEY);
        serialPrint("Alter Eintrag fullConfig entfernt");
    }
    preferences.end();
}

static const char* const SYSTEM_SETTINGS_KEY = "systemSettings";

// Kopiert tmpl nach dst und ersetzt den Platzhalter "{mac}" durch die letzten 2 Byte der Hotspot-MAC
// (4 Hex-Ziffern, z. B. "Lampe-{mac}" → "Lampe-3A4F"). So hat jede Lampe aus demselben Build einen eigenen
// Hotspot-Namen; zwei Lampen nebeneinander sind am Handy unterscheidbar.
static void expandMacPlaceholder(char* dst, size_t dstSize, const char* tmpl) {
    const char* pos = strstr(tmpl, "{mac}");
    if(pos == nullptr) {
        strlcpy(dst, tmpl, dstSize);
        return;
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char hex[5];
    snprintf(hex, sizeof(hex), "%02X%02X", mac[4], mac[5]);
    snprintf(dst, dstSize, "%.*s%s%s", (int)(pos - tmpl), tmpl, hex, pos + 5);
}

// Gibt Systemeinstellungen mit Standardwerten zurück; Zugangsdaten aus secrets.h (siehe oben).
// Der Hotspot-Name darf "{mac}" enthalten (expandMacPlaceholder).
SystemSettings getDefaultSystemSettings() {
    SystemSettings defaultSettings;
    expandMacPlaceholder(defaultSettings.internalSSID, sizeof(defaultSettings.internalSSID), SECRET_AP_SSID);
    strlcpy(defaultSettings.internalPW, SECRET_AP_PASSWORD, sizeof(defaultSettings.internalPW));
    strlcpy(defaultSettings.externalSSID, SECRET_EXT_SSID, sizeof(defaultSettings.externalSSID));
    strlcpy(defaultSettings.externalPW, SECRET_EXT_PASSWORD, sizeof(defaultSettings.externalPW));
    strlcpy(defaultSettings.externalSSID2, SECRET_EXT_SSID2, sizeof(defaultSettings.externalSSID2));
    strlcpy(defaultSettings.externalPW2, SECRET_EXT_PASSWORD2, sizeof(defaultSettings.externalPW2));
    defaultSettings.warningsEnabled = true;
    defaultSettings.deepSleepEnabled = true;
    defaultSettings.tsfFallbackEnabled = true;
    defaultSettings.rdsClockEnabled = false;
    defaultSettings.rdsLastChannel = 0;
    defaultSettings.rtcCrystalEnabled = false;
    defaultSettings.rtcCrystalAvailable = false;
    defaultSettings.ledCount = DEFAULT_LED_COUNT;
    strlcpy(defaultSettings.lampName, SECRET_LAMP_NAME, sizeof(defaultSettings.lampName));
    memset(defaultSettings.celebrations, 0, sizeof(defaultSettings.celebrations));
    defaultSettings.celebrationCount = sizeof(DEFAULT_CELEBRATIONS) / sizeof(DEFAULT_CELEBRATIONS[0]);
    memcpy(defaultSettings.celebrations, DEFAULT_CELEBRATIONS, sizeof(DEFAULT_CELEBRATIONS));
    defaultSettings.statusLedEnabled = true;
    defaultSettings.serialLogEnabled = true;
    defaultSettings.eventLogEnabled = true;
    defaultSettings.logToUsb = false;
    defaultSettings.apTimeoutMin = DEFAULT_AP_TIMEOUT_MIN;
    defaultSettings.homeWithHotspot = true; // Standard an: mit eingetragenem Heimnetz auch über dessen Adresse erreichbar
    defaultSettings.syncIntervalMin = DEFAULT_SYNC_INTERVAL_MIN;
    defaultSettings.syncRetryMin = DEFAULT_SYNC_RETRY_MIN;
    strlcpy(defaultSettings.ntpServer, DEFAULT_NTP_SERVER, sizeof(defaultSettings.ntpServer));
    defaultSettings.rdsIntervalMin = DEFAULT_RDS_INTERVAL_MIN;
    defaultSettings.staRetries = DEFAULT_STA_RETRIES;
    defaultSettings.txPower = DEFAULT_TX_POWER;
    defaultSettings.apBandwidth = DEFAULT_AP_BANDWIDTH;
    defaultSettings.staBandwidth = DEFAULT_STA_BANDWIDTH;
    defaultSettings.speakerOn = 0;   // erst einschalten, wenn ein Lautsprecher angeschlossen ist
    defaultSettings.speaker4Ohm = 1; // 4 Ω: strengere Grenze, sicher auch an einem 8-Ω-Lautsprecher
    defaultSettings.speakerPower = DEFAULT_SPEAKER_POWER;
    defaultSettings.volume = DEFAULT_VOLUME;
    defaultSettings.voiceBoost = DEFAULT_VOICE_BOOST;
    defaultSettings.alarmCurve = LevelCurve DEFAULT_ALARM_CURVE;
    defaultSettings.goodNightCurve = LevelCurve DEFAULT_GOOD_NIGHT_CURVE;
    defaultSettings.alarmLightCurve = LevelCurve DEFAULT_ALARM_LIGHT_CURVE;
    defaultSettings.goodNightLightCurve = LevelCurve DEFAULT_GOOD_NIGHT_LIGHT_CURVE;
    defaultSettings.animationSpeed = DEFAULT_ANIMATION_SPEED;
    defaultSettings.alarmDuration = DEFAULT_DURATION_MIN;
    {
        const uint8_t getup[3] = DEFAULT_GETUP_PCT;
        memcpy(defaultSettings.getupPct, getup, sizeof(getup));
    }
    defaultSettings.getupEnabled = true;
    defaultSettings.getupSayTime = true;
    defaultSettings.goodNightDuration = DEFAULT_DURATION_MIN;
    // eigene Szenen von Wecker und Gute Nacht: Warmweiß bzw. Kerzenlicht, statisch; den Klang wählt man selbst
    defaultSettings.alarmScene = LightSet{2, 0, SOUND_OFF, {255, 255, 255}};
    defaultSettings.goodNightScene = LightSet{4, 0, SOUND_OFF, {255, 255, 255}};
    return defaultSettings;
}

// Speichert die Systemeinstellungen sofort in den Flash-Speicher
bool saveSystemSettings(const SystemSettings& settings) {
    return saveStruct(SYSTEM_SETTINGS_KEY, settings);
}

// Lädt die Systemeinstellungen aus dem Flash-Speicher
static bool loadSystemSettings(SystemSettings& settings) {
    if(!preferences.begin(PREF_NAMESPACE, true)) {
        serialPrint("Failed to open preferences for reading");
        return false;
    }

    size_t bytesRead = preferences.getBytes(SYSTEM_SETTINGS_KEY, &settings, sizeof(SystemSettings));
    preferences.end();

    if(bytesRead == sizeof(SystemSettings)) {
        serialPrint("SystemSettings loaded successfully!");
        return true;
    } else {
        serialPrintf("Failed to load SystemSettings. Bytes read: %u", (unsigned)bytesRead);
        memset(&settings, 0, sizeof(SystemSettings));
        return false;
    }
}

// Überschreibt die gespeicherten Systemeinstellungen mit den Standardwerten
bool resetSystemSettings() {
    serialPrint("Resetting SystemSettings to defaults...");
    SystemSettings defaultSettings = getDefaultSystemSettings();
    if(!saveSystemSettings(defaultSettings)) {
        serialPrint("Failed to save default system settings during reset.");
        return false;
    }
    serialPrint("SystemSettings successfully reset to defaults.");
    return true;
}

bool eraseAllStoredData() {
    nvs_flash_deinit(); // offene Handles schließen; erase verlangt eine nicht initialisierte Partition
    esp_err_t err = nvs_flash_erase();
    if(err != ESP_OK)
        serialPrintf("NVS löschen fehlgeschlagen: %d", (int)err);
    return err == ESP_OK;
}

// Zuletzt bekannte Netzwerkdaten (Kanal/IP von Hotspot und Heimnetz) für die Anzeige in der Oberfläche
static const char* NET_LAST_KEY = "netLast1";

bool saveNetLast(const NetLast& net) {
    return saveStruct(NET_LAST_KEY, net);
}

void loadNetLast(NetLast& net) {
    memset(&net, 0, sizeof(net));
    if(!preferences.begin(PREF_NAMESPACE, true))
        return;
    if(preferences.getBytesLength(NET_LAST_KEY) == sizeof(net))
        preferences.getBytes(NET_LAST_KEY, &net, sizeof(net));
    preferences.end();
}

// Anmelde-Token fürs Heimnetz: Token-Text (bis 32 Zeichen + Endnull) und SHA-256 des Hotspot-Passworts
struct AuthTokenRecord {
    char token[33];
    uint8_t pwHash[32];
};
static const char* AUTH_TOKEN_KEY = "authTok1";

bool saveAuthToken(const char* token, const uint8_t pwHash[32]) {
    AuthTokenRecord r = {};
    strlcpy(r.token, token, sizeof(r.token));
    memcpy(r.pwHash, pwHash, sizeof(r.pwHash));
    return saveStruct(AUTH_TOKEN_KEY, r);
}

bool loadAuthToken(char* token, size_t tokenLen, uint8_t pwHash[32]) {
    AuthTokenRecord r = {};
    bool ok = false;
    if(preferences.begin(PREF_NAMESPACE, true)) {
        if(preferences.getBytesLength(AUTH_TOKEN_KEY) == sizeof(r))
            ok = preferences.getBytes(AUTH_TOKEN_KEY, &r, sizeof(r)) == sizeof(r);
        preferences.end();
    }
    r.token[sizeof(r.token) - 1] = '\0';
    ok = ok && r.token[0] != '\0';
    strlcpy(token, ok ? r.token : "", tokenLen);
    memcpy(pwHash, r.pwHash, 32);
    return ok;
}

// "tsfData7": Eintrag je Router (32 Byte: Bezug + Zustand des Kalman-Filters, lamp_model.h). Ältere Stände haben
// ein anderes Format und werden verworfen (keine Migration); die alten Schlüssel werden beim Laden gelöscht, um
// NVS-Platz freizugeben. Hinter den Einträgen steht die Zusammenfassung (TsfCheck, 8 Byte); erkannt an der Länge.
static const char* TSF_DATA_KEY = "tsfData7";
static const char* TSF_DATA_KEYS_OLD[] = {"tsfData5", "tsfData6"}; // 40-Byte-Format bzw. Gangmessung in Abschnitten

// Messwerte der WLAN-Optimierung (summiert über alle Läufe, bis zum Löschen). "wifiTune1": Format von WifiTuneStats
static const char* WIFI_TUNE_KEY = "wifiTune1";

// Speichert die Messwerte der WLAN-Optimierung
bool saveWifiTuneStats(const WifiTuneStats& stats) {
    return saveStruct(WIFI_TUNE_KEY, stats);
}

// Lädt die Messwerte; fehlen sie oder passt die Größe nicht (andere Firmware), sind sie leer
void loadWifiTuneStats(WifiTuneStats& stats) {
    memset(&stats, 0, sizeof(stats));
    if(!preferences.begin(PREF_NAMESPACE, true))
        return;
    if(preferences.getBytesLength(WIFI_TUNE_KEY) == sizeof(stats))
        preferences.getBytes(WIFI_TUNE_KEY, &stats, sizeof(stats));
    preferences.end();
}

// Speichert die TSF-Einträge (count Stück) und dahinter den Genauigkeitstest in einem Rutsch in den Flash
bool saveTsfEntries(const TsfEntry* entries, uint8_t count, const TsfCheck& check) {
    uint8_t buf[MAX_TSF_ENTRIES * sizeof(TsfEntry) + sizeof(TsfCheck)];
    if (count > MAX_TSF_ENTRIES) count = MAX_TSF_ENTRIES;
    const size_t len = count * sizeof(TsfEntry);
    memcpy(buf, entries, len);
    memcpy(buf + len, &check, sizeof(check));
    if (!preferences.begin(PREF_NAMESPACE, false)) return false;
    size_t written = preferences.putBytes(TSF_DATA_KEY, buf, len + sizeof(check));
    preferences.end();
    return written == len + sizeof(check);
}

// Lädt bis zu maxCount TSF-Einträge; gibt die Anzahl tatsächlich geladener Einträge zurück. Der
// Genauigkeitstest steht dahinter; fehlt er (Stand vor dem Anhang: Länge durch 32 teilbar), ist check.aps = 0.
uint8_t loadTsfEntries(TsfEntry* entries, uint8_t maxCount, TsfCheck& check) {
    memset(&check, 0, sizeof(check));
    // Altes Format löschen (einmalig nach dem Update, danach nicht mehr vorhanden)
    if (preferences.begin(PREF_NAMESPACE, false)) {
        for (const char* old : TSF_DATA_KEYS_OLD)
            if (preferences.isKey(old)) preferences.remove(old);
        preferences.end();
    }
    // Preferences nur einmal öffnen: Länge und Daten in derselben Sitzung lesen
    if (!preferences.begin(PREF_NAMESPACE, true)) return 0;
    const size_t storedSize = preferences.getBytesLength(TSF_DATA_KEY);
    const size_t rest = storedSize % sizeof(TsfEntry);
    const bool withCheck = rest == sizeof(TsfCheck);
    uint8_t buf[MAX_TSF_ENTRIES * sizeof(TsfEntry) + sizeof(TsfCheck)];
    if (storedSize == 0 || (rest != 0 && !withCheck) || storedSize > sizeof(buf)) {
        preferences.end();
        return 0;
    }
    preferences.getBytes(TSF_DATA_KEY, buf, storedSize);
    preferences.end();
    uint8_t count = storedSize / sizeof(TsfEntry);
    if (withCheck)
        memcpy(&check, buf + count * sizeof(TsfEntry), sizeof(check));
    if (count > maxCount) count = maxCount;
    memcpy(entries, buf, count * sizeof(TsfEntry));
    return count;
}

// Stellt sicher dass gültige SystemSettings im Flash vorhanden sind
static bool ensureSystemSettingsExistsAndResetIfNot() {
    serialPrint("Checking if SystemSettings exists...");
    return ensureStructExists(SYSTEM_SETTINGS_KEY, sizeof(SystemSettings), resetSystemSettings);
}

static const char* CRASH_KEY = "lastCrash";

// Speichert die Zusammenfassung des letzten Absturzes (nur nach einem Absturz aufgerufen)
void saveCrashText(const char* text) {
    if(!preferences.begin(PREF_NAMESPACE, false))
        return;
    preferences.putString(CRASH_KEY, text);
    preferences.end();
}

// Liest die Zusammenfassung des letzten Absturzes; leer, wenn es keinen gab
void loadCrashText(char* buf, size_t len) {
    buf[0] = '\0';
    if(!preferences.begin(PREF_NAMESPACE, true))
        return;
    if(preferences.isKey(CRASH_KEY))
        preferences.getString(CRASH_KEY, buf, len);
    preferences.end();
}

static const char* LAST_TIME_KEY = "lastKnownTime";

// Speichert den aktuellen Unix-Timestamp damit er nach einem Neustart ohne Internet wiederhergestellt werden kann
void saveLastKnownTime(time_t t) {
    if(!preferences.begin(PREF_NAMESPACE, false))
        return;
    preferences.putULong64(LAST_TIME_KEY, (uint64_t)t);
    preferences.end();
}

// Gibt den zuletzt gespeicherten Unix-Timestamp zurück (0 wenn noch nie gespeichert)
time_t loadLastKnownTime() {
    if(!preferences.begin(PREF_NAMESPACE, true))
        return 0;
    uint64_t t = preferences.getULong64(LAST_TIME_KEY, 0);
    preferences.end();
    return (time_t)t;
}

// Lädt Licht und Weckzeiten; fehlt ein Eintrag oder passt die gespeicherte Größe nicht (Firmware-Update), werden
// Standardwerte gespeichert und geliefert. Danach plausibilisieren (lib/lamp_logic/config_sanitize.cpp): unmögliche
// Werte nach einem Speicherfehler auf sichere Werte klemmen; korrigiert → gleich speichern.
void loadLightConfigOrDefault(LightConfig& config) {
    removeOldConfigKey();
    serialPrint("Checking if lightConfig exists...");
    ensureStructExists(LIGHT_KEY, sizeof(LightConfig), resetLightConfig);
    if(!loadStruct(LIGHT_KEY, config)) {
        serialPrint("Using default light config");
        config = getDefaultLightConfig();
    }
    if(sanitizeLightConfig(config)) {
        logEventf(Ev::CONFIG_REPAIRED, "Config repaired after load");
        serialPrint("lightConfig: unplausible Werte korrigiert");
        saveLightConfig(config, false);
    }
}

void loadAlarmConfigOrDefault(AlarmConfig& config) {
    serialPrint("Checking if alarmConfig exists...");
    ensureStructExists(ALARM_KEY, sizeof(AlarmConfig), resetAlarmConfig);
    if(!loadStruct(ALARM_KEY, config)) {
        serialPrint("Using default alarm config");
        config = getDefaultAlarmConfig();
    }
    if(sanitizeAlarmConfig(config)) {
        logEventf(Ev::CONFIG_REPAIRED, "Config repaired after load");
        serialPrint("alarmConfig: unplausible Werte korrigiert");
        saveAlarmConfig(config);
    }
}

// Terminiert einen Text-Puffer fester Größe (gelesene Binärdaten könnten ohne Endnull sein)
template<size_t N>
static void terminate(char (&buf)[N]) {
    buf[N - 1] = '\0';
}

// Lädt die Systemeinstellungen; sonst wie loadLightConfigOrDefault() Standardwerte
void loadSystemSettingsOrDefault(SystemSettings& settings) {
    ensureSystemSettingsExistsAndResetIfNot();
    if(!loadSystemSettings(settings)) {
        serialPrint("Using default system settings");
        settings = getDefaultSystemSettings();
    }
    // Plausibilisieren (z. B. nach Speicherfehler)
    if(settings.ledCount < 1 || settings.ledCount > MAX_LED_COUNT)
        settings.ledCount = DEFAULT_LED_COUNT;
    if(settings.celebrationCount > MAX_CELEBRATIONS)
        settings.celebrationCount = 0;
    // Alle Texte terminieren — sonst liefe strlen()/strcmp() bei einem kaputten Eintrag über das Feld hinaus
    terminate(settings.internalSSID);
    terminate(settings.internalPW);
    terminate(settings.externalSSID);
    terminate(settings.externalPW);
    terminate(settings.externalSSID2);
    terminate(settings.externalPW2);
    terminate(settings.lampName);
    terminate(settings.ntpServer);
    if(settings.ntpServer[0] == '\0')
        strlcpy(settings.ntpServer, DEFAULT_NTP_SERVER, sizeof(settings.ntpServer));
    if(settings.internalSSID[0] == '\0') // ohne Namen startet kein Hotspot → Standard
        strlcpy(settings.internalSSID, getDefaultSystemSettings().internalSSID, sizeof(settings.internalSSID));
    if(settings.apTimeoutMin > MAX_AP_TIMEOUT_MIN)
        settings.apTimeoutMin = DEFAULT_AP_TIMEOUT_MIN;
    if(settings.syncIntervalMin < MIN_SYNC_INTERVAL_MIN || settings.syncIntervalMin > MAX_SYNC_INTERVAL_MIN)
        settings.syncIntervalMin = DEFAULT_SYNC_INTERVAL_MIN;
    if(settings.syncRetryMin < MIN_SYNC_INTERVAL_MIN || settings.syncRetryMin > MAX_SYNC_INTERVAL_MIN)
        settings.syncRetryMin = DEFAULT_SYNC_RETRY_MIN;
    if(settings.rdsIntervalMin < MIN_RDS_INTERVAL_MIN || settings.rdsIntervalMin > MAX_RDS_INTERVAL_MIN)
        settings.rdsIntervalMin = DEFAULT_RDS_INTERVAL_MIN;
    if(settings.staRetries > MAX_STA_RETRIES)
        settings.staRetries = DEFAULT_STA_RETRIES;
    if(!isTxLevel(settings.txPower))
        settings.txPower = DEFAULT_TX_POWER;
    if(!isBandwidth(settings.apBandwidth))
        settings.apBandwidth = DEFAULT_AP_BANDWIDTH;
    if(!isBandwidth(settings.staBandwidth))
        settings.staBandwidth = DEFAULT_STA_BANDWIDTH;
    // Lautsprecher und RDS hängen an denselben Pins: nie beide an (die Stufen sind durch die Bitbreite gültig)
    if(settings.speakerOn && settings.rdsClockEnabled)
        settings.speakerOn = 0;
}
