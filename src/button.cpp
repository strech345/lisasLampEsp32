// Drehencoder- und Tastersteuerung — Implementierung
#include "button.h"
#include "pins.h"

#include <functional>

#include "AiEsp32RotaryEncoder.h"
#include "Arduino.h"
#include "alerts.h"
#include "lamp_state.h"
#include "led.h"
#include "good_night.h"
#include "store.h"
#include "event_log.h"
#include "debug_utils.h"
#include "wifi_controller.h"
#include "web_commands.h"

static FullConfig* s_appConfig = nullptr;
static LampState* s_lampState = nullptr;
static WiFiTestTracker* s_wifiTracker = nullptr;

// Flanken pro Rastung des KY-040 (voller Quadratur-Zyklus). Die Bibliothek zählt mit Schrittweite 1
// (Rohflanken); das Umrechnen auf Rastungen passiert in handleRotation().
#define ROTARY_ENCODER_STEPS 4

const unsigned long shortPressAfterMiliseconds = 50;   // kürzer = Prellen, kein Klick
const unsigned long shortPressMaxMs = 500;             // länger gehalten = kein Klick (bis 2 s: gar nichts)
// Boot-Taste: Werksreset erst nach 10 s Halten — ein versehentlicher Druck (Gehäuse, beim Anstecken) darf
// nicht alle Einstellungen inkl. WLAN löschen. Ab 2 s blinkt die Lampe rot als Countdown, ab 7 s schneller;
// Loslassen vorher bricht ab.
const unsigned long longPressAfterMiliseconds = 10000;
const unsigned long bootCountdownStartMs = 2000; // ab hier rotes Blinken
const unsigned long bootCountdownFastMs = 7000;  // ab hier schnelles Blinken (gleich ist es so weit)
const unsigned long rotaryLongPressMs = 2000;              // Drehknopf: Hotspot (nur ohne Drehen)

// Wurde während des aktuellen Drückens am Drehknopf gedreht? (Set-Wechsel → kein kurzer/langer Druck)
static bool s_rotatedWhileHeld = false;

static RotaryEncoderCallback _rotaryEncoderCallback;

// Schrittweite 1 = Rohflanken; letzter Parameter false = interne Pullups statt Pulldowns
// (das KY-040-Modul hat eigene Pullups, interne Pulldowns würden dagegen arbeiten)
static AiEsp32RotaryEncoder rotaryEncoder = AiEsp32RotaryEncoder(PIN_ENCODER_DT, PIN_ENCODER_CLK,
                                                          PIN_ENCODER_SW, -1, 1, false);

// Zustand für die Drucktaster-Erkennung
struct LampButtonState {
    unsigned long lastTimeButtonDown = 0;
    bool wasButtonDown = false;
    bool longPressHandled = false;
    // Klick schon während des Drückens ausgelöst (Lampe war aus) bzw. Weck-Druck → beim Loslassen kein Klick
    bool shortPressHandled = false;
};

// Drucktaster des Drehknopfs (auf Dateiebene, damit initRotaryEncoder() einen Weck-Druck ausblenden kann)
static LampButtonState s_rotaryState;

// Rastungs-Erkennung: Ruhepegel der beiden Encoder-Pins (beim Start gelernt) und Rohzählerstand
// der zuletzt ausgewerteten Rastung
static int s_restDt = HIGH;
static int s_restClk = HIGH;
static long s_lastDetentPos = 0;

// Speichert Zeiger auf den globalen Zustand für die Callback-Funktionen
void initButtonCallbacks(FullConfig* pAppConfig, LampState* pLampState, WiFiTestTracker* pWifiTracker) {
    s_appConfig = pAppConfig;
    s_lampState = pLampState;
    s_wifiTracker = pWifiTracker;
}

// Callback für alle Encoder-Ereignisse: Drehen, kurzer Druck, langer Druck und Boot-Button
void myRotaryEncoderCallback(RotaryEncoderEventType eventType, int16_t value) {
    switch(eventType) {
    case RotaryEncoderEventType::ShortClick:
        serialPrint("ShortClick Event!");
        onShortPress();
        break;
    case RotaryEncoderEventType::LongClick:
        // Langer Druck (2 s, ohne Drehen): Hotspot einschalten — ohne Blitz, der blaue Komet (Warte-Animation)
        // ist Rückmeldung genug (der frühere gelbe Blitz wirkte auf den LEDs grün)
        serialPrint("LongClick Event!");
        logEventf(Ev::BUTTON_WIFI_LONG_PRESS, "WiFi started (long press)");
        startWifi();
        break;
    case RotaryEncoderEventType::Rotate: {
        // Drehen bei gedrückter Taste: Szene wechseln (statt Helligkeit), kein Hotspot für diesen Druck
        if(rotaryEncoder.isEncoderButtonDown()) {
            s_rotatedWhileHeld = true;
            switchLightSet(value);
            break;
        }
        // Bedienung hat Vorrang vor der Hotspot-Animation
        dismissApAnimation();
        // Helligkeit ändern (0–7) mit relativer Steuerung, sofort speichern und anwenden
        int currentBrightness = s_appConfig->brightnessMode;
        int newBrightness = currentBrightness + value;
        serialPrintf("Rotary encoder rotated by %d, changing brightness from %d to %d", (int)value, currentBrightness,
                     newBrightness);

        // Begrenzungen intern prüfen (0-7)
        if(newBrightness < 0)
            newBrightness = 0;
        if(newBrightness > 7)
            newBrightness = 7;

        if(newBrightness == currentBrightness)
            break; // Keine Änderung

        s_appConfig->brightnessMode = (byte)newBrightness;
        serialPrintf("Brightness mode changed by %d to: %d", (int)value, newBrightness);
        setBrightnessLevel(s_appConfig->brightnessMode); // setzt Helligkeit und zeigt sofort an
        saveFullConfig(*s_appConfig, true);
        // Drehen heißt "Lampe benutzen": Gute-Nacht wirklich beenden, Sleep/Systemwarnung → Default,
        // damit Zustand und LEDs konsistent sind. Alarm und Alerts bleiben unverändert.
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
        break;
    }
    case RotaryEncoderEventType::ShortBootClick:
        // Reserviert — aktuell ohne Funktion
        serialPrint("ShortBootClick Event!");
        break;
    case RotaryEncoderEventType::LongBootClick:
        // Boot-Taste 10 s gehalten: Werksreset über denselben verzögerten Weg wie /factory_reset
        // (web_commands.cpp: Einstellungen zurücksetzen, Neustart nach ~500 ms) — kein delay() in loop()
        serialPrint("LongBootClick Event!");
        logEventf(Ev::BUTTON_FACTORY_RESET, "Factory reset (BOOT button)");
        startAlert(ALERT_ERROR, 2000); // rot bis zum Neustart
        queueWebCommand(STATE_CHANGE_FACTORY_RESET, nullptr);
        break;
    }
}

// Interrupt-Handler: wird vom Encoder-Chip aufgerufen bei jeder Pegelwechsel
void IRAM_ATTR readEncoderISR() {
    rotaryEncoder.readEncoder_ISR();
}

// Initialisiert Encoder-Pins
void initRotaryEncoder(byte value, RotaryEncoderCallback callback) {
    pinMode(PIN_BOOT_BUTTON, INPUT_PULLUP);
    _rotaryEncoderCallback = callback;
    rotaryEncoder.begin();
    rotaryEncoder.setup(readEncoderISR);
    // Beschleunigung aus: sie addiert bei schnellem Drehen Extra-Flanken, danach passt die Zählung
    // nicht mehr zu den Rastungen und einzelne Rastungen gehen verloren
    rotaryEncoder.setAcceleration(0);
    pinMode(PIN_ENCODER_DT, INPUT_PULLUP);
    pinMode(PIN_ENCODER_CLK, INPUT_PULLUP);
    delay(2); // Pullups einschwingen lassen
    // Ruhepegel lernen: beim Start steht der Knopf in einer Rastung
    s_restDt = digitalRead(PIN_ENCODER_DT);
    s_restClk = digitalRead(PIN_ENCODER_CLK);
    if(s_restDt != s_restClk) { // unplausibel (gerade zwischen zwei Rastungen) → KY-040-Standard
        s_restDt = HIGH;
        s_restClk = HIGH;
    }
    s_lastDetentPos = rotaryEncoder.readEncoder();
    serialPrintf("Encoder: Ruhepegel DT=%d CLK=%d", (int)s_restDt, (int)s_restClk);

    // Knopf beim Start noch gedrückt (Aufwecken per Druck, die Lampe ist nach ~0,35 s bereit und schon an):
    // Der Weck-Druck zählt als der Klick, der die Lampe eingeschaltet hat. Das Loslassen darf daher keinen
    // weiteren Klick auslösen (sonst onShortPress() → Gute Nacht direkt nach dem Einschalten). Hält man
    // weiter, startet nach 2 s wie gewohnt das WLAN (langer Druck bleibt erlaubt).
    if(rotaryEncoder.isEncoderButtonDown()) {
        s_rotaryState.wasButtonDown = true;
        s_rotaryState.longPressHandled = false;
        s_rotaryState.shortPressHandled = true;
        s_rotaryState.lastTimeButtonDown = millis();
        serialPrint("Encoder: Taste beim Start gedrückt (Aufwecken) — Halten startet das WLAN");
    }
}


// Allgemeine Drucktaster-Logik: erkennt kurzen und langen Druck (ab longMs, noch während des Haltens),
// verhindert Doppelauslösung. rotated != nullptr: wurde währenddessen gedreht, entfällt beides.
// earlyClick != nullptr: liefert true, wenn der Klick schon beim Drücken (nach der Entprellzeit) auslösen
// soll statt erst beim Loslassen — dann folgt beim Loslassen kein Klick mehr, der lange Druck bleibt möglich.
void process_button(bool isDown, LampButtonState& state, RotaryEncoderEventType shortEvent,
                    RotaryEncoderEventType longEvent, unsigned long currentMillis, unsigned long longMs,
                    bool* rotated = nullptr, bool (*earlyClick)() = nullptr) {
    if(isDown) {
        if(!state.wasButtonDown) {
            // Taste frisch gedrückt → Zeitstempel merken
            state.lastTimeButtonDown = currentMillis;
            state.longPressHandled = false;
            state.shortPressHandled = false;
            if(rotated)
                *rotated = false;
        } else if(earlyClick && !state.shortPressHandled && !state.longPressHandled && !(rotated && *rotated)
                  && currentMillis - state.lastTimeButtonDown >= shortPressAfterMiliseconds && earlyClick()) {
            // Entprellzeit vorbei und die Lampe ist aus → sofort einschalten wie beim Klick
            if(_rotaryEncoderCallback) {
                _rotaryEncoderCallback(shortEvent, 0);
            }
            state.shortPressHandled = true;
        } else if(!state.longPressHandled && !(rotated && *rotated)
                  && (currentMillis - state.lastTimeButtonDown >= longMs)) {
            // Langer Druck erkannt → einmal auslösen
            if(_rotaryEncoderCallback) {
                _rotaryEncoderCallback(longEvent, 0);
            }
            state.longPressHandled = true;
        }
        state.wasButtonDown = true;
        return;
    }

    // Taste losgelassen: kurzer Druck wenn kein langer Druck stattfand und nicht gedreht wurde
    if(state.wasButtonDown && !state.longPressHandled && !state.shortPressHandled && !(rotated && *rotated)) {
        // Nur ein wirklich kurzer Klick (50–500 ms) löst eine Aktion aus; länger gehalten, aber vor dem
        // langen Druck losgelassen → keine Aktion
        unsigned long held = currentMillis - state.lastTimeButtonDown;
        if(held >= shortPressAfterMiliseconds && held <= shortPressMaxMs) {
            if(_rotaryEncoderCallback) {
                _rotaryEncoderCallback(shortEvent, 0);
            }
        }
    }
    state.wasButtonDown = false;
}

// Drehknopf-Taster: Ist die Lampe aus, schaltet schon das Drücken sie ein (nicht erst das Loslassen) —
// hält man weiter, startet nach 2 s zusätzlich das WLAN
void handle_rotary_button(unsigned long currentMillis) {
    process_button(rotaryEncoder.isEncoderButtonDown(), s_rotaryState, RotaryEncoderEventType::ShortClick,
                   RotaryEncoderEventType::LongClick, currentMillis, rotaryLongPressMs, &s_rotatedWhileHeld,
                   isLampSwitchedOff);
}

// Boot-Taste: kurzer Druck (ohne Funktion) und Werksreset nach 10 s; während des Haltens rotes Blinken
// als Countdown (ab 2 s jede Sekunde, ab 7 s viermal pro Sekunde)
void handle_boot_button(unsigned long currentMillis) {
    static LampButtonState bootState;
    static unsigned long lastBlinkMs = 0;
    bool down = digitalRead(PIN_BOOT_BUTTON) == LOW;
    if(down && bootState.wasButtonDown && !bootState.longPressHandled) {
        unsigned long held = currentMillis - bootState.lastTimeButtonDown;
        if(held >= bootCountdownStartMs) {
            unsigned long interval = held >= bootCountdownFastMs ? 250 : 1000;
            if(currentMillis - lastBlinkMs >= interval) {
                lastBlinkMs = currentMillis;
                flashLeds(0x00FF0000, 120); // rot
                if(held < bootCountdownStartMs + 50)
                    logEventf(Ev::BUTTON_FACTORY_COUNTDOWN, "BOOT held: factory reset countdown");
            }
        }
    }
    process_button(down, bootState, RotaryEncoderEventType::ShortBootClick, RotaryEncoderEventType::LongBootClick,
                   currentMillis, longPressAfterMiliseconds);
}

// Wertet Drehungen rastungsgenau aus: Erst wenn der Knopf wieder in einer Rastung steht (beide Pins
// auf Ruhepegel), wird die seit der letzten Rastung gezählte Flankenzahl auf ganze Rastungen gerundet
// und gemeldet. Danach wird der Bezugspunkt neu gesetzt → verlorene oder doppelte Flanken (Prellen)
// verschieben die Zählung nicht dauerhaft, und keine Rastung wird verschluckt.
void handleRotation() {
    if(!_rotaryEncoderCallback)
        return;
    if(digitalRead(PIN_ENCODER_DT) != s_restDt || digitalRead(PIN_ENCODER_CLK) != s_restClk)
        return; // Knopf steht zwischen zwei Rastungen → abwarten
    long pos = rotaryEncoder.readEncoder();
    long delta = pos - s_lastDetentPos;
    s_lastDetentPos = pos;
    // |delta| < 2: nur Prellen in der Rastung → ignorieren
    if(delta > -2 && delta < 2)
        return;
    // Auf ganze Rastungen runden; mindestens eine (bei 2–3 Flanken fehlten Flanken, gedreht wurde trotzdem)
    long detents = (delta + (delta > 0 ? ROTARY_ENCODER_STEPS / 2 : -ROTARY_ENCODER_STEPS / 2)) / ROTARY_ENCODER_STEPS;
    if(detents == 0)
        detents = delta > 0 ? 1 : -1;
    if(detents > 7) detents = 7;   // Wertebereich der Helligkeit, schützt vor int16-Überlauf
    if(detents < -7) detents = -7;
    _rotaryEncoderCallback(RotaryEncoderEventType::Rotate, (int16_t)detents);
}

// Läuft in der Hauptschleife: Drehbewegung sofort, Taster alle 20ms (Debounce)
void rotary_loop() {
    if(!_rotaryEncoderCallback) {
        return;
    }

    // Drehbewegung braucht kein Debounce — sofort prüfen für minimale Latenz
    handleRotation();

    // Taster alle 20ms prüfen (Debounce gegen Prellen)
    unsigned long currentMillis = millis();
    static unsigned long previousMillis = 0;
    if(currentMillis - previousMillis >= 20) {
        previousMillis = currentMillis;
        handle_rotary_button(currentMillis);
        handle_boot_button(currentMillis);
    }
}
