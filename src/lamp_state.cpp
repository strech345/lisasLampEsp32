// Lampenzustands-Maschine — Implementierung
// checkLampState() prüft alle aktiven Modi und setzt den globalen LampState;
// updateLed() erkennt Zustandswechsel und löst die passenden LED-Übergänge aus.
#include "lamp_state.h"
#include <Arduino.h>
#include "led.h"
#include "alerts.h"
#include "alarm.h"
#include "good_night.h"
#include "store.h"
#include "celebration.h"
#include "debug_utils.h"
#include "event_log.h"
#include "wifi_controller.h"
#include "clock_sync.h"

// Farben für Hinweise, Warnungen und Tasten-Aufblitzen (0x00RRGGBB)
#define COLOR_GREEN 0x0000FF00
#define COLOR_RED 0x00FF0000
#define COLOR_YELLOW 0x00FFFF00

// Zeiger auf den globalen Zustand — werden in initLampState() gesetzt
static LampState* s_lampState = nullptr;
static const SystemSettings* s_settings = nullptr; // Warnungen an/aus, Dauer von Wecker und Gute Nacht
static LightConfig* s_light = nullptr;
static WiFiTestTracker* s_wifiTracker = nullptr;

// Interner Zustand des Moduls
static LampState s_stateBeforeAlert = LAMP_STATE_DEFAULT; // wird nach einem Hinweis wiederhergestellt
static bool s_apAnimationDismissed = false; // Nutzer hat während der Hotspot-Animation bedient
static uint32_t s_pendingFlash = 0; // Farbe für kurzes Aufblitzen (Tasten-Feedback), 0 = keins
static bool s_brightnessPreview = false; // Helligkeits-Vorschau aus dem Diagramm läuft
static bool s_testRestore = false;  // Testlauf gestartet: an seinem Ende s_stateBeforeTest wiederherstellen
static LampState s_stateBeforeTest = LAMP_STATE_DEFAULT; // Grundzustand vor dem Testlauf

// Initialisiert das Modul mit Zeigern auf die globalen Variablen aus main.cpp
void initLampState(LampState* pLampState, const SystemSettings* pSettings, LightConfig* pLight,
                   WiFiTestTracker* pWifiTracker) {
    s_lampState = pLampState;
    s_settings = pSettings;
    setAnimationSpeed(s_settings->animationSpeed); // setup() hat die Farbe schon vorher mit dem Standard-Tempo gesetzt
    s_light = pLight;
    s_wifiTracker = pWifiTracker;
}

// Setzt Farbe und Animation einer Szene (Weiß-Töne oder Custom-RGB) — auch für Wecker und Gute Nacht, die je eine
// eigene Szene in den Systemeinstellungen haben
void applyLightSet(const LightSet& set) {
    RGB colorToApply;
    String modeName;

    // Weißtöne für RGBW-LEDs, Format 0xWWRRGGBB (WW = zusätzliche weiße LED).
    // Die weiße LED dominiert stark; deutliche Unterschiede entstehen nur, wenn sie für warme/kalte
    // Töne zurückgenommen und Farbe zugemischt wird (statt nur etwas Farbe obendrauf).
    // boostHex: Farbe auf Stufe 7 — weiße LED voll bzw. Farb-Chips dazu für deutlich mehr Licht;
    // der Ton verschiebt sich dabei etwas (am Gerät abgestimmt)
    uint32_t colorHex = 0;
    uint32_t boostHex = 0;
    switch(set.colorMode) {
    case 0: // Kaltweiß (~6000 K): weiße LED etwas reduziert, Blau dazu
        colorHex = 0xC00000A0;
        boostHex = 0xFF6080FF;
        modeName = "Cool White";
        break;
    case 1: // Neutralweiß (~4000 K): nur die weiße LED
        colorHex = 0xFF000000;
        boostHex = 0xFFFFB060;
        modeName = "Neutral White";
        break;
    case 2: // Warmweiß (~2700 K): weiße LED stark reduziert, kräftig Bernstein (Rot + etwas Grün)
        colorHex = 0x50FF6000;
        boostHex = 0xA0FF8000;
        modeName = "Warm White";
        break;
    case 4: // Kerzenlicht (~2200 K): weiße LED fast aus, Rot mit wenig Grün
        colorHex = 0x18FF3800;
        boostHex = 0x40FF5000;
        modeName = "Candle";
        break;
    case 3: // Benutzerdefinierte Farbe (ohne Boost)
        colorToApply = set.color;
        colorHex = (uint32_t(0) << 24) | (uint32_t(colorToApply.r) << 16) | (uint32_t(colorToApply.g) << 8)
            | uint32_t(colorToApply.b);
        boostHex = colorHex;
        modeName = "Custom";
        break;
    default:
        colorHex = 0xFF000000;
        boostHex = colorHex;
        modeName = "Neutral White (default)";
        break;
    }

    setLedColors(colorHex, boostHex);
    setAnimationMode(set.animationMode);
    // beim Start ruft setup() das schon vor initLampState() auf: dann das Standard-Tempo
    setAnimationSpeed(s_settings ? s_settings->animationSpeed : DEFAULT_ANIMATION_SPEED);
    serialPrintf("LED color set to %s (Hex: %lx)", modeName.c_str(), (unsigned long)colorHex);
}

// Setzt Farbe und Animation der aktiven Szene (Index abgesichert)
void checkAndApplyColorMode(const LightConfig& config) {
    applyLightSet(config.sets[config.activeSet < config.setCount ? config.activeSet : 0]);
}

// Szene des Grundzustands neu anzeigen (nach Änderungen aus der Weboberfläche): Wecker und Gute Nacht ihre eigene,
// Normalbetrieb die aktive; andere Zustände (Hinweis, Feier, Systemwarnung, Sleep) zeigen keine Szene
void applyLampLight() {
    switch(*s_lampState) {
    case LAMP_STATE_ALARM:
        applyLightSet(s_settings->alarmScene);
        break;
    case LAMP_STATE_GOOD_NIGHT:
        applyLightSet(s_settings->goodNightScene);
        break;
    case LAMP_STATE_DEFAULT:
        checkAndApplyColorMode(*s_light);
        break;
    default:
        break;
    }
}

// Prüft ob der Zustand ein Kurzzeit-Alert-Zustand ist
static bool isAlertState(LampState s) {
    return s == LAMP_STATE_ERROR || s == LAMP_STATE_WARNING || s == LAMP_STATE_SUCCESS;
}

// Überlagernde Zustände: legen sich vorübergehend über den eigentlichen Zustand, der danach
// wiederhergestellt wird (kurze Hinweise und die Hotspot-Warte-Animation)
static bool isOverlayState(LampState s) {
    return isAlertState(s) || s == LAMP_STATE_AP_WAITING;
}

LampState getBaseLampState() {
    return isOverlayState(*s_lampState) ? s_stateBeforeAlert : *s_lampState;
}

// Bestimmt den aktuellen Lampenzustand anhand der aktiven Modi — Priorität von oben nach unten:
// Alert > Hotspot wartet > Alarm > Good Night > Celebration > Sleep > Systemwarnung > Default
void checkLampState() {
    // --- Kurzzeit-Alerts (höchste Priorität) ---
    LampState alertState = LAMP_STATE_DEFAULT;
    switch(getActiveAlertType()) {
    case ALERT_ERROR:
        alertState = LAMP_STATE_ERROR;
        break;
    case ALERT_WARNING:
        alertState = LAMP_STATE_WARNING;
        break;
    case ALERT_OK:
        alertState = LAMP_STATE_SUCCESS;
        break;
    default:
        break;
    }
    // --- Hotspot wartet auf ein Gerät: Vorrang auch vor dem Wecker (per Bedienung ausgelöst);
    //     ein laufender Wecker läuft im Hintergrund weiter und erscheint danach wieder ---
    // Bedienung hat Vorrang: nach Drücken/Drehen bleibt die Animation für diesen Hotspot-Durchgang aus
    // (zurückgesetzt sobald der Hotspot nicht mehr wartet — Gerät verbunden oder Hotspot aus)
    bool apWaiting = isApWaitingForClient();
    if(!apWaiting)
        s_apAnimationDismissed = false;
    LampState overlay = alertState;
    // Bestätigungs-Komet (langer Druck bei laufendem WLAN) zeigt sich auch nach abgebrochener Warte-Animation
    if(overlay == LAMP_STATE_DEFAULT && ((apWaiting && !s_apAnimationDismissed) || isWifiConfirmActive())) {
        overlay = LAMP_STATE_AP_WAITING;
    }
    if(overlay != LAMP_STATE_DEFAULT) {
        // Beim Beginn einer Überlagerung den Zustand davor merken (nicht bei Überlagerung → Überlagerung)
        if(!isOverlayState(*s_lampState)) {
            s_stateBeforeAlert = *s_lampState;
        }
        *s_lampState = overlay;
        return;
    }
    if(isOverlayState(*s_lampState)) {
        // Überlagerung beendet → Zustand davor wiederherstellen und normal weiter prüfen;
        // updateLed() setzt die LEDs beim Zustandswechsel passend neu
        *s_lampState = s_stateBeforeAlert;
    }

    // --- Testlauf zu Ende (Zeit abgelaufen): Zustand von vorher, statt wie echt in den Sleep ---
    if(s_testRestore && currentTestRun() == TEST_RUN_NONE) {
        s_testRestore = false;
        if(*s_lampState == LAMP_STATE_ALARM || *s_lampState == LAMP_STATE_GOOD_NIGHT) {
            serialPrint("Test run ended, restoring state");
            *s_lampState = s_stateBeforeTest;
            return;
        }
    }

    // --- Alarm ---
    if(isAlarmActive()) {
        *s_lampState = LAMP_STATE_ALARM;
        return;
    }
    if(*s_lampState == LAMP_STATE_ALARM) {
        // Alarm gerade beendet → in Sleep wechseln (Nutzer soll explizit aufwecken)
        serialPrint("change from alarm to sleep mode");
        *s_lampState = LAMP_STATE_SLEEP;
        return;
    }

    // --- Gute-Nacht-Modus ---
    if(isGoodNightModeActive()) {
        *s_lampState = LAMP_STATE_GOOD_NIGHT;
        return;
    }
    if(*s_lampState == LAMP_STATE_GOOD_NIGHT) {
        serialPrint("Good night mode ended, returning to default lamp state");
        *s_lampState = LAMP_STATE_SLEEP;
        return;
    }

    // --- Feier-Modus ---
    if(isCelebrationActive()) {
        *s_lampState = LAMP_STATE_CELEBRATION;
        return;
    }

    // --- Sleep bleibt bestehen bis Nutzer aufweckt ---
    if(*s_lampState == LAMP_STATE_SLEEP) {
        return;
    }

    // --- Dauerhafte Systemwarnungen (nur wenn Warnungen aktiviert sind und die Lampe an ist;
    //     eine ausgeschaltete Lampe (Helligkeit 0) wird nie durch Warnungen eingeschaltet) ---
    if(s_settings->warningsEnabled && s_light->brightnessMode != 0) {
        time_t now = time(nullptr);
        if(now < 1577836800L) {
            // Systemzeit vor 2020 → nie synchronisiert (Epoch 0)
            *s_lampState = LAMP_STATE_SYS_ERROR;
            return;
        }
        // Alter der letzten Zeitquelle aus den Abgleich-Zeitpunkten im RTC-Speicher (clock_sync): Sie
        // überstehen den Deep Sleep — millis() beginnt nach jedem Aufwachen bei 0, darüber erschiene die
        // Warnung im Schlafbetrieb nie. Nach dem Einschalten (Speicher leer) gilt eine Schonfrist von 30 min.
        time_t lastSync = 0;
        for(uint8_t i = 0; i < CLOCK_SYNC_SOURCES; i++)
            if(lastClockSyncAt((ClockSyncSource)i) > lastSync)
                lastSync = lastClockSyncAt((ClockSyncSource)i);
        bool stale;
        if(lastSync == 0)
            stale = millis() > 30UL * 60 * 1000; // seit dem Einschalten noch kein Abgleich
        else
            stale = now - lastSync > 24L * 60 * 60; // letzte Zeitquelle über 24 h her
        if(stale) {
            *s_lampState = LAMP_STATE_SYS_WARNING;
            return;
        }
    }

    *s_lampState = LAMP_STATE_DEFAULT;
}

// Gibt den Namen eines Lampenzustands als Zeichenkette zurück (für Logging)
static const char* lampStateName(LampState s) {
    switch(s) {
    case LAMP_STATE_DEFAULT:     return "Default";
    case LAMP_STATE_ALARM:       return "Alarm";
    case LAMP_STATE_GOOD_NIGHT:  return "Good Night";
    case LAMP_STATE_ERROR:       return "Error";
    case LAMP_STATE_SUCCESS:     return "Success";
    case LAMP_STATE_WARNING:     return "Warning";
    case LAMP_STATE_SLEEP:       return "Sleep";
    case LAMP_STATE_CELEBRATION: return "Celebration";
    case LAMP_STATE_SYS_ERROR:   return "SysError: no time";
    case LAMP_STATE_SYS_WARNING: return "SysWarning: stale NTP";
    case LAMP_STATE_AP_WAITING:  return "AP waiting";
    default:                     return "Unknown";
    }
}

// Ereignistyp zum Zielzustand eines Zustandswechsels (für das Ereignisprotokoll)
static Ev lampStateEvent(LampState s) {
    switch(s) {
    case LAMP_STATE_DEFAULT:     return Ev::STATE_DEFAULT;
    case LAMP_STATE_ALARM:       return Ev::STATE_ALARM;
    case LAMP_STATE_GOOD_NIGHT:  return Ev::STATE_GOOD_NIGHT;
    case LAMP_STATE_ERROR:       return Ev::STATE_ERROR;
    case LAMP_STATE_SUCCESS:     return Ev::STATE_SUCCESS;
    case LAMP_STATE_WARNING:     return Ev::STATE_WARNING;
    case LAMP_STATE_SLEEP:       return Ev::STATE_SLEEP;
    case LAMP_STATE_CELEBRATION: return Ev::STATE_CELEBRATION;
    case LAMP_STATE_SYS_ERROR:   return Ev::STATE_SYS_ERROR;
    case LAMP_STATE_SYS_WARNING: return Ev::STATE_SYS_WARNING;
    case LAMP_STATE_AP_WAITING:  return Ev::STATE_AP_WAITING;
    default:                     return Ev::STATE_UNKNOWN;
    }
}

// Helligkeit für kurze Hinweise: Nutzer-Helligkeit, bei ausgeschalteter Lampe volle Helligkeit,
// damit der Hinweis sichtbar ist
static uint8_t alertBrightness() {
    return s_light->brightnessMode ? s_light->brightnessMode : 7;
}

// Setzt die LEDs beim Eintritt in einen neuen Lampenzustand (einmalig pro Zustandswechsel)
static void applyStateEntry(LampState state) {
    switch(state) {
    case LAMP_STATE_DEFAULT:
        setBrightnessLevel(s_light->brightnessMode);
        checkAndApplyColorMode(*s_light);
        break;
    case LAMP_STATE_CELEBRATION:
        startCelebrationEffect();
        break;
    case LAMP_STATE_SUCCESS:
        setBrightnessLevel(alertBrightness());
        setLedColor(COLOR_GREEN);
        setAnimationMode(0); // statisch
        break;
    case LAMP_STATE_ERROR:
        setBrightnessLevel(alertBrightness());
        setLedColor(COLOR_RED);
        setAnimationMode(0); // statisch
        break;
    case LAMP_STATE_WARNING:
        setBrightnessLevel(alertBrightness());
        setLedColor(COLOR_YELLOW);
        setAnimationMode(0); // statisch
        break;
    case LAMP_STATE_SYS_ERROR:
        // Nutzer-Helligkeit: Systemwarnungen treten nur bei eingeschalteter Lampe auf
        setBrightnessLevel(s_light->brightnessMode);
        setLedColor(COLOR_RED);
        setAnimationMode(0); // statisch
        break;
    case LAMP_STATE_SYS_WARNING:
        setBrightnessLevel(s_light->brightnessMode);
        setLedColor(COLOR_YELLOW);
        setAnimationMode(0); // statisch
        break;
    case LAMP_STATE_ALARM:
        applyLightSet(s_settings->alarmScene); // eigene Szene des Weckers (Einstellungen → Wecker)
        setBrightnessFine(getAlarmBrightness(s_settings->alarmLightCurve, s_settings->alarmDuration)); // sofort
        break;
    case LAMP_STATE_GOOD_NIGHT:
        // eigene Szene (Einstellungen → Schlafen) neu setzen (z. B. nach einem Alert) und Helligkeit sofort anwenden
        applyLightSet(s_settings->goodNightScene);
        setBrightnessFine(getGoodNightBrightness(s_settings->goodNightLightCurve, s_light->brightnessMode, s_settings->goodNightDuration));
        break;
    case LAMP_STATE_SLEEP:
        setBrightnessLevel(0); // Lampe ausschalten
        break;
    case LAMP_STATE_AP_WAITING:
        startApWaitingEffect();
        break;
    }
}

// Wendet LED-Effekte an wenn sich der Lampenzustand geändert hat; aktualisiert Helligkeit im laufenden Betrieb
void updateLed() {
    static LampState lastLampState;
    static unsigned long lastCheck = 0;
    unsigned long currentTime = millis();

    // --- Zustandswechsel erkennen und Übergangseffekte auslösen ---
    if(*s_lampState != lastLampState) {
        logEventf(lampStateEvent(*s_lampState), "State: %s -> %s", lampStateName(lastLampState),
                  lampStateName(*s_lampState));
    }
    if(*s_lampState != lastLampState) {
        applyStateEntry(*s_lampState);
    }
    lastLampState = *s_lampState;

    // --- Kurz-Aufblitzen (z.B. Button-Feedback) ---
    if(s_pendingFlash) {
        flashLeds(s_pendingFlash);
        s_pendingFlash = 0;
    }

    // --- Helligkeit nach der Kurve alle 100 ms, fein in 1/256-Stufen: Wecker und Gute Nacht werden so gleitend
    //     heller bzw. dunkler, ohne sichtbare Sprünge (nicht während der Vorschau aus dem Diagramm) ---
    if(currentTime - lastCheck < 100 || s_brightnessPreview) {
        return;
    }
    lastCheck = currentTime;

    static uint16_t lastFine = 0xFFFF; // zuletzt gesetzte feine Stufe (nur bei Änderung neu setzen)
    uint16_t fine;
    if(*s_lampState == LAMP_STATE_ALARM)
        fine = getAlarmBrightness(s_settings->alarmLightCurve, s_settings->alarmDuration);
    else if(*s_lampState == LAMP_STATE_GOOD_NIGHT)
        fine = getGoodNightBrightness(s_settings->goodNightLightCurve, s_light->brightnessMode, s_settings->goodNightDuration);
    else {
        lastFine = 0xFFFF; // beim nächsten Wecker/Gute Nacht sicher neu setzen
        return;
    }
    if(fine != lastFine) {
        lastFine = fine;
        setBrightnessFine(fine);
    }
}

// Bedienung (Drücken/Drehen) während der Hotspot-Animation bricht den Hotspot ab: Animation beenden,
// Hotspot ausschalten (Heimnetz bleibt) und den eigentlichen Zustand wiederherstellen.
// Rückgabe: true wenn abgebrochen wurde (der Aufrufer entscheidet, ob die Bedienung weiterwirkt).
bool dismissApAnimation() {
    if(*s_lampState != LAMP_STATE_AP_WAITING)
        return false;
    if(isWifiConfirmActive() && !isApWaitingForClient()) {
        // Nur der Bestätigungs-Komet: beenden, WLAN bleibt an
        wifiConfirmDismiss();
        *s_lampState = s_stateBeforeAlert;
        return true;
    }
    s_apAnimationDismissed = true;
    stopAccessPoint();
    *s_lampState = s_stateBeforeAlert;
    return true;
}

// Wechselt das Szene um delta Schritte (zyklisch) — Drehen bei gedrückter Taste.
// Ist die Lampe aus (Sleep oder Helligkeit 0), geht sie auf Stufe 1 an; Gute Nacht, Sleep und
// Systemwarnung wechseln in den Normalbetrieb. Ein wartender Hotspot wird abgebrochen.
void switchLightSet(int delta) {
    LightConfig& cfg = *s_light;
    if(cfg.setCount == 0 || delta == 0)
        return;
    dismissApAnimation();
    int n = cfg.setCount;
    cfg.activeSet = (uint8_t)((((int)cfg.activeSet + delta) % n + n) % n);

    bool wasOff = *s_lampState == LAMP_STATE_SLEEP || cfg.brightnessMode == 0;
    if(wasOff)
        cfg.brightnessMode = 1;
    switch(*s_lampState) {
    case LAMP_STATE_GOOD_NIGHT:
        stopGoodNightMode();
        *s_lampState = LAMP_STATE_DEFAULT;
        break;
    case LAMP_STATE_SLEEP:
    case LAMP_STATE_SYS_WARNING:
    case LAMP_STATE_SYS_ERROR:
        *s_lampState = LAMP_STATE_DEFAULT;
        break;
    default:
        break;
    }
    // Sofort anzeigen: im Normalbetrieb Set + Helligkeit (der Wecker behält seine eigene Szene)
    if(*s_lampState == LAMP_STATE_DEFAULT) {
        checkAndApplyColorMode(cfg);
        setBrightnessLevel(cfg.brightnessMode);
    }
    saveLightConfig(cfg, true);
    logEventf(Ev::SCENE_CHANGED, "Scene %u", cfg.activeSet + 1);
}

void previewBrightness(uint8_t level) {
    s_brightnessPreview = true;
    setBrightnessLevel(level);
}

void endBrightnessPreview() {
    if(!s_brightnessPreview)
        return;
    s_brightnessPreview = false;
    applyStateEntry(*s_lampState); // Farbe und Helligkeit des aktuellen Zustands wieder setzen
}

void startTestRun(TestRun kind) {
    // Zustand vor dem Lauf merken (nicht bei einem Lauf direkt nach einem anderen); ein unterbrochener echter
    // Wecker / Gute-Nacht-Modus kommt nicht wieder → dann Lampe an
    if(!s_testRestore) {
        const LampState before = getBaseLampState();
        s_stateBeforeTest = (before == LAMP_STATE_ALARM || before == LAMP_STATE_GOOD_NIGHT) ? LAMP_STATE_DEFAULT : before;
    }
    s_testRestore = true;
    stopActiveAlarm();
    stopGoodNightMode();
    if(kind == TEST_RUN_ALARM)
        startTestAlarm();
    else if(kind == TEST_RUN_GOOD_NIGHT)
        activateGoodNightMode(true);
    // den Zustand setzt checkLampState() im nächsten Durchlauf
}

void stopTestRun() {
    if(currentTestRun() == TEST_RUN_NONE)
        return;
    stopActiveAlarm();
    stopGoodNightMode();
    // gleich zurück in den Zustand von vorher (während eines Hinweises: der Zustand darunter)
    if(isOverlayState(*s_lampState))
        s_stateBeforeAlert = s_stateBeforeTest;
    else
        *s_lampState = s_stateBeforeTest;
    s_testRestore = false;
}

TestRun currentTestRun() {
    if(isTestAlarm())
        return TEST_RUN_ALARM;
    if(isGoodNightTest())
        return TEST_RUN_GOOD_NIGHT;
    return TEST_RUN_NONE;
}

uint32_t testRunLeftMs() {
    const uint32_t total = TEST_RUN_MINUTES * 60000u;
    const TestRun t = currentTestRun();
    const uint32_t el = t == TEST_RUN_ALARM ? alarmElapsedMs() : (t == TEST_RUN_GOOD_NIGHT ? goodNightElapsedMs() : total);
    return el < total ? total - el : 0;
}

// Lampe aus (Sleep) und kein Alert offen? Dann schaltet ein Klick sie nur ein — der Drehknopf löst ihn
// deshalb schon beim Drücken aus, damit ein langer Druck (WLAN) die Lampe nicht erst nach 2 s einschaltet
bool isLampSwitchedOff() {
    return *s_lampState == LAMP_STATE_SLEEP && getActiveAlertType() == ALERT_NONE;
}

// Reagiert auf kurzen Drucktaster-Druck: je nach Zustand stoppen oder Gute-Nacht starten
void onShortPress() {
    // Druck während der Hotspot-Animation: nur abbrechen, keine weitere Aktion (kein Blitz)
    if(dismissApAnimation())
        return;
    if(getActiveAlertType() != ALERT_NONE) {
        serialPrint("Clearing alert via button");
        stopAlert();
        // Zustand von vor dem Alert wiederherstellen (falls der Alert-Zustand schon aktiv war);
        // updateLed() setzt die LEDs beim Zustandswechsel passend neu
        if(isAlertState(*s_lampState)) {
            *s_lampState = s_stateBeforeAlert;
        }
        return;
    }
    if(*s_lampState == LAMP_STATE_SLEEP) {
        serialPrint("stopping sleep mode");
        *s_lampState = LAMP_STATE_DEFAULT;
        // Kein Blitz: Das Angehen der Lampe ist Rückmeldung genug — auch wenn der Druck weitergehalten wird und
        // nach 2 s das WLAN (blauer Komet) startet
        return;
    }
    s_testRestore = false; // Knopfdruck während eines Testlaufs: gilt wie beim echten (Lampe an)
    if(*s_lampState == LAMP_STATE_ALARM) {
        serialPrint("stop alarm");
        *s_lampState = LAMP_STATE_DEFAULT;
        stopActiveAlarm();
        s_pendingFlash = COLOR_RED;
        return;
    }
    if(*s_lampState == LAMP_STATE_GOOD_NIGHT) {
        serialPrint("stop good night");
        *s_lampState = LAMP_STATE_DEFAULT;
        stopGoodNightMode();
        s_pendingFlash = COLOR_RED;
        return;
    }
    if(*s_lampState == LAMP_STATE_CELEBRATION) {
        serialPrint("stop celebration");
        *s_lampState = LAMP_STATE_DEFAULT;
        stopCelebration();
        s_pendingFlash = COLOR_RED;
        return;
    }
    // Normalbetrieb → Gute-Nacht-Modus starten
    serialPrint("activate good night");
    activateGoodNightMode();
    s_pendingFlash = COLOR_GREEN;
}
