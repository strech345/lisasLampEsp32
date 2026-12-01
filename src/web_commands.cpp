// Web-Aufträge: Brücke zwischen Webserver (async_tcp-Task) und loop().
// HTTP-Handler rufen queueWebCommand() auf; das kopiert den Auftrag nur unter einem Mutex.
// processWebCommands() läuft in loop() und führt alles aus (LEDs, NVS, WLAN, Neustart), damit
// diese Dinge nie aus einem fremden Task angefasst werden.
#include "web_commands.h"
#include "auth.h"
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include "alarm.h"
#include "audio.h"
#include "audio_sounds.h"
#include "speech_store.h"
#include "clock_sync.h"
#include "debug_utils.h"
#include "ota.h"
#include "event_log.h"
#include "json_utils.h"
#include "lamp_state.h"
#include "led.h"
#include "rds_clock.h"
#include "shared_state.h"
#include "store.h"
#include "tsf_clock.h"
#include "wifi_controller.h"

// Zeiger auf den globalen Zustand aus main.cpp
static FullConfig* s_appConfig = nullptr;
static SystemSettings* s_systemSettings = nullptr;

// --- Teil-Updates als JSON (Config und Systemeinstellungen) ---
// Der Handler prüft das JSON gegen den Schnappschuss und legt den Text in diese Queue (Reihenfolge bleibt).
// loop() parst jeden Auftrag erneut auf dem dann aktuellen Stand: So gehen zwei schnelle Teil-Updates beide
// durch, und Änderungen am Drehknopf (z. B. aktive Szene) bleiben erhalten, wenn das Update sie nicht enthält.
struct JsonCommand {
    StateChangeType type;
    char* body; // mit malloc kopiert, wird in processWebCommands() freigegeben
};
#define JSON_QUEUE_LEN 8
static QueueHandle_t s_jsonQueue = nullptr;

// --- Auftragsablage für Schalter und Aktionen ---
// Der Callback läuft im async_tcp-Task, loop() im Arduino-Task. Pro Auftragstyp gibt es ein Flag (+ Wert),
// geschützt durch einen Mutex (letzter Auftrag je Typ gewinnt — bei Schaltern gewollt).
struct PendingCommands {
    bool hasWarnings = false, warnings = false;
    bool hasDeepSleep = false, deepSleep = false;
    bool hasTsf = false, tsf = false;
    bool hasRds = false, rds = false;
    bool hasRtc = false, rtc = false;
    bool hasStatusLed = false, statusLed = false;
    bool hasSerialLog = false, serialLog = false;
    bool hasEventLog = false, eventLog = false;
    bool hasLogUsb = false, logUsb = false;
    bool hasSpeaker = false, speaker = false;
    bool hasLedCount = false;
    uint8_t ledCount = 0;
    bool ntpResync = false;
    bool rdsSync = false;
    bool speakerTest = false;
    bool hasSpeech = false;
    SpeechRequest speech = {};
    bool hasMelody = false;
    MelodyRequest melody = {};
    bool hasClientTime = false;
    ClientTime clientTime = {0, 0};
    bool restart = false;
    bool factoryReset = false;
};
static PendingCommands s_pending;
static StaticSemaphore_t s_pendingMutexBuf;
static SemaphoreHandle_t s_pendingMutex = xSemaphoreCreateMutexStatic(&s_pendingMutexBuf);

// Verzögerte Aktionen (damit die HTTP-Antwort noch rausgeht): 0 = nichts geplant
static unsigned long s_wifiRestartAt = 0;  // WLAN-Neustart nach Netzwerkeinstellungs-Änderung
static bool s_restartAp = false;           // … davon Hotspot betroffen (Name/Passwort geändert)
static bool s_restartSta = false;          // … davon Heimnetz betroffen (externe WLANs geändert)
static unsigned long s_restartAt = 0;      // ESP.restart() (ggf. mit vorherigem Werksreset)
static bool s_settingsDirty = false;       // SystemSettings geändert, am Ende von processWebCommands() speichern
static bool s_factoryResetOnRestart = false;
static const unsigned long DEFERRED_ACTION_DELAY_MS = 500;
static unsigned long s_speakerTestStopAt = 0; // Probeton bzw. Melodie-Probe beenden (0 = keiner läuft)
static uint8_t s_testSound = SOUND_CHIME;      // was gerade probe-spielt (Probeton oder Melodie-Probe)
static const unsigned long MELODY_PREVIEW_MAX_MS = 60000; // Melodie-Probe höchstens 1 min
static const unsigned long SPEAKER_TEST_MS = 3000;  // Dauer des Probetons
static const uint16_t SPEAKER_TEST_FADE_MS = 300;   // Ausklingen am Ende

bool isSpeakerTestRunning() {
    return s_speakerTestStopAt != 0;
}

// Merkt sich die Zeiger auf den globalen Zustand (einmal in setup() aufrufen)
void initWebCommands(FullConfig* appConfig, SystemSettings* systemSettings) {
    s_appConfig = appConfig;
    s_systemSettings = systemSettings;
    s_jsonQueue = xQueueCreate(JSON_QUEUE_LEN, sizeof(JsonCommand));
}

bool queueJsonCommand(StateChangeType type, const String& body) {
    if(s_jsonQueue == nullptr)
        return false;
    JsonCommand cmd = {type, (char*)malloc(body.length() + 1)};
    if(cmd.body == nullptr)
        return false;
    memcpy(cmd.body, body.c_str(), body.length() + 1);
    if(xQueueSend(s_jsonQueue, &cmd, 0) != pdTRUE) {
        free(cmd.body);
        return false;
    }
    return true;
}

// Wendet ein Config-Teil-Update auf den aktuellen Stand an; Helligkeit bleibt (Drehknopf ist Master)
static void applyConfigJson(const char* body) {
    FullConfig tmp = *s_appConfig;
    String error;
    if(!parseConfigJson(String(body), tmp, &error)) {
        // Der Handler hat gegen den Schnappschuss geprüft; inzwischen kann sich der Stand geändert haben
        logEventf(Ev::CONFIG_REJECTED, "Config update rejected");
        serialPrintf("Config-Auftrag verworfen: %s", error.c_str());
        return;
    }
    tmp.brightnessMode = s_appConfig->brightnessMode;
    *s_appConfig = tmp;
    checkAndApplyColorMode(*s_appConfig);
    setAlarms(s_appConfig->alarms);
    saveFullConfig(*s_appConfig, true);
    logEventf(Ev::CONFIG_UPDATED_WEB, "Config updated via WiFi");
    serialPrint("Full configuration updated via WiFi.");
}

// Wendet ein Teil-Update der Systemeinstellungen an. Übernommen werden nur Netzwerk-, Warn-/Sleep-, Zeit-
// und persönliche Felder (andere Flags gehören anderen Modulen). Hotspot und Heimnetz getrennt: nur der
// Modus, dessen Daten sich geändert haben, wird (verzögert) neu gestartet.
static void applySystemJson(const char* body) {
    SystemSettings neu = *s_systemSettings;
    String error;
    if(!parseSystemConfigJson(String(body), neu, &error)) {
        logEventf(Ev::SETTINGS_REJECTED, "System settings rejected");
        serialPrintf("System-Auftrag verworfen: %s", error.c_str());
        return;
    }
    SystemSettings& cur = *s_systemSettings;
    bool apChanged = strcmp(cur.internalSSID, neu.internalSSID) != 0 || strcmp(cur.internalPW, neu.internalPW) != 0;
    bool staChanged = strcmp(cur.externalSSID, neu.externalSSID) != 0 || strcmp(cur.externalPW, neu.externalPW) != 0
                      || strcmp(cur.externalSSID2, neu.externalSSID2) != 0
                      || strcmp(cur.externalPW2, neu.externalPW2) != 0;
    memcpy(cur.internalSSID, neu.internalSSID, sizeof(cur.internalSSID));
    memcpy(cur.internalPW, neu.internalPW, sizeof(cur.internalPW));
    memcpy(cur.externalSSID, neu.externalSSID, sizeof(cur.externalSSID));
    memcpy(cur.externalPW, neu.externalPW, sizeof(cur.externalPW));
    memcpy(cur.externalSSID2, neu.externalSSID2, sizeof(cur.externalSSID2));
    memcpy(cur.externalPW2, neu.externalPW2, sizeof(cur.externalPW2));
    cur.warningsEnabled = neu.warningsEnabled;
    cur.deepSleepEnabled = neu.deepSleepEnabled;
    // Hotspot-Laufzeit und Sync-Intervalle: wirken ab der nächsten Prüfung, kein Neustart nötig
    cur.apTimeoutMin = neu.apTimeoutMin;
    // Heimnetz mit dem Hotspot: an → homeRetryLoop() verbindet bei laufendem Hotspot; aus → gleich trennen
    if(cur.homeWithHotspot != neu.homeWithHotspot) {
        cur.homeWithHotspot = neu.homeWithHotspot;
        homeWithHotspotChanged();
    }
    cur.syncIntervalMin = neu.syncIntervalMin;
    cur.syncRetryMin = neu.syncRetryMin;
    cur.rdsIntervalMin = neu.rdsIntervalMin; // gilt ab dem nächsten RDS-Erfolg
    cur.staRetries = neu.staRetries;         // gilt ab dem nächsten Verbindungsabbruch
    // Funkwerte: Sendeleistung gilt sofort; eine neue Bandbreite braucht beim laufenden Hotspot bzw. Heimnetz einen
    // Neustart dieser Schnittstelle (verzögert wie bei geänderten Zugangsdaten, unten). Kein Neustart der Lampe nötig.
    if(cur.txPower != neu.txPower || cur.apBandwidth != neu.apBandwidth || cur.staBandwidth != neu.staBandwidth) {
        const bool apBwChanged = cur.apBandwidth != neu.apBandwidth;
        const bool staBwChanged = cur.staBandwidth != neu.staBandwidth;
        cur.txPower = neu.txPower;
        cur.apBandwidth = neu.apBandwidth;
        cur.staBandwidth = neu.staBandwidth;
        const RadioRestart r = applyRadioSettings(apBwChanged, staBwChanged);
        apChanged |= r.ap;
        staChanged |= r.sta;
    }
    if(strcmp(cur.ntpServer, neu.ntpServer) != 0) {
        memcpy(cur.ntpServer, neu.ntpServer, sizeof(cur.ntpServer));
        applyNtpServer(); // SNTP auf den neuen Server umstellen (nächster Abgleich nutzt ihn)
        logEventf(Ev::NTP_SERVER_CHANGED, "NTP server changed");
    }
    // Persönliches (kein WLAN-Neustart nötig)
    memcpy(cur.lampName, neu.lampName, sizeof(cur.lampName));
    cur.celebrationCount = neu.celebrationCount;
    memcpy(cur.celebrations, neu.celebrations, sizeof(cur.celebrations));
    // Töne: Lautsprecher und Lautstärke (an/aus nur über /set_option "speaker")
    cur.speaker4Ohm = neu.speaker4Ohm;
    cur.speakerPower = neu.speakerPower;
    cur.volume = neu.volume;
    s_settingsDirty = true; // gespeichert wird einmal am Ende von processWebCommands()
    // Kein grünes Aufblitzen: die Oberfläche speichert bei jeder Feldänderung
    if(apChanged || staChanged) {
        s_restartAp |= apChanged;
        s_restartSta |= staChanged;
        s_wifiRestartAt = millis() + DEFERRED_ACTION_DELAY_MS; // WLAN verzögert neu starten
        if(s_wifiRestartAt == 0)
            s_wifiRestartAt = 1;
    }
    logEventf(Ev::SETTINGS_UPDATED_WEB, "System settings updated via WiFi");
    serialPrint("System settings updated via WiFi.");
}

// Callback aus dem async_tcp-Task: legt den Auftrag nur ab (kopiert die Daten unter Mutex), führt nichts aus.
void queueWebCommand(StateChangeType type, void* data) {
    xSemaphoreTake(s_pendingMutex, portMAX_DELAY);
    switch(type) {
    case STATE_CHANGE_CONFIG:
    case STATE_CHANGE_SYSTEM_CONFIG:
        break; // laufen über queueJsonCommand() (Reihenfolge statt „letzter gewinnt“)
    case STATE_CHANGE_WARNINGS:
        s_pending.warnings = *static_cast<bool*>(data);
        s_pending.hasWarnings = true;
        break;
    case STATE_CHANGE_DEEP_SLEEP:
        s_pending.deepSleep = *static_cast<bool*>(data);
        s_pending.hasDeepSleep = true;
        break;
    case STATE_CHANGE_TSF_FALLBACK:
        s_pending.tsf = *static_cast<bool*>(data);
        s_pending.hasTsf = true;
        break;
    case STATE_CHANGE_RDS_CLOCK:
        s_pending.rds = *static_cast<bool*>(data);
        s_pending.hasRds = true;
        break;
    case STATE_CHANGE_RTC_CRYSTAL:
        s_pending.rtc = *static_cast<bool*>(data);
        s_pending.hasRtc = true;
        break;
    case STATE_CHANGE_LED_COUNT:
        s_pending.ledCount = *static_cast<uint8_t*>(data);
        s_pending.hasLedCount = true;
        break;
    case STATE_CHANGE_STATUS_LED:
        s_pending.statusLed = *static_cast<bool*>(data);
        s_pending.hasStatusLed = true;
        break;
    case STATE_CHANGE_SERIAL_LOG:
        s_pending.serialLog = *static_cast<bool*>(data);
        s_pending.hasSerialLog = true;
        break;
    case STATE_CHANGE_EVENT_LOG:
        s_pending.eventLog = *static_cast<bool*>(data);
        s_pending.hasEventLog = true;
        break;
    case STATE_CHANGE_LOG_USB:
        s_pending.logUsb = *static_cast<bool*>(data);
        s_pending.hasLogUsb = true;
        break;
    case STATE_CHANGE_SPEAKER:
        s_pending.speaker = *static_cast<bool*>(data);
        s_pending.hasSpeaker = true;
        break;
    case STATE_CHANGE_NTP_RESYNC:
        s_pending.ntpResync = true;
        break;
    case STATE_CHANGE_RDS_SYNC:
        s_pending.rdsSync = true;
        break;
    case STATE_CHANGE_SPEAKER_TEST:
        s_pending.speakerTest = true;
        break;
    case STATE_CHANGE_PLAY_SPEECH:
        s_pending.speech = *static_cast<SpeechRequest*>(data);
        s_pending.hasSpeech = true;
        break;
    case STATE_CHANGE_PLAY_MELODY:
        s_pending.melody = *static_cast<MelodyRequest*>(data);
        s_pending.hasMelody = true;
        break;
    case STATE_CHANGE_SET_TIME:
        s_pending.clientTime = *static_cast<ClientTime*>(data);
        s_pending.hasClientTime = true;
        break;
    case STATE_CHANGE_RESTART:
        s_pending.restart = true;
        break;
    case STATE_CHANGE_FACTORY_RESET:
        s_pending.factoryReset = true;
        break;
    }
    xSemaphoreGive(s_pendingMutex);
}

// Führt alle abgelegten Aufträge aus (nur aus loop() aufrufen) und erledigt verzögerte Aktionen
// (WLAN-Neustart, Restart/Werksreset nach ~500 ms, damit die HTTP-Antwort noch rausgeht).
void processWebCommands() {
    // --- Teil-Updates (JSON) in Reihenfolge auf den aktuellen Stand anwenden ---
    JsonCommand jc;
    bool anyJson = false;
    while(s_jsonQueue != nullptr && xQueueReceive(s_jsonQueue, &jc, 0) == pdTRUE) {
        if(jc.type == STATE_CHANGE_CONFIG)
            applyConfigJson(jc.body);
        else if(jc.type == STATE_CHANGE_SYSTEM_CONFIG)
            applySystemJson(jc.body);
        free(jc.body);
        anyJson = true;
    }
    if(anyJson)
        publishSharedStateNow(); // ein direkt folgendes GET sieht den neuen Stand

    // --- Aufträge unter Mutex in lokale Kopie übernehmen und Ablage leeren ---
    PendingCommands cmd;
    xSemaphoreTake(s_pendingMutex, portMAX_DELAY);
    bool any = s_pending.hasWarnings || s_pending.hasDeepSleep ||
               s_pending.hasTsf || s_pending.hasRds || s_pending.hasRtc || s_pending.hasLedCount || s_pending.hasStatusLed ||
               s_pending.hasSerialLog || s_pending.hasEventLog || s_pending.hasLogUsb || s_pending.hasSpeaker || s_pending.ntpResync || s_pending.rdsSync || s_pending.speakerTest || s_pending.hasSpeech || s_pending.hasMelody || s_pending.hasClientTime ||
               s_pending.restart || s_pending.factoryReset;
    if(any) {
        cmd = s_pending;
        s_pending = PendingCommands();
    }
    xSemaphoreGive(s_pendingMutex);

    if(any) {
        // Reine Flag-Änderungen: nur Flag setzen + speichern, kein WLAN-Neustart, kein Alert
        if(cmd.hasWarnings) {
            s_systemSettings->warningsEnabled = cmd.warnings;
            s_settingsDirty = true;
            logEventf(cmd.warnings ? Ev::WARNINGS_ON : Ev::WARNINGS_OFF, "%s", cmd.warnings ? "Warnings enabled" : "Warnings disabled");
        }
        if(cmd.hasDeepSleep) {
            s_systemSettings->deepSleepEnabled = cmd.deepSleep;
            s_settingsDirty = true;
            logEventf(cmd.deepSleep ? Ev::DEEPSLEEP_ON : Ev::DEEPSLEEP_OFF, "%s", cmd.deepSleep ? "Deep sleep enabled" : "Deep sleep disabled");
        }
        if(cmd.hasTsf) {
            s_systemSettings->tsfFallbackEnabled = cmd.tsf;
            s_settingsDirty = true;
            logEventf(cmd.tsf ? Ev::TSF_FALLBACK_ON : Ev::TSF_FALLBACK_OFF, "%s", cmd.tsf ? "TSF fallback enabled" : "TSF fallback disabled");
        }
        // RDS und Lautsprecher hängen an denselben Pins (G5–G7): einschalten nur, wenn das andere aus ist.
        // Die Webhandler lehnen das schon mit 409 ab; hier zählt der Stand in loop() (Aufträge können sich kreuzen).
        if(cmd.hasRds) {
            if(cmd.rds && s_systemSettings->speakerOn) {
                serialPrint("RDS: nicht eingeschaltet (Lautsprecher an)");
            } else {
                s_systemSettings->rdsClockEnabled = cmd.rds;
                s_settingsDirty = true;
                logEventf(cmd.rds ? Ev::RDS_CLOCK_ON : Ev::RDS_CLOCK_OFF, "%s", cmd.rds ? "RDS clock enabled" : "RDS clock disabled");
            }
        }
        if(cmd.hasSpeaker) {
            if(cmd.speaker && s_systemSettings->rdsClockEnabled) {
                serialPrint("Lautsprecher: nicht eingeschaltet (RDS an)");
            } else {
                s_systemSettings->speakerOn = cmd.speaker ? 1 : 0;
                s_settingsDirty = true;
                logEventf(cmd.speaker ? Ev::SPEAKER_ON : Ev::SPEAKER_OFF, "%s", cmd.speaker ? "Speaker enabled" : "Speaker disabled");
            }
        }
        if(cmd.hasLedCount) {
            // LED-Anzahl sofort anwenden und speichern
            setLedCount(cmd.ledCount);
            s_systemSettings->ledCount = cmd.ledCount;
            s_settingsDirty = true;
            logEventf(Ev::LED_COUNT_CHANGED, "LED count: %u", cmd.ledCount);
        }
        // Debug-Schalter: sofort anwenden und speichern
        if(cmd.hasStatusLed || cmd.hasSerialLog || cmd.hasEventLog || cmd.hasLogUsb) {
            if(cmd.hasStatusLed)
                s_systemSettings->statusLedEnabled = cmd.statusLed;
            if(cmd.hasSerialLog)
                s_systemSettings->serialLogEnabled = cmd.serialLog;
            if(cmd.hasEventLog)
                s_systemSettings->eventLogEnabled = cmd.eventLog;
            if(cmd.hasLogUsb)
                s_systemSettings->logToUsb = cmd.logUsb;
            setStatusLedEnabled(s_systemSettings->statusLedEnabled);
            setSerialLogging(s_systemSettings->serialLogEnabled, s_systemSettings->logToUsb);
            setEventLogEnabled(s_systemSettings->eventLogEnabled);
            s_settingsDirty = true;
            logEventf(Ev::DEBUG_SETTINGS_CHANGED, "Debug settings changed");
        }
        if(cmd.hasRtc) {
            // Taktquelle ist nur beim Boot umschaltbar → speichern und verzögert neu starten
            s_systemSettings->rtcCrystalEnabled = cmd.rtc;
            s_settingsDirty = true;
            logEventf(Ev::RTC_SETTING_RESTART, "RTC: setting changed, restarting");
            cmd.restart = true;
        }
        if(cmd.hasClientTime && setClockFromClient(cmd.clientTime.unixMs, cmd.clientTime.receivedMonoUs))
            markClockValid(); // gilt wie NTP/RDS als gültige Zeitquelle (/get_status everSynced)
        if(cmd.rdsSync)
            requestRdsSync(); // protokolliert selbst („RDS: sync requested“)
        // Probeton: Sanfter Ton für 3 s, danach ausklingen (unten bei den verzögerten Aktionen). Bei RDS an
        // gehören G5–G7 dem RDS-Modul; audioPlay() lehnt dann ab.
        if(cmd.hasSpeech) {
            String err;
            if(!speechPlay(cmd.speech.id, cmd.speech.n, err))
                serialPrintf("Ansagen: %s", err.c_str());
        }
        // Melodie-Probe: einmal durchspielen (+ 1 s Nachklang), dann wie der Probeton ausklingen; durationMs 0 = jetzt
        // beenden. Währenddessen wartet die Szenen-Steuerung (isSpeakerTestRunning).
        if(cmd.hasMelody) {
            if(cmd.melody.durationMs == 0) {
                if(s_speakerTestStopAt != 0 && s_testSound == SOUND_MELODY_PREVIEW)
                    s_speakerTestStopAt = millis(); // unten bei den verzögerten Aktionen ausblenden
            } else if(!s_systemSettings->rdsClockEnabled && audioPlayMelodyPreview(cmd.melody.text)) {
                const unsigned long ms = cmd.melody.durationMs + 1000;
                s_testSound = SOUND_MELODY_PREVIEW;
                s_speakerTestStopAt = millis() + (ms < MELODY_PREVIEW_MAX_MS ? ms : MELODY_PREVIEW_MAX_MS);
                if(s_speakerTestStopAt == 0) s_speakerTestStopAt = 1;
            } else {
                serialPrint("Melodie: Probe nicht gestartet (RDS an oder Ton-Queue voll)");
            }
        }
        if(cmd.speakerTest) {
            if(!s_systemSettings->rdsClockEnabled && audioPlay(SOUND_CHIME, 0)) {
                s_testSound = SOUND_CHIME;
                s_speakerTestStopAt = millis() + SPEAKER_TEST_MS;
                if(s_speakerTestStopAt == 0) s_speakerTestStopAt = 1;
            } else {
                serialPrint("Probeton: nicht gestartet (RDS an oder Ton-Queue voll)");
            }
        }
        if(cmd.ntpResync) {
            logEventf(Ev::NTP_SYNC_TRIGGERED_WEB, "NTP sync triggered via web");
            requestTimeSync(); // verbindet bei Bedarf erst das Heimnetz
        }
        if(cmd.restart || cmd.factoryReset) {
            logEventf(cmd.factoryReset ? Ev::FACTORY_RESET_WEB : Ev::RESTART_WEB, "%s",
                      cmd.factoryReset ? "Factory reset via web" : "Restart via web");
            s_factoryResetOnRestart = s_factoryResetOnRestart || cmd.factoryReset;
            s_restartAt = millis() + DEFERRED_ACTION_DELAY_MS;
            if(s_restartAt == 0) s_restartAt = 1;
        }
    }

    // Alle Änderungen dieses Durchlaufs mit EINEM Schreibvorgang sichern (NVS-Schreiben blockiert loop()
    // jeweils einige ms; mehrere Schalter in einem Durchlauf würden sonst mehrfach komplett geschrieben)
    if(s_settingsDirty) {
        s_settingsDirty = false;
        saveSystemSettings(*s_systemSettings);
        authPasswordChanged(s_systemSettings->internalPW); // neues Hotspot-Passwort → neues Token (alle abgemeldet)
    }

    // --- Verzögerte Aktionen ---
    if(s_wifiRestartAt != 0 && (long)(millis() - s_wifiRestartAt) >= 0) {
        s_wifiRestartAt = 0;
        if(s_restartAp)
            restartAccessPoint(); // nur wenn der Hotspot läuft; Heimnetz unberührt
        if(s_restartSta)
            restartStaSync();     // neuer Abgleich mit den neuen Daten; Hotspot unberührt
        s_restartAp = s_restartSta = false;
    }
    if(s_speakerTestStopAt != 0 && (long)(millis() - s_speakerTestStopAt) >= 0) {
        s_speakerTestStopAt = 0;
        if(audioCurrentSound() == s_testSound)
            audioStop(SPEAKER_TEST_FADE_MS); // nur die Probe beenden, keinen inzwischen anderen Klang
    }
    if(s_restartAt != 0 && (long)(millis() - s_restartAt) >= 0) {
        if(s_factoryResetOnRestart) {
            resetFullConfig(); // direkt vor dem Restart, ausstehendes Speichern darf nichts überschreiben
            resetSystemSettings();
        } else {
            flushPendingSave(); // ausstehende Config sofort schreiben
        }
        otaBeforeRestart(); // Firmware bestätigen, ggf. "Hotspot nach Neustart" ins NVS
        ESP.restart();
    }
}
