// LED-Steuerung — Implementierung
// WS2812FX auf PIN_LED_STRIP (RGBW, Anzahl aus SystemSettings); Status-LED auf PIN_STATUS_LED (invertierte Logik).
// Pins siehe include/pins.h.
#include <Arduino.h>
#include <WS2812FX.h>
#include "debug_utils.h"
#include "pins.h"
#include "led.h"
#include "level_curve.h" // levelFineToPwm, LEVEL_FINE_ONE

// Flash-Effekt (kurzes Aufblitzen): Der laufende Effekt wird nur angehalten, Modus, Farbe, Tempo und
// Effekt-Fortschritt bleiben unangetastet. Die Helligkeit steht allein in s_fine (siehe unten) und wird
// nach dem Flash daraus neu gesetzt — nie aus der Bibliothek zurückgelesen.
static bool          s_flashActive = false;  // Flash-Effekt läuft
static unsigned long s_flashStartMs = 0;     // Beginn des Flashs
static unsigned long s_flashDurationMs = 0;  // Dauer des Flashs

// Startlänge = Maximum; die tatsächliche Anzahl setzt ledInit()/setLedCount() per setLength()
static WS2812FX ws2812fx = WS2812FX(MAX_LED_COUNT, PIN_LED_STRIP, NEO_GRBW + NEO_KHZ800);
static uint8_t s_ledCount = DEFAULT_LED_COUNT; // aktuell angesteuerte Anzahl

// --- Flammen-Effekt (eigener WS2812FX-Modus) ---
// Jedes Pixel flackert unabhängig: zufällige Ziel-Intensität, weich angenähert, gelegentlich ein
// tieferer Einbruch. Die Farbe wird aus der Grundfarbe abgeleitet: Rot sinkt linear mit der
// Intensität, Grün/Blau quadratisch, Weiß kubisch → dunkle Phasen werden röter (Glut), helle
// gelblicher. So passt die Flamme zu jeder Lichtfarbe (Kerzenlicht = Kerze, Blau = Gasflamme).
#define FLAME_FRAME_MS 30 // Bildrate des Effekts
static uint8_t s_flameMode = FX_MODE_STATIC;       // von setCustomMode() vergebene Modus-Nummer
static uint8_t s_flameLevel[MAX_LED_COUNT];        // aktuelle Intensität je Pixel (0–255)
static uint8_t s_flameTarget[MAX_LED_COUNT];       // Ziel-Intensität je Pixel

// Skaliert einen Farbkanal mit der Intensität f (0–255), potenziert (1 = linear, 2 = quadratisch …)
static uint8_t flameChannel(uint8_t c, uint8_t f, uint8_t power) {
    uint32_t v = c;
    for(uint8_t i = 0; i < power; i++)
        v = v * f / 255;
    return (uint8_t)v;
}

// Ein Bild des Flammen-Effekts; Rückgabe = Wartezeit bis zum nächsten Bild (ms)
static uint16_t flameEffect() {
    uint32_t base = ws2812fx.getSegment()->colors[0]; // 0xWWRRGGBB
    uint8_t w = base >> 24, r = base >> 16, g = base >> 8, b = base;
    uint16_t len = ws2812fx.getLength();
    for(uint16_t n = 0; n < len && n < MAX_LED_COUNT; n++) {
        uint8_t cur = s_flameLevel[n], tgt = s_flameTarget[n];
        if(abs((int)cur - (int)tgt) < 6) {
            // Neues Ziel: meist hell (150–255), selten ein Einbruch (70–140) für lebendiges Flackern
            tgt = (ws2812fx.random8() < 25) ? 70 + ws2812fx.random8(70) : 150 + ws2812fx.random8(106);
            s_flameTarget[n] = tgt;
        }
        cur = cur + ((int)tgt - (int)cur) / 4; // weich annähern
        s_flameLevel[n] = cur;
        uint32_t c = ((uint32_t)flameChannel(w, cur, 3) << 24) | ((uint32_t)flameChannel(r, cur, 1) << 16)
            | ((uint32_t)flameChannel(g, cur, 2) << 8) | flameChannel(b, cur, 2);
        ws2812fx.setPixelColor(n, c);
    }
    return FLAME_FRAME_MS;
}

// Einzige gespeicherte Helligkeit: feine Stufe (Stufe 0–7 · 256, level_curve.h), s_level = gerundete Stufe.
// Der PWM-Wert wird immer daraus berechnet (levelFineToPwm: geometrisch gestuft, Faktor ~1,53 je Stufe — das Auge
// empfindet Helligkeit logarithmisch; dazwischen fein, damit Wecker und Gute Nacht ohne Sprünge blenden).
// (Die Bibliothek eignet sich nicht als Speicher: WS2812FX::setBrightness() schreibt den Wert roh,
// Adafruit_NeoPixel::getBrightness() zieht aber 1 ab — Zurücklesen machte die Lampe bei jedem Flash dunkler.)
static uint16_t s_fine = 0;
static uint8_t s_level = 0;

// Stufe → PWM-Wert (ganze Stufen)
static uint8_t levelToPwm(uint8_t level) {
    return levelFineToPwm((uint16_t)(level > 7 ? 7 : level) * LEVEL_FINE_ONE);
}

// Initialisiert LEDs (ledCount Pixel) mit Startfarbe und startet den Animationsmotor
void ledInit(uint8_t ledCount) {
    statusLedInit();
    ws2812fx.init();
    // Erst alle möglichen Pixel löschen (falls vorher mehr LEDs aktiv waren), dann Länge setzen
    ws2812fx.clear();
    ws2812fx.show();
    s_ledCount = ledCount;
    ws2812fx.setLength(ledCount);
    s_flameMode = ws2812fx.setCustomMode(F("Flamme"), flameEffect);
    for(uint8_t n = 0; n < MAX_LED_COUNT; n++)
        s_flameLevel[n] = s_flameTarget[n] = 200;
    ws2812fx.setSpeed(200);
    ws2812fx.start();
    ws2812fx.setColor(0xFFC896);
}

// Ändert die Anzahl der LEDs sofort (1–MAX_LED_COUNT). Vorher wird der ganze Streifen gelöscht,
// sonst würden wegfallende Pixel mit der letzten Farbe weiterleuchten.
void setLedCount(uint8_t count) {
    if(count < 1 || count > MAX_LED_COUNT || count == s_ledCount)
        return;
    ws2812fx.setLength(MAX_LED_COUNT);
    ws2812fx.clear();
    ws2812fx.show();
    ws2812fx.setLength(count);
    s_ledCount = count;
    ws2812fx.trigger(); // Effekt mit neuer Länge sofort neu zeichnen
}

// Beendet einen laufenden Flash und setzt den Effekt dort fort, wo er angehalten wurde. Wird auch von allen
// Settern aufgerufen: Eine Änderung während des Flashs (z. B. Drehen direkt nach dem Klick) setzt so auf dem
// alten Zustand auf und wird nicht vom Flash-Ende wieder überschrieben.
static void endFlash() {
    if(!s_flashActive)
        return;
    s_flashActive = false;
    ws2812fx.setBrightness(levelFineToPwm(s_fine));
    if(s_fine == 0) {
        ws2812fx.strip_off(); // Lampe war aus: Flash-Pixel löschen, Effekt bleibt gestoppt
    } else {
        ws2812fx.resume();  // nicht start(): das würde den Effekt (z. B. Atmen) von vorn beginnen
        ws2812fx.trigger(); // Flash-Pixel sofort mit dem Effekt überschreiben
    }
}

// Muss in der Hauptschleife aufgerufen werden: beendet einen abgelaufenen Flash
void ledUpdate() {
    if(s_flashActive && millis() - s_flashStartMs >= s_flashDurationMs) // überlaufsicher
        endFlash();
    ws2812fx.service();
}

// Blendet kurz alle LEDs in einer Farbe auf; der laufende Effekt pausiert so lange.
// Helligkeit = aktuelle Stufe, mindestens Stufe 6, damit der Flash auch bei dunkler Lampe sichtbar ist.
void flashLeds(uint32_t color, unsigned long durationMs) {
    endFlash(); // zweiter Flash während des ersten: vom ursprünglichen Zustand ausgehen
    if(ws2812fx.isRunning())
        ws2812fx.pause(); // hält den Effekt samt Fortschritt an
    ws2812fx.setBrightness(levelToPwm(s_level < 6 ? 6 : s_level));
    for(uint16_t n = 0; n < ws2812fx.getLength(); n++)
        ws2812fx.setPixelColor(n, color); // nach setBrightness(): Adafruit skaliert beim Schreiben
    ws2812fx.show();

    s_flashStartMs = millis();
    s_flashDurationMs = durationMs;
    s_flashActive = true;
}

// Farbe für Stufe 1–6 und für Stufe 7 ("Boost": zusätzliche Farb-Chips für mehr Licht)
static uint32_t s_baseColor = 0;
static uint32_t s_boostColor = 0;

// Mischt zwei Farben (0xWWRRGGBB) je Kanal: u = 0 → a, u = 256 → b
static uint32_t mixColor(uint32_t a, uint32_t b, uint32_t u) {
    uint32_t out = 0;
    for(int sh = 0; sh < 32; sh += 8) {
        const int32_t ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
        out |= (uint32_t)(ca + (cb - ca) * (int32_t)u / 256) << sh;
    }
    return out;
}

// Zeigt die zur aktuellen Stufe passende Farbe: bis Stufe 6 die Normalfarbe, auf Stufe 7 die Boost-Farbe,
// dazwischen (fein, Wecker/Gute Nacht) gemischt — sonst gäbe es beim Übergang einen sichtbaren Farbsprung
static void applyColorForLevel() {
    const uint16_t six = 6 * LEVEL_FINE_ONE;
    uint32_t color = s_fine <= six ? s_baseColor : mixColor(s_baseColor, s_boostColor, s_fine - six);
    if(color != ws2812fx.getColor())
        ws2812fx.setColor(color);
}

// Setzt eine Farbe für alle Stufen (Hinweise, Warnungen)
void setLedColor(uint32_t color) {
    setLedColors(color, color);
}

// Setzt Normal- und Boost-Farbe (0xWWRRGGBB); die Boost-Farbe gilt nur auf Stufe 7
void setLedColors(uint32_t baseColor, uint32_t boostColor) {
    endFlash();
    s_baseColor = baseColor;
    s_boostColor = boostColor;
    applyColorForLevel();
}

// Animationsmodus für Farben: 1 = Atmen, 2 = Flamme, sonst statisch. Setzt auch Effekt-Optionen
// zurück (z. B. die Schweif-Länge der Hotspot-Animation). Läuft dieselbe Animation schon, bleibt sie unangetastet:
// WS2812FX::setMode() beginnt sie von vorn (Atmen sichtbar ab dunkel) — das soll beim erneuten Anwenden derselben
// Szene (Vorschau beendet, Einstellung gespeichert) nicht passieren. Helligkeit und Farbe setzen sie nie zurück.
void setAnimationMode(uint8_t mode) {
    endFlash();
    ws2812fx.setOptions(0, NO_OPTIONS);
    const uint8_t fx = mode == 1 ? FX_MODE_BREATH : (mode == 2 ? s_flameMode : FX_MODE_STATIC);
    if(ws2812fx.getMode() != fx)
        ws2812fx.setMode(fx);
}

void setAnimationSpeed(uint16_t speed) {
    endFlash();
    serialPrintf("Setting animation speed to %u", (unsigned)speed);
    ws2812fx.setSpeed(speed);
}

static void applyBrightness(uint16_t fine, bool draw); // weiter unten

// Setzt Helligkeit über Stufe 0–7 und zeigt das Ergebnis sofort an.
// 0 = aus (Strip wird explizit mit 0 beschrieben, damit WS2812 nicht im letzten Zustand bleiben),
// 1–7 = an (start falls nötig + trigger + service); Stufe 7 zeigt zusätzlich die Boost-Farbe.
void setBrightnessLevel(uint8_t level) {
    if(level > 7) level = 7;
    serialPrintf("Setting brightness level to %u (mapped to %u)", (unsigned)level, (unsigned)levelToPwm(level));
    applyBrightness((uint16_t)level * LEVEL_FINE_ONE, true);
}

// Setzt die Helligkeit als feine Stufe (Stufe · 256, 0–7 · 256) ohne Log — für das gleitende Heller-/Dunklerwerden
// von Wecker und Gute Nacht (lamp_state.cpp, alle 100 ms, nur wenn sich der Wert ändert). Eine laufende Animation
// (Atmen, Flamme) übernimmt den Wert mit ihrem nächsten Bild — ein erzwungenes Bild bei jedem Schritt ließe sie
// schneller laufen; nur statisches Licht wird sofort neu gezeichnet.
void setBrightnessFine(uint16_t fine) {
    applyBrightness(fine, ws2812fx.getMode() == FX_MODE_STATIC);
}

// Gemeinsamer Teil: feine Stufe setzen und anzeigen; draw = sofort ein Bild zeichnen (trigger + service)
static void applyBrightness(uint16_t fine, bool draw) {
    if(fine > 7 * LEVEL_FINE_ONE) fine = 7 * LEVEL_FINE_ONE;
    endFlash(); // Flash beenden, bevor die neue Stufe gilt
    s_fine = fine;
    s_level = (uint8_t)((fine + LEVEL_FINE_ONE / 2) / LEVEL_FINE_ONE);
    applyColorForLevel();
    const uint8_t bv = levelFineToPwm(fine);

    if(fine == 0) {
        ws2812fx.setBrightness(0);
        if(ws2812fx.isRunning()) ws2812fx.stop(); // stop() löscht den Strip bereits ...
        ws2812fx.strip_off();                     // ... und hier sicherheitshalber immer: clear() + show()
    } else {
        if(!ws2812fx.isRunning()) {
            ws2812fx.start();
            draw = true; // war aus: gleich zeigen
        }
        ws2812fx.setBrightness(bv);
        if(draw) {
            ws2812fx.trigger();
            ws2812fx.service();
        }
    }
}

// Hotspot-Warte-Animation: blauer Lichtpunkt läuft von vorn nach hinten, Schweif wird nach hinten
// dunkler (WS2812FX-Komet). Ein Durchlauf über alle Pixel dauert AP_ANIM_CYCLE_MS.
#define AP_ANIM_COLOR 0x000060FF  // angenehmes Blau (0xWWRRGGBB)
#define AP_ANIM_CYCLE_MS 1200     // nicht zu schnell, nicht zu träge
#define AP_ANIM_LEVEL 5           // feste Helligkeitsstufe, damit sie auch bei ausgeschalteter Lampe sichtbar ist
void startApWaitingEffect() {
    setBrightnessLevel(AP_ANIM_LEVEL);
    setLedColor(AP_ANIM_COLOR);
    // Erst alle Pixel blau: der Komet blendet vorhandene Pixel nur langsam aus — sonst blieben sie
    // kurz in der alten Farbe stehen
    for(uint16_t n = 0; n < ws2812fx.getLength(); n++)
        ws2812fx.setPixelColor(n, AP_ANIM_COLOR);
    ws2812fx.show();
    ws2812fx.setMode(FX_MODE_COMET);
    ws2812fx.setSpeed(AP_ANIM_CYCLE_MS);
    ws2812fx.setOptions(0, FADE_MEDIUM); // Schweif über etwa 2–3 Pixel
}

// Startet den Regenbogen-Effekt für den Feier-Modus
void startCelebrationEffect() {
    ws2812fx.setMode(FX_MODE_RAINBOW);
    ws2812fx.setSpeed(1000);
    setBrightnessLevel(7);
}

void statusLedInit() {
    pinMode(PIN_STATUS_LED, OUTPUT);
    statusLedOff(); // invertierte Logik: HIGH = aus, sonst leuchtet LED sofort dauerhaft
}

// Status-LED an: LOW = an (invertierte Logik auf dem Board)
void statusLedOn() {
    digitalWrite(PIN_STATUS_LED, LOW);
}

void statusLedOff() {
    digitalWrite(PIN_STATUS_LED, HIGH);
}

// Zeitraster des Status-Blinkmusters (ms)
#define STATUS_BLINK_ON_MS 100   // Dauer eines Aufblinkens
#define STATUS_BLINK_GAP_MS 200  // Abstand zwischen zwei Blinks
#define STATUS_PAUSE_MS 2000     // Pause nach der Blinkfolge

#define STATUS_SLOW_ON_MS 2000   // WLAN aus: lang an ...
#define STATUS_SLOW_OFF_MS 4000  // ... und lang aus

// Status-LED (Bedeutung siehe wifiStatusBlinkCount()). Muss aus loop() aufgerufen werden.
// blinkCount 0: langsam blinken (2 s an, 4 s aus); 1–3: so oft kurz aufblinken, Pause, von vorn.
// Die Position im Muster ergibt sich direkt aus millis() — kein eigener Zustand nötig.
static bool s_statusLedEnabled = true; // Einstellung Debug

// Status-LED an/aus (aus = dauerhaft dunkel)
void setStatusLedEnabled(bool enabled) {
    s_statusLedEnabled = enabled;
    if(!enabled)
        statusLedOff();
}

void statusLedTick(uint8_t blinkCount) {
    static bool ledOn = false;
    if(!s_statusLedEnabled) {
        if(ledOn) {
            ledOn = false;
            statusLedOff();
        }
        return;
    }
    bool on;
    if(blinkCount == 0) {
        on = millis() % (STATUS_SLOW_ON_MS + STATUS_SLOW_OFF_MS) < STATUS_SLOW_ON_MS;
    } else {
        const unsigned long step = STATUS_BLINK_ON_MS + STATUS_BLINK_GAP_MS;
        const unsigned long blinkPart = (unsigned long)blinkCount * step;
        unsigned long pos = millis() % (blinkPart + STATUS_PAUSE_MS);
        on = pos < blinkPart && (pos % step) < STATUS_BLINK_ON_MS;
    }
    if(on != ledOn) { // nur bei Änderung schreiben
        ledOn = on;
        on ? statusLedOn() : statusLedOff();
    }
}
