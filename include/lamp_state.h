#ifndef LAMP_STATE_H
#define LAMP_STATE_H
// Lampenzustands-Maschine: bestimmt den aktiven Betriebsmodus (Alarm, Gute Nacht,
// Alert, Sleep …) und steuert darüber die LED-Effekte.

#include "types.h"

// Initialisiert alle Zeiger auf den globalen Zustand (einmalig in setup() aufrufen)
void initLampState(LampState* pLampState, const SystemSettings* pSettings, LightConfig* pLight,
                   WiFiTestTracker* pWifiTracker);

// Setzt Farbe und Animation einer Szene auf die LEDs (Szenen, Wecker, Gute Nacht)
void applyLightSet(const LightSet& set);
// Wendet Farbe und Animation der aktiven Szene auf die LEDs an
void checkAndApplyColorMode(const LightConfig& config);
// Zeigt die Szene des aktuellen Zustands neu an (Wecker/Gute Nacht: eigene Szene, Normalbetrieb: aktive Szene;
// sonst nichts) — nach Änderungen aus der Weboberfläche
void applyLampLight();

// Zustandsmaschine: bestimmt anhand aller aktiven Modi welcher LED-Effekt gilt
void checkLampState();

// Zustand ohne Überlagerung: während eines kurzen Hinweises oder der Hotspot-Animation der Zustand davor
LampState getBaseLampState();

// Wendet den aktuellen Zustand auf die LEDs an (getrennt von checkLampState für bessere Kontrolle)
void updateLed();

// Kurzer Tastendruck: schaltet Lampe ein/aus oder beendet aktive Modi
void onShortPress();

// true, wenn die Lampe aus ist (Sleep, kein Alert) — ein Klick schaltet sie dann nur ein
bool isLampSwitchedOff();

// Bricht den wartenden Hotspot bei einer Bedienung (Drücken/Drehen) ab: Animation und Hotspot aus;
// beim Bestätigungs-Komet (langer Druck bei laufendem WLAN) nur die Animation; sonst ohne Wirkung
bool dismissApAnimation(); // true wenn abgebrochen wurde

// Testlauf aus Einstellungen → Töne: Wecker bzw. Gute Nacht sofort mit 1 min Dauer (Lautstärke-Kurve, Licht,
// Ansagen wie echt); ein laufender Wecker/Gute-Nacht-Modus wird dafür beendet. Am Ende (Zeit um oder Stopp) kommt
// der Zustand von vor dem Lauf zurück (Licht an bzw. aus wie vorher; war es Wecker/Gute Nacht: Licht an).
enum TestRun : uint8_t { TEST_RUN_NONE = 0, TEST_RUN_ALARM, TEST_RUN_GOOD_NIGHT };
void startTestRun(TestRun kind);
// Testlauf abbrechen, Zustand von vorher; ohne Testlauf ohne Wirkung
void stopTestRun();
TestRun currentTestRun();
uint32_t testRunLeftMs(); // Restzeit des Testlaufs (0 ohne)

// Vorschau beim Ziehen eines Helligkeits-Punkts im Diagramm: Lampe zeigt Stufe 0–7, bis endBrightnessPreview()
// den Zustand wiederherstellt (Farbe und Helligkeit wie vor der Vorschau). Periodische Anpassungen ruhen solange.
void previewBrightness(uint8_t level);
void endBrightnessPreview();

// Wechselt das Szene um delta Schritte (zyklisch); Drehen bei gedrückter Taste
void switchLightSet(int delta);

#endif // LAMP_STATE_H
