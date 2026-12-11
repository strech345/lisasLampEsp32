// Einstiegspunkt der Firmware: setup() startet alle Module in der richtigen Reihenfolge,
// loop() ruft alle periodischen Prozesse auf. Die eigentliche Logik steckt in den Modulen
// (Überblick: doc/architektur.md).
#include <Arduino.h>
#include <LittleFS.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>

#include "alarm.h"
#include "alerts.h"
#include "crash_info.h"
#include "button.h"
#include "celebration.h"
#include "debug_utils.h"
#include "event_log.h"
#include "good_night.h"
#include "lamp_state.h"
#include "led.h"
#include "rds_clock.h"
#include "audio.h"
#include "audio_control.h"
#include "speech_store.h"
#include "rtc_persist.h"
#include "route_handlers.h"
#include "rtc_crystal.h"
#include "sleep_manager.h"
#include "events.h"
#include "ota.h"
#include "clock_sync.h"
#include "shared_state.h"
#include "store.h"
#include "system_info.h"
#include "tsf_clock.h"
#include "types.h"
#include "web_commands.h"
#include "wifi_controller.h"
#include "auth.h"
#include "serial_console.h"

// Taktzeit der Hauptschleife in ms (Tick-Rate 1000 Hz): genug für LED-Animationen (≈ 10–20 ms je Bild),
// Drehknopf läuft über Interrupts
static const uint32_t LOOP_PERIOD_MS = 2;

// Watchdog für loop(): hängt ein Durchlauf länger, startet die Lampe neu (Reset-Grund "task_wdt").
// Ohne ihn bliebe eine hängende Lampe stumm, bis der Stecker gezogen wird — für einen Wecker der schlimmste
// Fall. Längste gewollte Blockaden in loop(): WLAN-Moduswechsel, NVS-Schreiben, Werksreset (1 s).
static const uint32_t LOOP_WDT_TIMEOUT_MS = 15000;

// --- Globaler Zustand (die Module erhalten Zeiger darauf) ---
static LightConfig lightConfig;  // Szenen, aktive Szene, Helligkeit (NVS "lightConfig")
static AlarmConfig alarmConfig;  // Weckzeiten (NVS "alarmConfig")
static SystemSettings systemSettings;
static LampState lampState = LAMP_STATE_DEFAULT;
static WiFiTestTracker wifiTracker;

// Wertet den Aufwachgrund aus und setzt den Startzustand.
// Rückgabe: true bei Timer-Wakeup (Lampe bleibt aus).
static bool applyWakeupReason() {
    esp_sleep_wakeup_cause_t reason = esp_sleep_get_wakeup_cause();
    switch(reason) {
    case ESP_SLEEP_WAKEUP_GPIO:
        // Nutzer hat den Drehknopf gedrückt oder gedreht → Lampe mit Stufe 1 einschalten
        lampState = LAMP_STATE_DEFAULT;
        lightConfig.brightnessMode = 1;
        serialPrint("Wakeup: Drehknopf");
        return false;
    case ESP_SLEEP_WAKEUP_TIMER:
        // Wecker oder WLAN-Sync fällig → Lampe bleibt aus
        lampState = LAMP_STATE_SLEEP;
        serialPrint("Wakeup: Timer");
        return true;
    default:
        serialPrintf("Start ohne Deep Sleep (Grund %d)", (int)reason);
        return false;
    }
}

// Einmalige Initialisierung beim Start
void setup() {
    rtcPersistInit(); // zuerst: entscheidet, ob die RTC-Daten (Protokoll, Uhr, Wecker, Feier) gelten
    debugInit();
    // Ereignisprotokoll: Einträge der vorigen Laufzeit übernehmen, Neustart-Grund — vor jedem logEvent()
    eventLogBoot(resetReasonEvent());
    otaBootCheck(); // neue Firmware im Probelauf? Oder wurde gerade zurückgerollt?
    if(!LittleFS.begin()) {
        serialPrint("LittleFS mount failed");
    }
    initCrashInfo(); // Core-Dump eines Absturzes zusammenfassen (Protokoll, NVS, Systemmonitor)

    // --- Licht so früh wie möglich: Config laden, Aufwachgrund, LEDs setzen ---
    // (vor WLAN-Init — Kanal-Scan und AP-Start dauern Sekunden; Timer-Wakeup: LEDs bleiben aus)
    loadLightConfigOrDefault(lightConfig);
    loadAlarmConfigOrDefault(alarmConfig);
    loadSystemSettingsOrDefault(systemSettings); // enthält die LED-Anzahl
    // Debug-Einstellungen sofort anwenden (Logs, Status-LED folgt nach ledInit())
    setSerialLogging(systemSettings.serialLogEnabled, systemSettings.logToUsb);
    setEventLogEnabled(systemSettings.eventLogEnabled);
    bool timerWakeup = applyWakeupReason();
    ledInit(systemSettings.ledCount);
    setStatusLedEnabled(systemSettings.statusLedEnabled);
    checkAndApplyColorMode(lightConfig);
    setBrightnessLevel(timerWakeup ? 0 : lightConfig.brightnessMode);
    serialPrintf("Licht gesetzt nach %lu ms", (unsigned long)millis());

    // --- Uhr und RTC-Quarz ---
    initClock(); // Zeitzone + Uhrzeit aus NVS, vor den Weckern
    initClockSync(); // Abgleich-Zeitpunkte der vorigen Laufzeit übernehmen (nach dem Einschalten: 0)
    // Hardware-Prüfungen (RDS-Modul) nur beim Einschalten, nicht nach Deep Sleep; Quarz siehe rtc_crystal.h
    bool fromDeepSleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
    initRtcCrystal(&systemSettings, fromDeepSleep); // Taktquelle nur beim Boot umschaltbar

    // --- Module mit Zeigern auf den globalen Zustand ---
    initLampState(&lampState, &systemSettings, &lightConfig, &wifiTracker);
    initSleepManager(&systemSettings.deepSleepEnabled, &lampState, &lightConfig);
    initButtonCallbacks(&lightConfig, &lampState, &wifiTracker);
    initTsfClock(&systemSettings, &wifiTracker);
    initRdsClock(&systemSettings, &wifiTracker, fromDeepSleep);
    initAudio(&systemSettings); // Lautsprecher: Queue + Task; I²S erst beim ersten Ton (nach RDS: wem gehören G5–G7)
    initSpeechStore();          // Ansage-Paket in der Partition „audio“ prüfen
    initCelebration(&systemSettings);
    setAlarms(alarmConfig.alarms); // nächste Auslösezeit berechnen

    // --- Webserver und WLAN ---
    initWebCommands(&lightConfig, &alarmConfig, &systemSettings);
    std::vector<Route> routes = initRouteHandlers(queueWebCommand);
    initWiFiController(systemSettings, routes, wifiTracker);
    initAuth(systemSettings.internalPW); // nach dem Kanal-Scan: Zufallsgenerator mit Funkrauschen fürs Token
    // Schnappschüsse für die Webhandler: nach dem WLAN-Controller (der Status fragt ihn ab), aber vor
    // startWifi() — dort startet der Webserver
    initSharedState(&lightConfig, &alarmConfig, &systemSettings, &wifiTracker);
    // Beim Start nur das Heim-WLAN (Uhrzeit per NTP), kein Hotspot — den schaltet nur ein langer
    // Druck auf den Drehknopf dazu. Ohne eingetragenes Heim-WLAN bleibt das WLAN aus.
    startWifi(false);
    // Neustart nach einem OTA-Update: Hotspot gleich wieder an (Ergebnis prüfen, ggf. weiteres Update)
    if(otaRestartStartsHotspot())
        startWifi(true);

    // --- Drehknopf (Ruhepegel lernen) ---
    initRotaryEncoder(lightConfig.brightnessMode, myRotaryEncoderCallback);

    // --- Watchdog für loop() (erst jetzt: setup() darf länger dauern, z. B. Kanal-Scan) ---
    // Arduino zieht den Watchdog nach jedem loop()-Durchlauf selbst nach (loopTaskWDTEnabled).
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms = LOOP_WDT_TIMEOUT_MS, // gilt für alle überwachten Tasks (Standard wären 5 s)
        .idle_core_mask = 0,               // Leerlauf-Task nicht überwachen (wie bisher)
        .trigger_panic = true,             // Neustart mit Reset-Grund task_wdt
    };
    esp_task_wdt_reconfigure(&wdtConfig);
    enableLoopWDT();

    logEvent(Ev::BOOT);
    serialPrintf("Initialized nach %lu ms", (unsigned long)millis());
}

// Hauptschleife — läuft dauerhaft nach setup()
void loop() {
    // --- Aufträge vom Webserver abarbeiten (hier im Arduino-Task, nicht im async_tcp-Task) ---
    processWebCommands();
    serialConsoleLoop(); // Befehle über UART0 (Debuggen, Hardware-Tests), siehe serial_console.h
    otaLoop(); // neue Firmware nach stabiler Phase bestätigen (sonst Rückfall beim nächsten Start)

    // --- Hardware-Eingaben und Verbindungen ---
    wifiLoop();
    tsfClockLoop();
    rdsClockLoop();
    rtcCrystalLoop(); // Quarz-Suche per Knopf (nur nach Anforderung)
    statusLedTick(wifiStatusBlinkCount()); // langsam = WLAN aus, 1× Heimnetz, 2× Hotspot, 3× beides
    rotary_loop();
    ledUpdate(); // nach rotary_loop: Helligkeitsänderung sofort rendern

    // --- Zustandsmaschinen der Lampenmodi prüfen ---
    checkAlarmStates(systemSettings.alarmDuration);
    checkAlertState();
    checkGoodNightMode(systemSettings.goodNightDuration);
    checkCelebrationLogic();
    checkLampState(); // muss zuletzt laufen: wertet alle Zustände aus

    // --- Ausgaben und Verwaltung ---
    updateLed();
    audioControlLoop(lightConfig, systemSettings); // Klang der Szene (nach updateLed: gleicher Zustand wie die LEDs)
    checkToSave();
    systemInfoLoop(); // Treiberwerte für den Systemmonitor (WLAN, Hotspot-Geräte, Temperatur)
    sharedStateLoop(); // geänderte Config/Einstellungen und Status für die Webhandler veröffentlichen
    eventsLoop(&lampState); // Änderungen an offene Weboberflächen pushen (Server-Sent Events)
    checkToGoSleep();

    // --- Takt: Rest der Taktzeit schlafen, damit der Leerlauf-Task (und damit die CPU-Ruhe) drankommt ---
    // vTaskDelayUntil schläft nur bis zum nächsten Taktpunkt: Dauerte der Durchlauf länger als der Takt,
    // geht es sofort weiter — unter Last wird also nicht gebremst, nur das Leerlauf-Kreisen entfällt.
    static TickType_t lastWake = xTaskGetTickCount();
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(LOOP_PERIOD_MS));
}
