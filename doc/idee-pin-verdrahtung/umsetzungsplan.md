# Umsetzungsplan: Pins frei zuweisen

_Stand: Dezember 2026 · Grundlage: Firmware-Stand auf Branch `cleanup2026` · Bedienung und Regeln: [README.md](README.md)_

Ziel: Die Firmware liest die GPIO-Belegung beim Start aus den Einstellungen statt aus den Konstanten in
`include/pins.h`. Die Weboberfläche bekommt die Verdrahtungs-Ansicht aus [`prototyp.html`](prototyp.html).
Die Werte in `pins.h` bleiben die Standardbelegung.

## Machbarkeit (geprüft im Code)

Alle Module richten ihre Pins erst zur Laufzeit ein, die Einstellungen werden in `setup()` vor allen Modulen
geladen (`src/main.cpp`, `loadSystemSettingsOrDefault` vor `ledInit` und den `init…`-Aufrufen).
Nur zwei Stellen legen Pins schon bei der statischen Initialisierung fest.

| Stelle | Heute | Änderung |
|---|---|---|
| `src/led.cpp:24` | `static WS2812FX ws2812fx(MAX_LED_COUNT, PIN_LED_STRIP, …)` | in `ledInit()` `ws2812fx.setPin(pin)` (WS2812FX erbt von Adafruit_NeoPixel) |
| `src/led.cpp:240–250` | Status-LED `PIN_STATUS_LED` | bleibt fest (G8, auf der Platine) |
| `src/button.cpp:44–45` | `static AiEsp32RotaryEncoder rotaryEncoder(PIN_ENCODER_DT, PIN_ENCODER_CLK, PIN_ENCODER_SW, …)` | Encoder erst in der Init anlegen (Zeiger oder Platzierungs-new), alle Aufrufe `rotaryEncoder.` anpassen |
| `src/button.cpp:153–165, 248, 272` | `pinMode`/`digitalRead` auf Encoder-Pins, Boot-Taster | Encoder-Pins aus der Belegung; Boot-Taster bleibt fest (G9) |
| `src/sleep_manager.cpp:45–47, 128–149` | Hold und Wakeup auf `PIN_ENCODER_SW`/`PIN_ENCODER_CLK` | Pins aus der Belegung; Wakeup nur, wenn der Pin RTC-fähig ist (G0–G5) |
| `src/rds_clock.cpp:306–362` | `Wire.begin(PIN_RDS_SDA, PIN_RDS_SCL)`, `PIN_RDS_POWER` | Pins aus der Belegung |
| `src/audio.cpp:48, 74` | I²S `gpio_cfg` aus `PIN_I2S_*` | Pins aus der Belegung |
| `src/debug_utils.cpp:75` | `Serial.begin(115200)` mit Standard-Pins (UART0) | nach dem Laden der Einstellungen `Serial.setPins(rx, tx)`, falls abweichend |
| `src/rtc_crystal.cpp` | Quarz an G0/G1 | bleibt fest (Hardware) |

Fest bleiben aus Hardwaregründen: Quarz G0/G1, Status-LED G8, Boot-Taster G9, ROM-Startmeldungen auf G21,
Wakeup nur an G0–G5. I²C, I²S, LED-Daten (RMT) und UART lassen sich über die GPIO-Matrix frei legen.

## Projektregeln, die hier gelten

- **Kleine Commits**, jeder Schritt einzeln; nur committen, wenn die Nutzerin es ausdrücklich sagt.
- **Keine Migration** für NVS-Einstellungen; ein Zurücksetzen beim Update ist in Ordnung.
- **Kein neuer NVS-Schlüssel:** Neue Felder kommen in die bestehende `SystemSettings` (`include/types.h:88`).
- **Doku auf Deutsch**, jede Datei mit Kopfkommentar, jede Funktion kommentiert; `doc/hardware.md` und
  `doc/architektur.md` aktuell halten, `CHANGELOG.md` ergänzen.
- **Nach Änderungen selbst flashen** mit `./deploy.sh` (Lampe dafür ggf. aus dem Deep Sleep wecken, siehe Doku).
- **Tests kurz** (Sekunden), nur betroffene Tests starten, keine Test-Befehle in der Firmware.
- Svelte: kein `${$store}` innerhalb eines Template-Strings im Markup (machte die Einstellungen still leer);
  stattdessen eine Hilfsfunktion im Skript.
- Den `window.onerror`-Fehlerbanner in `svelte-ui/index.prod.html` drin lassen.

## Datenmodell

In `SystemSettings` ein Block für die Verdrahtung (Vorschlag):

```cpp
// --- Verdrahtung: GPIO je Signal, 0xFF = offen (Standard aus pins.h) ---
enum PinSignal : uint8_t {
    SIG_RDS_SDA, SIG_RDS_SCL, SIG_RDS_VCC,      // RDS-VCC: GPIO (geschaltet) oder Versorgung
    SIG_I2S_BCLK, SIG_I2S_LRC, SIG_I2S_DIN,
    SIG_LED_DIN,
    SIG_ENC_CLK, SIG_ENC_SW, SIG_ENC_DT,
    SIG_UART_TX, SIG_UART_RX,
    SIG_COUNT
};
uint8_t pinMap[SIG_COUNT];   // GPIO-Nummer oder PIN_NONE (0xFF)
uint8_t vccMap;              // je Modul 2 Bit: 0 = 5V, 1 = 3V3, 2 = GPIO (nur RDS) – reine Anzeige/Doku
uint8_t modulesOn;           // Bitfeld: LED, Encoder, UART; RDS/Lautsprecher/Quarz nutzen ihre bestehenden Schalter
```

- Bestehende Schalter weiterverwenden: `rdsClockEnabled`, `speakerOn`, `rtcCrystalEnabled`.
- GND ist immer fest und wird nicht gespeichert. Quarz-Pins sind fest und werden nicht gespeichert.
- VCC an 5V/3V3 hat für die Firmware keine Wirkung; nur zur Anzeige speichern. Ausnahme: RDS-VCC an einem
  GPIO = heute `PIN_RDS_POWER` (`SIG_RDS_VCC`).
- Standardwerte in `store.cpp` (bei `defaultSettings`, ca. Zeile 206–227) aus den `pins.h`-Konstanten;
  MAX98357A-Datenleitungen standardmäßig offen (G5–G7 gehören RDS).

## Regeln an einer Stelle

Die Prüfung gehört als reine Logik nach `lib/lamp_logic` (ohne Arduino-Header), damit sie einen Host-Test in
`test/native` bekommt (`./test/native/run.sh`, läuft auch in der CI).

- `validatePinMap(...)`: GPIO gültig (0–10, 18–21); kein GPIO doppelt; Quarz-Pins frei, wenn Quarz aktiv;
  G8/G9 nicht für Signale (oder nur mit Hinweis, siehe README) ; Daten nicht an Versorgung.
- Ein aktives Modul braucht alle Signale gesetzt, sonst wird es beim Start als inaktiv behandelt und protokolliert.
- **Wecken:** Liegt SW oder CLK nicht auf G0–G5, weckt dieser Pin nicht. Weckt **keiner**, muss der Deep Sleep
  automatisch aus sein (sonst wacht die Lampe nur noch per Timer auf).
- **G18/G19:** vor der Nutzung das USB-Pad abschalten (siehe `doc/hardware.md` → Reserve-Pins); `logToUsb`
  ist dann nicht möglich.
- **RDS und Lautsprecher:** Der heutige gegenseitige Ausschluss (`store.cpp:501`, 409 in der API) wird zu
  „keine gemeinsamen Pins“. Mit getrennten Pins dürfen beide aktiv sein – vorher prüfen, ob RAM/Tasks das tragen.
- Die Firmware liefert der Oberfläche die GPIO-Eigenschaften mit den Limits (`fillLimitsJson` in
  `src/json_utils.cpp`, Store `svelte-ui/src/stores/limitsStore.js`): je GPIO RTC, Strapping, USB, Onboard,
  UART-Standard. Die Oberfläche prüft mit denselben Regeln wie der Prototyp (`allowed()` und `hints()`).

## API

- Lesen: Belegung, VCC-Wahl und Modulzustände mit in `/get_system_config` (`src/json_utils.cpp`, bei ca. Zeile 245).
- Schreiben: neue Route `POST /set_pins` (Routentabelle `src/route_handlers.cpp`, ca. Zeile 658) mit der
  **vollständigen** Belegung → prüfen → speichern → Neustart. Ungültig: HTTP 409 mit Grund als Text.
- Neustart statt Live-Umschalten: Interrupts, RMT, I²C und I²S werden so sauber neu eingerichtet.
- Aktivieren/Deaktivieren eines Moduls geht mit derselben Route (ganze Belegung inkl. `modulesOn`).

## Oberfläche

- Neue Komponente `svelte-ui/src/components/PinWiring.svelte` nach dem Prototyp; Einstieg unter
  Einstellungen → System → Verdrahtung (`svelte-ui/src/Settings.svelte`).
- SVG reaktiv mit `{#each}` statt `innerHTML` neu schreiben; die Logik (`layout`, `wide`, `narrow`, `route`,
  `rpath`, `allowed`, `hints`, Zeiger-Handler) lässt sich fast unverändert übernehmen.
- Pico-CSS und die vorhandenen Buttons/Toasts der App nutzen; eigene Farbtokens nur für Platine und Leitungsfarben.
- Texte in `svelte-ui/src/lib/i18n/de.js` und `en.js`; Beispieldaten in `svelte-ui/src/lib/mockData.js`.
- Erwartete Größe: +6–9 KB gzip (heute `data/app.js.gzip` ≈ 72 KB), keine neue Bibliothek.

## Reihenfolge (je ein kleiner Commit)

1. `lib/lamp_logic`: Prüfregeln für die Belegung + Host-Tests.
2. `types.h`/`store.cpp`: Felder in `SystemSettings`, Standardwerte aus `pins.h`, Prüfung beim Laden.
3. Zugriff `pinOf(SIG_…)` und Umbau `led.cpp` (`setPin`).
4. Umbau `button.cpp` (Encoder zur Laufzeit anlegen) und `sleep_manager.cpp` (Weck-Pins, Deep Sleep aus ohne Weck-Pin).
5. Umbau `rds_clock.cpp` und `audio.cpp`; Ausschluss RDS/Lautsprecher auf „keine gemeinsamen Pins“ umstellen.
6. UART-Pins (`debug_utils.cpp`) und USB-Pad-Abschaltung für G18/G19.
7. API: Ausgabe in `/get_system_config`, Route `POST /set_pins`, GPIO-Eigenschaften in den Limits.
8. Oberfläche: `PinWiring.svelte`, i18n, mockData, Einstieg in den Einstellungen.
9. Doku: `doc/hardware.md` („Standardbelegung“ statt „Belegung“), `doc/architektur.md`, `CHANGELOG.md`;
   dieser Ordner als erledigt markieren oder entfernen.

Nach jedem Firmware-Schritt flashen (`./deploy.sh`) und über den Test-Adapter prüfen (`rig test`, siehe
`doc/testrig.md`): Drehknopf, Wecken aus dem Tiefschlaf, LEDs, RDS.

## Risiken

| Risiko | Gegenmaßnahme |
|---|---|
| Falsche Belegung sperrt die Bedienung aus (z. B. Encoder auf falschem Pin) | Boot-Taster G9 bleibt fest: 10 s halten = Werksreset inkl. Belegung; Weboberfläche bleibt per WLAN erreichbar |
| Lampe wacht nicht mehr auf | ohne RTC-fähigen Weck-Pin Deep Sleep automatisch aus |
| USB-Störungen auf G18/G19 | nur Signale ohne Pullups dort erlauben bzw. Hinweis; USB-Pad abschalten |
| Strapping-Pins G2/G8/G9 verhindern den Start | Hinweise in der Oberfläche; G8/G9 sind ohnehin belegt |
| Modul angeschlossen, aber falsch verkabelt | optionale Hardware-Prüfung beim Aktivieren (RDS per I²C, Quarz per Frequenz) – noch offen |
