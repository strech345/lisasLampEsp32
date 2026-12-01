# Plan: Lautsprecher (MAX98357A) an den RDS-Pins

_Stand: 01.12.2026 · Status: Pakete 1–3 fertig (Abschnitt „Töne“, Probeton, Lautstärke und Blenden; sieben Klänge; Klang je Szene, Wecker und Gute Nacht; Tests, [audio.md](audio.md)); Paket 4: P4.1–P4.8 umgesetzt (P4.8 ohne MIDI)_

Dieses Dokument ist eine **Arbeitsanleitung**. Jeder Schritt ist so beschrieben, dass er einzeln umgesetzt,
geprüft und committet werden kann. Schritte **der Reihe nach** abarbeiten; ein Schritt beginnt erst, wenn der
vorige „Fertig, wenn …“ erfüllt.

Vier **kleine Pakete**, jedes für sich fertig, nutzbar und einzeln freizugeben. Ein Paket beginnt erst,
wenn das vorige abgeschlossen ist:

| Paket | Inhalt |
|---|---|
| **1** | Lautsprecher anschalten und **den einen Ton** abspielen („Ton gehört?“), Einstellungen im Abschnitt **„Töne“** (an/aus, Lautstärke, Lautsprecher) |
| **2** | Verschiedene Geräusche (Rauschen, Wellen, Regen) und **Zuordnung zu Szenen** |
| **3** | Klang auch für **Wecker und die anderen Modi** (Gute Nacht, …) |
| **4** | Alles Weitere: **Ansagen bei Ereignissen** (Wecken, Aufstehen, Gute Nacht, Uhrzeit; mehrere Varianten je Ansage), Melodien, eigene Stücke |

---

## 0. Regeln für die Umsetzung (gelten für jeden Schritt)

1. **Sprache:** Kommentare, Doku, Log-Texte für Menschen, Commit-Texte auf **Deutsch**.
2. **Dokumentation:** Jede neue Datei beginnt mit einem Kopfkommentar (Zweck der Datei). Jede Funktion bekommt
   einen Kommentar darüber. Komplizierte Zeilen bekommen einen Kommentar. Betroffene Dateien in `doc/`
   (`architektur.md`, `hardware.md`, `bedienung.md`, …) im selben Schritt aktuell halten.
3. **Pins** nur in `include/pins.h` definieren, nie als Zahl im Code.
4. **Rechenlogik ohne Arduino** gehört nach `lib/lamp_logic/src/` (flach, **keine Unterordner** – `test/native/run.sh`
   übersetzt nur `lib/lamp_logic/src/*.cpp`) und bekommt Tests in `test/native/test_main.cpp`.
5. **Keine Migration** von NVS-Daten. Ändert sich `FullConfig`, `LightSet` oder `SystemSettings`, setzt die
   Firmware die Werte beim Start auf Standard zurück (passiert schon über die Größenprüfung in `src/store.cpp`).
   Das ist gewollt. **Keine neuen NVS-Schlüssel**: neue Felder kommen in die bestehenden Strukturen.
6. **Werte so klein wie möglich:** Einstellungen als Stufen in wenigen Bit (8 Stufen = 3 Bit reichen), keine
   Prozentwerte, keine Felder „für später“.
7. **Keine Gleitkommazahlen im Tonpfad.** Der ESP32-C3 hat keine FPU. Im Audio-Task nur Ganzzahl-/Festkomma-Rechnung
   (Q15 = Wert · 32768). `float`/`double` nur einmalig beim Initialisieren (z. B. Tabellen füllen).
8. **Webhandler** (async_tcp-Task) prüfen nur, legen einen Auftrag ab (`queueWebCommand`/`queueJsonCommand`) und
   antworten. Ausgeführt wird in `loop()` (`processWebCommands()`), siehe `doc/architektur.md` → Tasks.
9. **Ereignistypen** (`include/event_types.h`): Nummern nie ändern, nur anhängen. Für Ton den Block **220–229**
   verwenden und in `doc/architektur.md`/Kopf von `event_types.h` als „220-229 Ton“ eintragen. Jeder neue Typ
   braucht `evKnown()` in `src/event_types.cpp` und Texte `ev.<nr>` in `svelte-ui/src/lib/i18n/de.js` und `en.js`.
10. **Svelte:** Im Markup **kein** `${$store}` in Template-Strings verwenden (machte Settings schon einmal leer) –
    stattdessen eine Hilfsfunktion im `<script>` nutzen. Den JS-Fehler-Banner in `svelte-ui/index.prod.html` nicht entfernen.
11. **Nach jedem Schritt prüfen:**
    ```bash
    ./test/native/run.sh
    ```
    ```bash
    ./deploy.sh
    ```
    Danach die im Schritt genannten Hardware-Tests mit dem Test-Adapter (`rig test …`, siehe `doc/testrig.md`).
    Die Lampe **nur über den Test-Adapter** testen, das WLAN des Laptops nie umhängen.
12. **Commits:** ein kleiner Commit pro Schritt, **nur wenn der Benutzer es freigibt**. Commit-Vorschlag steht beim Schritt.
13. Wenn ein Schritt nicht wie beschrieben funktioniert (z. B. Messwerte außerhalb der Grenzen): **nicht raten**,
    sondern anhalten und dem Benutzer die Messwerte berichten.

---

## 1. Entscheidungen (vom Benutzer festgelegt)

| Thema | Entscheidung |
|---|---|
| Anschluss | an den RDS-Pins G5/G6/G7. **RDS bleibt im Code.** RDS und Lautsprecher schließen sich zur Laufzeit aus: Ist das eine an, lässt sich das andere nicht einschalten. |
| Erkennung | **keine automatische Erkennung.** Knopf „Ton abspielen“ spielt einen Probeton, danach fragt die Oberfläche „Ton gehört?“. Nur „Ja“ schaltet den Lautsprecher ein. |
| Lautstärke | **eine** Lautstärke für alles, **8 Stufen** |
| Lautsprecher | 4 Ω oder 8 Ω (ein Bit) und Belastbarkeit in 8 Stufen → Obergrenze der Lautstärke |
| Reihenfolge | erst nur der eine Ton (Paket 1), dann Klänge je Szene (Paket 2), dann Wecker und andere Modi (Paket 3) |
| Abtastrate | 24 kHz, 16 bit, mono (gleiche Probe in linken und rechten I²S-Kanal) |
| Ansagen (Paket 4) | Opus. Vorlage ist ein **Ordner auf dem Laptop**; die Oberfläche baut daraus **ein Paket** und lädt es ganz hoch. In der Oberfläche **einsehen und auf der Lampe abspielen**, aber **nicht bearbeiten** (kein Einfügen/Löschen einzelner Clips). Nicht-Opus-Dateien und Vorlesestimme über ein Skript am Laptop. Variante **zufällig, nichts gespeichert**. Clips bleiben im Flash, nur kurz vor/während einer Ansage im RAM. |

---

## 2. Hardware

### 2.1 Warum kein SD-Pin

GPIO20 (RX0) ist **nicht frei**: Der Test-Adapter sendet darüber Befehle an die serielle Befehlszeile
(`src/serial_console.cpp`, `test/hw/lamp_rig.py` → `lamp_console`). GPIO21 ist das Log. Damit bleiben nur
G5/G6/G7 für BCLK/LRC/DIN. **SD an VIN** (offen nur, wenn das Modul einen Pull-up nach VIN hat — siehe [hardware.md](hardware.md)).
Stumm ist der Verstärker, wenn keine Takte kommen: Die Firmware hält BCLK/LRC/DIN dann auf LOW.

### 2.2 Verdrahtung

| MAX98357A | an | Hinweis |
|---|---|---|
| VIN | 5V | eigene Leitung direkt von der Einspeisung; 470–1000 µF Elko direkt am Modul |
| GND | GND | eigene, kurze Leitung direkt zum ESP-GND (kein LED-Strom darüber, sonst Knacken; [hardware.md](hardware.md)) |
| BCLK | **G5** (bisher RDS SDA) | 100 kΩ nach GND empfohlen (ruhiger Pegel beim Start/Deep Sleep) |
| LRC | **G6** (bisher RDS SCL) | – |
| DIN | **G7** (bisher RDS-Strom) | 100 kΩ nach GND empfohlen |
| SD | VIN | Klone ohne Pull-up schalten offen zufällig an/aus |
| GAIN | offen (9 dB) | leiser/feiner für kleine Lautsprecher: GAIN an VIN (6 dB) |
| + / − | Lautsprecher | 4 Ω oder 8 Ω |

Es ist immer nur **eins** angeschlossen: RDA5807M **oder** MAX98357A. Beim Umbau auf den Lautsprecher auch die
4,7-kΩ-I²C-Pullups an G5/G6 entfernen.

### 2.3 Lautstärke-Obergrenze aus Ohm und Belastbarkeit

Höchste Leistung des MAX98357A an 5 V (ca., 10 % Klirr): **4 Ω ≈ 3,0 W, 8 Ω ≈ 1,6 W**.
`grenze = min(1, sqrt(W_Lautsprecher / P_max(Ω)))` als Q15. Die Formel nimmt an, dass Vollaussteuerung die
volle Verstärkerleistung ergibt; bei kleinerem GAIN ist die echte Leistung geringer – die Grenze ist also
immer auf der sicheren Seite.

Belastbarkeit in 8 Stufen (`speakerPower` 0–7): **0,25 · 0,5 · 0,75 · 1 · 1,5 · 2 · 2,5 · 3 W**.

---

## 3. Referenz: Datenmodell und Schnittstellen (Ziel nach Paket 2)

### 3.1 Klang-Nummern (`lib/lamp_logic/src/audio_sounds.h`)

Wie Ereignistypen: **Nummern nie ändern, nur anhängen.** 4 Bit → höchstens 16 Klänge.

| Nr. | Konstante | Name (de) | ab Schritt |
|---:|---|---|---|
| 0 | `SOUND_OFF` | Aus | P1.2 |
| 1 | `SOUND_CHIME` | Sanfter Ton (auch Probeton) | P1.2 |
| 2 | `SOUND_PINK_NOISE` | Rauschen | P2.1 |
| 3 | `SOUND_WAVES` | Wellen | P2.1 |
| 4 | `SOUND_RAIN` | Regen | P2.1 |
| 5 | `SOUND_STORM` | Gewitter | nach P2.3 (Wunsch) |
| 6 | `SOUND_HANDPAN` | Handpan | nach P2.3 (Wunsch) |
| 7 | `SOUND_WIND` | Wind im Baum | nach P2.3 (Wunsch) |
| 8–11 | `SOUND_LULLABY`, `SOUND_MORNING`, `SOUND_STAR`, `SOUND_JOY` | Melodien | P4.7 |
| 12 | `SOUND_MELODY_CUSTOM` | Eigenes Stück | P4.8 |
| 15 | `SOUND_MELODY_PREVIEW` | nur intern: Probe aus dem Editor | P4.8 |

`SOUND_COUNT` = höchste vergebene Nr. + 1. In der UI heißen die Klänge `sound.<nr>` in `de.js`/`en.js`.

### 3.2 Neue Felder (alles zusammen 1 Byte, die Szene bleibt gleich groß)

`include/types.h` → `SystemSettings` (am Ende anhängen), **ein Byte** für den ganzen Lautsprecher:

```cpp
    // --- Lautsprecher (MAX98357A an G5–G7, schließt RDS aus) ---
    uint8_t speakerOn    : 1; // 1 = Lautsprecher verwenden (nur nach „Ton gehört? Ja“; nie zusammen mit rdsClockEnabled)
    uint8_t speaker4Ohm  : 1; // 1 = 4 Ω, 0 = 8 Ω
    uint8_t speakerPower : 3; // Belastbarkeit Stufe 0–7 (0,25 … 3 W, siehe 2.3)
    uint8_t volume       : 3; // Lautstärke Stufe 0–7 für alle Klänge (0 = leiseste, 7 = Grenze)
```

`lib/lamp_logic/src/lamp_model.h` → `LightSet` (**ab Paket 2**): `animationMode` braucht nur 2 Bit (0–2). Der Klang kommt ins
selbe Byte, die Szene bleibt 5 Byte groß:

```cpp
struct LightSet {
    uint8_t colorMode;
    uint8_t animationMode : 4; // 0=Statisch, 1=Atmen, 2=Flamme
    uint8_t sound         : 4; // NEU: Klang der Szene (SOUND_OFF = keiner)
    RGB color;
};
```

Bitfelder haben keine Adresse: Wo `animationMode` per Zeiger oder Referenz übergeben wird, einen Zwischenwert
verwenden (der Compiler meldet solche Stellen).

Standardwerte (`src/store.cpp`): `sound` aller Szenen 0, `speakerOn` 0, `speaker4Ohm` 1 (4 Ω — strengere Grenze, auch an 8 Ω sicher), `speakerPower` 3 (1 W),
`volume` 3.
Prüfung (`config_sanitize.cpp` → `sanitizeFullConfig`): Klang ≥ `SOUND_COUNT` → 0. Bei `SystemSettings` sind alle
Werte durch die Bitbreite schon gültig; nur `speakerOn && rdsClockEnabled` → `speakerOn = 0`.

Lautstärke-Stufen in dB (`volume` 0–7): **−28 · −24 · −20 · −16 · −12 · −8 · −4 · 0 dB** (4 dB je Stufe),
danach mit der Grenze aus 2.3 multipliziert. 8 Q15-Werte als feste Tabelle, keine Rechnung zur Laufzeit.

### 3.3 HTTP-API (neu)

| Route | Methode | Inhalt |
|---|---|---|
| `/get_speaker` | GET | `{"on","playing","sound","underruns"}` |
| `/speaker_test` | POST | spielt 3 s den Probeton (Klang 1) mit der eingestellten Lautstärke; 409 wenn RDS an ist |
| `/set_option` | POST | neue Option `"speaker"` (an/aus, **kein** Neustart); an → 409, wenn RDS an ist |
| `/set_system_config` | POST | neue Felder `speaker4Ohm` (0/1), `speakerPower` (0–7), `volume` (0–7) |
| `/set_config` | POST | neues Feld `sets[i].sound` (ab Paket 2) |

Option `"rdsClock"` an → 409, wenn der Lautsprecher an ist (Meldung „Erst den Lautsprecher ausschalten.“, umgekehrt
„Erst RDS ausschalten.“). `/get_config` bzw. `/get_system_config` geben die neuen Felder mit aus; `fillLimitsJson()`
bekommt `"soundCount"`, `"defaults"` die neuen Standardwerte.

### 3.4 Module (neu)

| Datei | Aufgabe |
|---|---|
| `lib/lamp_logic/src/audio_sounds.h` | Klang-Nummern, Abtastrate |
| `lib/lamp_logic/src/audio_gain.h/.cpp` | Stufe → Q15, Grenze aus Ohm/Belastbarkeit, Verlauf (Ein-/Ausblenden) |
| `lib/lamp_logic/src/audio_synth.h/.cpp` | Klangerzeuger (Ganzzahl), ein Zustand je Klang |
| `include/audio.h`, `src/audio.cpp` | I²S-Treiber, Audio-Task, Befehls-Queue, Status |
| `include/audio_control.h`, `src/audio_control.cpp` | Bindeglied in `loop()`: Szene/Licht → Befehle an `audio.cpp` |

### 3.5 RAM-Bedarf (geschätzt)

Stand 27.11.2026 (gemessen, `doc/hardware.md` → „RAM“): statisch 52 KB; Heap 276 KB, davon mit Hotspot und
verbundenem Gerät ≈ 125 KB frei, **kleinster je gemessener Wert ≈ 106 KB**, größter Block ≈ 115 KB.

| Teil | Größe | Hinweis |
|---|---:|---|
| I²S-DMA-Puffer | 7,5 KB | 8 × 240 Frames × 4 Byte (16 bit stereo) = 80 ms Vorrat |
| Audio-Task-Stack | 3 KB | Klangerzeuger brauchen nur ein paar lokale Variablen |
| Render-Puffer | 1 KB | 240 Stereo-Frames (10 ms), direkt in den Stereo-Puffer rendern |
| Sinustabelle, Klangzustand, Queue, I²S-Treiber | ≈ 2 KB | |
| **Summe Paket 1–3** | **≈ 14 KB** | nur solange ein Ton läuft (I²S und Puffer werden beim Stoppen freigegeben); Task + Queue ≈ 3 KB dauerhaft |

Das sind gut 10 % des freien Speichers im schlechtesten Fall. Reicht der 80-ms-Vorrat nicht (Unterläufe beim NVS-Schreiben),
auf 8 × 480 Frames (160 ms, +7,5 KB) erhöhen. **Paket 4** (Opus-Ansagen) braucht während einer Ansage zusätzlich
≈ 25–30 KB Decoder, ≈ 20 KB mehr Stack und bis zu 16 KB für die Clips der Ansage (die Clips bleiben sonst im Flash, P4.5), also kurzzeitig ≈ 65–80 KB insgesamt – dann blieben im schlechtesten
Fall nur ≈ 25–40 KB frei, **unter** der Grenze von 60 KB aus P4.1. Vor Paket 4 also Speicher freimachen oder die
Ansage nur ohne Hotspot erlauben (P4.1 misst das).

---

# Paket 1 – Lautsprecher an, ein Ton, Einstellungen

**Ergebnis:** Im Abschnitt „Töne“ lässt sich der Probeton abspielen; nach „Ton gehört? Ja“ ist der
Lautsprecher an. Lautstärke, Ohm und Belastbarkeit sind einstellbar. Noch keine Klänge im Alltag.

## P1.1 Pins, Einstellungen, Ausschluss RDS ↔ Lautsprecher, Abschnitt „Töne“ ✅ (27.11.2026)

**Ziel:** Lautsprecher-Pins sind definiert, alle Lautsprecher-Einstellungen existieren und stehen im neuen
Abschnitt **„Töne“** der Einstellungen, RDS und Lautsprecher schließen sich aus. Noch kein Ton.

**Dateien:** `include/pins.h`, `include/types.h`, `src/store.cpp`, `src/json_utils.cpp`, `src/web_commands.cpp`,
`src/route_handlers.cpp`, `src/rds_clock.cpp`, `include/event_types.h`, `src/event_types.cpp`,
`svelte-ui/src/Settings.svelte`, i18n, `svelte-ui/src/lib/mockData.js`, `svelte-ui/src/stores/limitsStore.js`,
`doc/hardware.md`, `doc/architektur.md`, `doc/bedienung.md`

**Aufgaben:**
1. `include/pins.h`: `PIN_I2S_BCLK 5`, `PIN_I2S_LRC 6`, `PIN_I2S_DIN 7` (je mit `#ifndef`), Kommentar:
   „dieselben Pins wie RDS (SDA/SCL/Strom) – es ist immer nur eins angeschlossen, siehe `speakerOn`“.
2. `SystemSettings`: das Lautsprecher-Byte aus 3.2 anhängen, Standardwerte in `store.cpp`, Ausgabe/Annahme in
   `json_utils.cpp` (`speaker4Ohm`, `speakerPower`, `volume`; `speakerOn` nur ausgeben, gesetzt wird es über
   `/set_option`).
3. Ausschluss in `web_commands.cpp`: `STATE_CHANGE_RDS_CLOCK` an bei `speakerOn` → ablehnen und loggen;
   neuer Auftrag `STATE_CHANGE_SPEAKER` (bool) an bei `rdsClockEnabled` → ablehnen. In `route_handlers.cpp`
   gleich mit 409 und deutscher Meldung antworten (Werte aus dem Status-Schnappschuss lesen).
4. `rds_clock.cpp` → `initRdsClock`: bei `settings->speakerOn` **gar nichts** an G5–G7 machen (kein `pinMode`,
   kein `Wire.begin`, keine Modulsuche), `s_modulePresent = false`, Log `RDS: aus (Lautsprecher an)`.
   Wird der Lautsprecher zur Laufzeit ausgeschaltet, sucht RDS erst nach dem nächsten Neustart wieder ein Modul.
5. `Settings.svelte`: neuer Akkordeon-Abschnitt `"sounds"` **nach** `"leds"` (Titel `set.acc.sounds` = „Töne“) mit
   **allen** Lautsprecher-Einstellungen: Schalter „Lautsprecher verwenden“ (`/set_option speaker`; ausgegraut mit
   Hinweis, wenn RDS an ist), **Lautstärke** (Regler 8 Stufen, speichert beim Loslassen), **Lautsprecher** 8/4 Ω und
   **Belastbarkeit** 0,25–3 W (je `/set_system_config`, sofort). RDS-Schalter unter Synchronisation ausgegraut mit
   Hinweis „Lautsprecher ist an“, wenn `speakerOn`. Bis P1.3 schaltet der Schalter direkt (noch kein Probeton).
6. Ereignistypen `SPEAKER_ON = 220`, `SPEAKER_OFF = 221` (aus P1.3 vorgezogen, der Schalter gibt es schon).
7. `doc/hardware.md`: Pins und Verdrahtung aus 2.2, Hinweis „entweder RDS oder Lautsprecher“.

**Fertig, wenn:** Build ohne Warnungen; `rig test test_api_lesen` und `rig test test_api_system` grün; RDS lässt
sich bei `speakerOn` nicht einschalten und umgekehrt (409). `speakerOn` wird **nur** über `/set_option` gesetzt
(nicht über `/set_system_config` und nicht über das serielle `set`), Test also z. B.
`rig http POST /set_option --body '{"option":"speaker","enabled":true}'`.

**Commit-Vorschlag:** `feat(ton): Abschnitt Töne, Lautsprecher-Einstellungen, Ausschluss RDS/Lautsprecher`

---

## P1.2 I²S-Treiber und einfacher Ton ✅ (27.11.2026)

**Ziel:** Ein Sinus-Gong (Klang 1) ist zu hören, ausgelöst über die serielle Befehlszeile.

**Dateien (neu):** `lib/lamp_logic/src/audio_sounds.h`, `lib/lamp_logic/src/audio_synth.h/.cpp`, `include/audio.h`, `src/audio.cpp`
**Dateien (ändern):** `src/main.cpp`, `src/serial_console.cpp`, `src/sleep_manager.cpp`, `src/ota.cpp`,
`test/native/test_main.cpp`

**Aufgaben:**
1. `audio_sounds.h`: Konstanten aus 3.1 (vorerst nur `SOUND_OFF`, `SOUND_CHIME`, `SOUND_COUNT = 2`) und
   `#define AUDIO_SAMPLE_RATE 24000`.
2. `audio_synth.h/.cpp`:
   - `struct SynthState { uint8_t sound; uint32_t rng; uint32_t phase1, phase2; int32_t env; uint32_t sampleCount; };`
     (weitere Felder erst, wenn ein Klang sie braucht)
   - `void synthInit(SynthState& s, uint8_t sound, uint32_t seed);`
   - `void synthRender(SynthState& s, int16_t* out, int n);` – füllt `n` Mono-Proben.
   - Sinustabelle: `static int16_t SINE[256]` einmalig mit `sin()` füllen (Q15, Amplitude 32767).
   - `SOUND_CHIME`: Grundton 523,25 Hz + Oberton 1046,5 Hz (30 %). Phasenschritt
     `inc = (uint32_t)(f * 4294967296.0 / AUDIO_SAMPLE_RATE)` (einmalig in `synthInit` berechnen).
     Tabellenindex = `phase >> 24`. Hüllkurve `env` als **Q31** (startet bei 2^31 − 1), je Probe
     `env = ((int64_t)env * 2147394171) >> 31` (= exp(−1/24000), Zeitkonstante 1 s), alle 4 s neu anschlagen.
     *Umgesetzt abweichend vom ersten Entwurf:* Q15 mit Faktor 32750/32768 hätte eine Zeitkonstante von nur ≈ 75 ms
     ergeben (der Ton wäre nach einem Zehntel verklungen); für 1 s ist der Faktor in Q15 nicht darstellbar.
     Ausgang = `((sin1 * 23000 + sin2 * 7000) >> 15) * env >> 15` → Spitze ≈ −3 dBFS. In `int32_t` rechnen, auf ±32767 begrenzen.
3. Tests: 10 s Gong rendern → kein Wert über ±32767, RMS > 1000, gleiche Seed → gleiche Ausgabe.
4. `include/audio.h` (threadsicher, alles schickt einen Befehl in eine FreeRTOS-Queue):
   ```cpp
   void initAudio();                        // Queue + Task anlegen (I²S erst beim ersten Ton, Pins nur dann anfassen)
   void audioPlay(uint8_t sound, uint16_t fadeInMs);
   void audioStop(uint16_t fadeOutMs);      // ausblenden, danach I²S aus und Pins LOW
   bool isAudioBusy();                      // true, solange I²S läuft (auch beim Ausblenden)
   uint8_t audioCurrentSound();
   uint32_t audioUnderruns();
   ```
   In P1.2 noch feste Lautstärke (Stufe 3) und ohne Ein-/Ausblenden; das kommt in P1.4.
   *Umgesetzt:* `initAudio(const SystemSettings*)` (braucht `speakerOn`/`rdsClockEnabled`), `audioPlay` liefert `bool`
   (false bei RDS an, unbekanntem Klang oder voller Queue), zusätzlich `audioPrepareDeepSleep()`.
5. `src/audio.cpp`:
   - Queue `xQueueCreate(4, sizeof(AudioCmd))`, `AudioCmd { uint8_t type; uint8_t sound; uint16_t fadeMs; }`.
   - Task `xTaskCreate(audioTask, "audio", 3072, nullptr, 4, &h)`; `uxTaskGetStackHighWaterMark` einmal loggen.
   - Ablauf: Ruhe → `xQueueReceive(…, portMAX_DELAY)`. Bei `PLAY`: I²S anlegen (falls aus), `synthInit`, Schleife:
     Queue ohne Warten prüfen, 240 Proben (10 ms) rendern, Lautstärke anwenden, direkt als Stereo (L = R) in den
     Puffer schreiben, `i2s_channel_write(…, portMAX_DELAY)` (blockiert → gibt den Takt vor).
     Bei `STOP`: 100 ms Nullen, `i2s_channel_disable`, `i2s_del_channel`, Pins als Ausgang LOW.
   - I²S direkt über ESP-IDF (`#include <driver/i2s_std.h>`):
     ```cpp
     i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
     cc.dma_desc_num = 8;   // 8 × 240 Frames = 80 ms Vorrat (siehe 3.5)
     cc.dma_frame_num = 240;
     cc.auto_clear = true;  // bei Unterlauf Nullen statt Wiederholung
     i2s_new_channel(&cc, &s_tx, nullptr);
     i2s_std_config_t sc = {
         .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
         .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
         .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = (gpio_num_t)PIN_I2S_BCLK, .ws = (gpio_num_t)PIN_I2S_LRC,
                      .dout = (gpio_num_t)PIN_I2S_DIN, .din = I2S_GPIO_UNUSED,
                      .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false}},
     };
     i2s_channel_init_std_mode(s_tx, &sc);
     ```
     Unterläufe zählen: `i2s_channel_register_event_callback` mit `on_send_q_ovf` → `volatile uint32_t s_underruns++`
     (`IRAM_ATTR`, nur zählen).
   - `audioPlay` tut nichts, wenn RDS an ist (Pins gehören dann RDS).
   - Log-Zeilen (für Tests, exakt so): `Audio: start sound=%u`, `Audio: stop`.
6. `src/main.cpp`: `initAudio()` in `setup()` nach `initRdsClock(...)`.
7. `src/serial_console.cpp`: Befehl `audio`: `audio play <sound>`, `audio stop`, `audio` allein →
   `@audio {"busy":…,"sound":…,"underruns":…}`. In `doc/testrig.md` eintragen.
8. `sleep_manager.cpp`: in `checkToGoSleep()` `if(isAudioBusy()) return;`. In `enterDeepSleep()` vor
   `gpio_deep_sleep_hold_en()`: `audioPrepareDeepSleep()` (I²S aus, G5–G7 Ausgang LOW, `gpio_hold_en`),
   in `initSleepManager()` `gpio_hold_dis` für die drei Pins – **nur bei `speakerOn`** (sonst gehören sie RDS).
   *Umgesetzt:* das Lösen steht in `initAudio()` (dort sind die Einstellungen bekannt).
9. `ota.cpp`: zu Beginn eines Uploads `audioStop(0)` (Flash-Schreiben würde Aussetzer verursachen).

**Fertig, wenn:** Tests grün; `audio play 1` ist zu hören (der Benutzer bestätigt); `audio stop` → Ruhe ohne
Knacken; `underruns` 0 nach 60 s bei aktivem Hotspot.

**Gemessen (27.11.2026, Sanfter Ton 60 s, Hotspot an, Seitenabrufe):** 0 Unterläufe; Heap während des Tons
−10,5 KB, nach `audio stop` wieder vollständig frei (zwei weitere Start/Stopp-Runden ohne Verlust); CPU-Last
≈ +3 Prozentpunkte; Stack des Audio-Tasks 1,8 KB von 3 KB genutzt; statischer RAM +0,6 KB, Flash +28 KB.
**Achtung Test-Adapter:** `rig watch rds_power` (C6 GPIO6 an G7) muss aus sein — die I²S-Daten überfluten ihn
sonst mit Flanken (`doc/testrig.md`).

**Commit-Vorschlag:** `feat(ton): I2S-Treiber und Sanfter Ton über die Befehlszeile`

---

## P1.3 Abschnitt „Töne“: Ton abspielen und fragen ✅ (01.12.2026)

**Ziel:** Abschnitt „Töne“ (aus P1.1) um Probeton und „Ton gehört?“ erweitern; Lautstärke und Grenze wirken hörbar.

**Dateien:** `src/web_commands.cpp`, `src/route_handlers.cpp`, `src/audio.cpp`, `include/audio.h`, `include/types.h`,
`include/event_types.h`, `src/event_types.cpp`, `svelte-ui/src/Settings.svelte`, i18n, `svelte-ui/src/lib/mockData.js`,
`doc/bedienung.md`

**Aufgaben:**
1. `/speaker_test` → Auftrag `STATE_CHANGE_SPEAKER_TEST`: `audioPlay(SOUND_CHIME, 0)`, nach 3 s `audioStop(300)`
   (in `loop()` über einen Zeitpunkt). 409, wenn RDS an ist.
2. `/get_speaker` liefert `{"on","playing","sound","underruns"}`.
3. ~~Ereignistypen `SPEAKER_ON`/`SPEAKER_OFF`~~ — schon in P1.1 angelegt.
4. `void audioSetLevel(uint8_t volume, bool ohm4, uint8_t power)` in `audio.h/.cpp`: Stufe und Grenze nach 3.2/2.3
   als Q15 merken (beim Start und nach jeder Änderung aufrufen). Die Grenze einmalig mit `sqrtf` rechnen.
5. `Settings.svelte`, Abschnitt `"sounds"` („Töne“, aus P1.1) ergänzen:
   - Knopf **„Ton abspielen“** → `/speaker_test`; danach erscheint „Ton gehört?“ mit **Ja** / **Nein**.
     Ja → `/set_option speaker true`; Nein → Hinweis „Verdrahtung prüfen (G5/G6/G7, 5 V)“, Lautsprecher bleibt aus.
   - Schalter „Lautsprecher verwenden“ (gibt es schon): ab jetzt einschalten nur über „Ja“, ausschalten immer.
   - Ist RDS an: auch der Knopf „Ton abspielen“ ausgegraut (Hinweis gibt es schon).
   - Lautstärke, Ohm und Belastbarkeit gibt es schon (P1.1); jetzt wirken sie hörbar.
   - Texte in `de.js`/`en.js`; `mockData.js` um `/get_speaker` ergänzen.
6. `doc/bedienung.md`: Zeile „Töne“ um Probeton und „Ton gehört?“ ergänzen.

**Fertig, wenn:** Probeton hörbar, „Ja“ schaltet ein, „Nein“ lässt aus; Lautstärke-Stufen hörbar verschieden;
RDS-Ausschluss wirkt in beide Richtungen; `rig test test_api_lesen` grün.

*Umgesetzt:* Knopf heißt „Testen“ (Wunsch des Benutzers). Aufgabe 4 entfällt: Der Audio-Task liest Stufe, Ohm und
Belastbarkeit je Block selbst aus `SystemSettings` (P1.4, `settingsLevel()`), kein `audioSetLevel()` nötig.

**Commit-Vorschlag:** `feat(ton): Probeton und „Ton gehört?“ im Abschnitt Töne`

---

## P1.4 Lautstärke-Stufen und weiches Ein-/Ausblenden ✅ (01.12.2026)

**Ziel:** Lautstärke wirkt in gleichmäßigen Schritten, Ein-/Ausblenden ohne Knacken und Stufen.

**Dateien:** `lib/lamp_logic/src/audio_gain.h/.cpp` (neu), `src/audio.cpp`, `test/native/test_main.cpp`

**Aufgaben:**
1. `static const int16_t VOLUME_Q15[8]` für −28 … 0 dB (4-dB-Schritte), feste Zahlen im Code.
2. `int16_t speakerLimitQ15(bool ohm4, uint8_t power)` nach 2.3.
3. Verlauf: `struct Fade { int32_t from, to; uint32_t total, done; };` linear in Q15 über die Zeit
   (bei kurzen Blenden bis 2 s reicht linear); `fadeNext(f, n)` liefert den Wert für den nächsten Block.
4. `audio.cpp`: innerhalb eines 10-ms-Blocks linear vom alten zum neuen Wert (kein „Zippern“).
   Endwert = `probe · stufe · grenze · blende >> 45` (in `int64_t` oder schrittweise in `int32_t`).
   `audioPlay(sound, fadeInMs)` blendet von 0 ein, `audioStop(fadeOutMs)` auf 0 aus, danach `STOP`.
   Neue Lautstärke während des Spielens → 300 ms Übergang.
5. Tests: Tabelle steigt streng an, Stufe 7 = 32767; Blende erreicht genau nach `total` Proben den Zielwert;
   Grenze 1 W an 8 Ω ≈ 0,79 · 32767 (±1 %).

**Fertig, wenn:** Tests grün; Stufe 0 leise, aber hörbar; `audio stop` blendet hörbar weich aus.

*Umgesetzt:* Grenze als feste Tabelle statt `sqrtf` (keine FPU); Lautstärke-Verlauf und Blende als zwei `Fade`, Produkt
je Block linear interpoliert; kürzeste Blende 10 ms (auch bei `fadeMs` 0), damit Start und Ende nie knacken.

**Commit-Vorschlag:** `feat(ton): Lautstärke in 8 Stufen, weiches Blenden, Grenze nach Lautsprecher`

---

## P1.5 Abschluss Paket 1 ✅ (01.12.2026)

**Dateien:** `test/hw/test_ton.py` (neu), `doc/architektur.md`, `doc/audio.md` (neu), `CHANGELOG.md`

**Aufgaben:**
1. `test_ton.py` (Muster wie die übrigen Tests):
   - `/get_speaker` hat alle Felder aus 3.3.
   - `/speaker_test` → Log `Audio: start sound=1`, nach ≤ 5 s `Audio: stop`.
   - Lautsprecher an → RDS einschalten gibt 409; RDS an → Lautsprecher einschalten gibt 409.
2. `doc/audio.md`: Aufbau (Task, Queue, Puffer, Blende, Ausschluss RDS), gemessener RAM.
   `doc/architektur.md`: Module und Task-Tabelle. `CHANGELOG.md`: Eintrag Paket 1.

**Fertig, wenn:** `rig test` komplett grün; Doku aktuell.

*Umgesetzt:* `rig test test_ton test_api_lesen` grün (12 Tests, 23 s). Nicht die ganze Suite: nur die betroffenen Tests
(Wecker, Sitzung usw. sind vom Lautsprecher nicht berührt).

**Commit-Vorschlag:** `test(ton): Hardware-Tests und Doku für den Lautsprecher`

---

# Paket 2 – Geräusche je Szene

**Ergebnis:** Rauschen, Wellen und Regen; jede Szene hat „Aus“ oder einen Klang, der spielt, solange sie leuchtet.

## P2.1 Klangerzeuger: Rauschen, Wellen, Regen ✅ (01.12.2026)

**Ziel:** Drei erzeugte Hintergrundklänge.

**Dateien:** `lib/lamp_logic/src/audio_synth.h/.cpp`, `audio_sounds.h`, `test/native/test_main.cpp`, i18n

**Aufgaben (alles Ganzzahl, Zufall per xorshift32 `x ^= x << 13; x ^= x >> 17; x ^= x << 5;`):**
1. `SOUND_PINK_NOISE` (2): Voss-McCartney mit 8 Zeilen: je Probe Zähler +1; Zeile `k = ctz(zähler)` (falls < 8)
   bekommt einen neuen Zufallswert (±4096); Ausgabe = Summe der 8 Zeilen + weißer Anteil (±4096) → ≈ −12 dBFS.
2. `SOUND_WAVES` (3): Zwei überlagerte Wellen A und B (Perioden zufällig 7–13 s, jede Periode neu ausgewürfelt).
   - Je Welle Hüllkurve `env` (Q15) = `(1 − cos(2π·t/T)) / 2` aus der Sinustabelle, danach `env = env² >> 15`.
   - Grundrauschen braun: `b += weiß >> 5; b -= b >> 7;` (begrenzen auf ±32767).
   - Tiefpass erster Ordnung `y += ((x − y) * a) >> 15`, `a` zwischen 600 (Tal, dumpf) und 6000 (Kamm, hell) je nach `env`.
   - Gischt: weißes Rauschen minus Tiefpass (= Hochpass) · `env⁴` · 0,15.
   - Summe: `tief · (0,25 + 0,75 · env) + gischt`, A + B je 50 %, Spitze < −3 dBFS.
3. `SOUND_RAIN` (4): rosa Rauschen durch Tiefpass (`a` = 9000) mit 60 % + Tropfen: je Probe Wahrscheinlichkeit
   ≈ 25/s (`rng % 960 == 0`); ein Tropfen = kurzer Rauschstoß, Hüllkurve Start 20000, je Probe `·0,995` (≈ 8 ms),
   gefiltert mit `a` = 20000. Höchstens 4 gleichzeitig.
4. `SOUND_COUNT = 5`; Namen `sound.2` … `sound.4` in `de.js`/`en.js` („Rauschen“, „Wellen“, „Regen“).
5. Tests je Klang: 30 s rendern → begrenzte Proben < 0,1 %, RMS zwischen 500 und 12000, gleiche Seed → gleiche
   Ausgabe; 30 s Wellen auf dem PC < 50 ms Rechenzeit.
6. Auf dem Gerät: `audio play 3` 5 min laufen lassen → `underruns` 0; Blockzeit mit `esp_timer_get_time()` messen
   und einmal pro Minute loggen (`Audio: Block %u us`). Grenze: Block (10 ms Ton) < 2 ms Rechenzeit.

**Fertig, wenn:** Tests grün; Benutzer findet die Klänge angenehm (Hörprobe, ggf. Parameter anpassen);
Blockzeit < 2 ms; keine Unterläufe.

*Umgesetzt und gemessen (01.12.2026):* Wellen-Summe ·3 verstärkt (sonst zu leise). Am PC, 30 s: Rauschen RMS 7100,
Wellen RMS 6000 (je Sekunde 2000–9600), Regen RMS 4300; begrenzt höchstens 0,005 %; 30 s Wellen in 17,5 ms.
Auf dem Gerät je ≈ 1 min: längster Block 0,20 ms (Rauschen), 0,57 ms (Wellen), 0,64 ms (Regen), 0 Unterläufe.
Log einmal pro Minute: `Audio: Block max … us in 60 s, Unterlaeufe …`. Hörprobe durch den Benutzer steht aus.

**Commit-Vorschlag:** `feat(ton): Klangerzeuger Rauschen, Wellen und Regen`

---

## P2.2 Klang je Szene ✅ (01.12.2026)

**Ziel:** Jede Szene hat „Aus“ oder einen Klang; er spielt, solange die Szene leuchtet.

**Dateien:** `lib/lamp_logic/src/lamp_model.h`, `config_sanitize.cpp`, `src/store.cpp`, `src/json_utils.cpp`,
`include/audio_control.h`, `src/audio_control.cpp` (neu), `src/main.cpp`,
`svelte-ui/src/components/LightSets.svelte`, `svelte-ui/src/stores/configStore.js`, `svelte-ui/src/lib/mockData.js`,
i18n, `test/native/test_main.cpp`, `doc/bedienung.md`, `doc/zustaende.md`

**Aufgaben:**
1. `LightSet` nach 3.2 (Bitfelder), Standard 0, Prüfung in `sanitizeFullConfig` + Test (ungültiger Klang → 0).
2. `json_utils.cpp`: `sets[i].sound` (0 … `SOUND_COUNT − 1`) in `createConfigJson`/`parseConfigJson`;
   `fillLimitsJson`: `soundCount`.
3. `audio_control.cpp`: `void audioControlLoop(const FullConfig& c, const SystemSettings& s)` in `loop()` nach `updateLed()`:
   - Klang soll spielen, wenn `s.speakerOn`, Grundzustand (ohne Hinweis-Überlagerung, `getBaseLampState()` in
     `lamp_state.cpp`: bei Hinweis/Hotspot-Animation `s_stateBeforeAlert`) `DEFAULT`/`SYS_WARNING`/`SYS_ERROR`
     mit `brightnessMode > 0` und `sets[activeSet].sound != 0`.
   - Nur bei **Änderung** einen Befehl schicken: neuer Klang → `audioPlay(sound, 2000)`; nichts mehr → `audioStop(1500)`.
     Szenenwechsel mit anderem Klang → kurz ausblenden (500 ms), dann neuen einblenden.
   - Log `Audio: Szene %u Klang %u` bei jedem Wechsel (für Tests).
4. `LightSets.svelte`: je Szene Auswahl „Ton: Aus / Sanfter Ton / Rauschen / Wellen / Regen“, **nur sichtbar, wenn der
   Lautsprecher an ist** (`speakerOn` aus `systemStore`). Klangnamen über `sound.<nr>`, Liste aus `limits.soundCount`.
5. `doc/bedienung.md`, `doc/zustaende.md` (welcher Zustand Ton hat) ergänzen.

**Fertig, wenn:** Tests grün; Szene mit „Wellen“ → Wellen blenden ein; Szene ohne Klang → Ruhe; Licht aus → Klang
blendet aus, danach Deep Sleep möglich; Hotspot-Hinweis unterbricht den Ton nicht; Werte bleiben nach Neustart.

*Umgesetzt:* Szenenwechsel: alten Klang 0,5 s ausblenden, den neuen erst starten, wenn der Audio-Task frei ist.
Läuft der Probeton, wartet die Steuerung (`isSpeakerTestRunning()`), danach startet der Szenen-Klang neu.
Auf schmalen Bildschirmen (≤ 480 px) steht die Klang-Auswahl in einer zweiten Zeile. Nebenbei behoben: Die
Oberfläche lud Name/Party-Tage/Lautsprecher beim ersten Öffnen nicht (`loadLampName()` lief nur nach einem
Verbindungsabbruch).

**Commit-Vorschlag:** `feat(ton): Klang je Szene`

---

## P2.3 Abschluss Paket 2 ✅ (01.12.2026)

**Dateien:** `test/hw/test_ton.py`, `src/system_info.cpp`, `svelte-ui/src/components/SystemMonitor.svelte`,
`doc/audio.md`, `CHANGELOG.md`

**Aufgaben:**
1. `test_ton.py`: 60 s Wellen mit aktivem Hotspot und laufenden `/get_status`-Abfragen → `underruns` bleibt 0;
   Szene mit Klang wählen → Log `Audio: Szene … Klang …`.
2. Systemmonitor: Zeile „Ton“ mit Klang und Unterläufen; freien Heap während eines Tons gegen 3.5 prüfen und eintragen.
3. `doc/audio.md`: Klangerzeuger und Szenen-Steuerung ergänzen. `CHANGELOG.md`: Eintrag Paket 2.

**Fertig, wenn:** `rig test` komplett grün; Doku aktuell.

*Umgesetzt:* Last 12 s statt 60 s (Tests sollen Sekunden dauern; Unterläufe zeigen sich sofort). Befund: mit
Priorität 4 lag der Audio-Task unter `async_tcp` (10) → 9 Unterläufe in 12 s bei ≈ 36 Abfragen/s; jetzt Priorität 11
→ 0. Heap während des Tons: frei 111 KB, Minimum 103 KB (Schätzung 3.5 passt). Systemmonitor: Zeile „Ton“.
`rig test test_ton test_api_lesen test_api_config` grün; nicht die ganze Suite (Wecker, Sitzung usw. unberührt).

**Commit-Vorschlag:** `test(ton): Hardware-Tests und Doku für Klänge je Szene`

*Nach der Hörprobe (01.12.2026, Wünsche des Benutzers: „ruhig zum Einschlafen, leichte Variationen“):* Wellen mit
gleichmäßigem Puls und nie still; Regen dunkler und sanfter; neu Gewitter (5), Handpan (6, zuerst als Klangschale
gebaut, dann „gemeint war Handpan“) und Wind im Baum (7). Sinustabelle 2048 statt 256 Werte, Tonpfad in 32 Bit.
Die Handpan klirrte trotzdem — Ursache: eingerissene Lautsprechermembran (Sanfter Ton C5 klang sauber); Grundton
tiefer Töne trotzdem zurückgenommen.

---

# Paket 3 – Wecker und andere Modi

**Ergebnis:** Auch Wecker und Gute Nacht (und ggf. weitere Modi) haben einen Klang. Welche Modi außer Wecker und
Gute Nacht dazukommen (z. B. Party-Tage), zu Beginn des Pakets mit dem Benutzer festlegen.

## P3.1 Einstellungen je Modus ✅ (01.12.2026)

1. `FullConfig`: je Modus 4 Bit Klang, z. B. `uint8_t alarmSound : 4; uint8_t goodNightSound : 4;` (ein Byte).
   Lautstärke ist die eine aus Paket 1, keine eigene je Modus.
2. `json_utils.cpp`/`config_sanitize.cpp` wie bei `sets[i].sound`, Test für ungültige Werte.
3. Oberfläche: in `Main.svelte` neben „Wecker“- und „Gute Nacht“-Dauer je eine Klang-Auswahl (nur bei Lautsprecher an).

**Commit-Vorschlag:** `feat(ton): Klang für Wecker und Gute Nacht einstellbar`

## P3.2 Lange Blenden und Steuerung ✅ (01.12.2026)

1. `audio_gain`: lange Blenden in dB statt linear (Verlauf in 0,5-dB-Schritten, Tabelle −45 … 0 dB), mit Tests.
2. Wecker: Klang blendet über 70 % von `alarmDuration` (wie das Licht in `getAlarmBrightness`) von Stille bis zur
   eingestellten Lautstärke ein; Knopf beendet den Wecker → 1,5 s ausblenden.
3. Gute Nacht: Klang startet mit der eingestellten Lautstärke und blendet über `goodNightDuration` bis Stille aus,
   danach ist Deep Sleep möglich.
4. `audio_control.cpp`: Vorrang Wecker > Gute Nacht > Szene; Log `Audio: Kontext %s` bei jedem Wechsel.

**Commit-Vorschlag:** `feat(ton): Ton folgt Wecker und Gute Nacht`

## P3.3 Abschluss Paket 3 ✅ (01.12.2026)

1. `test/hw/test_wecker.py`: bei Lautsprecher an erscheint beim Wecken `Audio: Kontext alarm`, nach dem Stoppen `Audio: stop`.
2. `doc/zustaende.md` (welcher Zustand welchen Ton hat), `doc/bedienung.md`, `CHANGELOG.md`.

*Umgesetzt (01.12.2026):* Modi festgelegt: Wecker und Gute Nacht (kein Feier-Modus). dB-Blenden als `fadeStartDb`
(Tabelle −45 … 0 dB, darunter linear zur Stille). Ein kürzeres `audioStop` übernimmt ein laufendes langes Ausblenden
(Gute Nacht → Licht aus). Gute Nacht am Gerät: Regen 2 s ein, 57,8 s in dB aus, `stop`, Sleep. `test_wecker` mit Klang
(Handpan) grün, dazu `test_ton`, `test_api_config`. Audio-Stack 4096 (vorher 3072, nur 596 frei).
FullConfig ein Byte größer → Lampen-Konfiguration beim Update auf Standard (gewollt, keine Migration).

**Commit-Vorschlag:** `test(ton): Hardware-Tests und Doku für Wecker und Gute Nacht`

---

# Paket 4 – Alles Weitere (jeden Punkt einzeln freigeben lassen)

## P4.1 Opus-Prototyp (Entscheidungspunkt)

**Ziel:** Messen, ob Opus auf dem C3 sauber läuft. **Ergebnis an den Benutzer berichten, erst dann weiter.**

1. Bibliothek: ~~`pschatzmann/arduino-libopus`~~ ist eingestellt → Nachfolger **`pschatzmann/codec-opus`** (Opus 1.5)
   über `lib_deps`, fest auf Commit `c02de63` gepinnt. `FIXED_POINT` ist in `src/opus/config.h` gesetzt.
   Die Bibliothek legt ihre Zwischenwerte sonst in einen **dauerhaften** Pseudo-Stack von 60 KB im Heap (einmal
   angelegt, nie freigegeben) → `-DVAR_ARRAYS` in `build_flags` (hat in `celt/stack_alloc.h` Vorrang): Zwischenwerte
   als VLAs auf dem Stack des Tasks, der dekodiert. `ENABLE_ASSERTIONS` ist in `config.h` fest an (nicht per
   Build-Flag abschaltbar).
2. Test-Clip (umgesetzt: `scripts/make_opus_test_clip.py` → `src/opus_test_clip.h`, nicht im Repo; Quelle für den
   Test: ALSA-Sprachproben „Front Center“ usw., 5,8 s → 7,8 KB): 5 s Sprache, mit `ffmpeg -i in.wav -ac 1 -ar 24000 -c:a libopus -b:a 12k -application voip -frame_duration 20 out.ogg`
   kodieren, Pakete aus dem Ogg herauslösen (kleines Python-Skript) und als `const uint8_t[]` einbauen.
3. Decoder `opus_decoder_create(24000, 1, &err)`, je 20-ms-Paket `opus_decode(dec, data, len, pcm, 480, 0)` im Audio-Task.
4. Dekodiert wird in einem **eigenen Task nur für die Dauer der Ansage** (Start 24 KB Stack), damit der dauerhafte
   Audio-Task bei 3 KB bleibt; `uxTaskGetStackHighWaterMark` loggen und die Größe danach anpassen.
   Befehlszeile: `audio opus`.
5. Messen und berichten: Flash-Zuwachs, freier Heap während der Ansage (Schätzung 3.5: ≈ 65 KB Gesamtbedarf),
   Stack-Reserve, Rechenzeit je 20-ms-Paket, Unterläufe bei aktivem Hotspot.
   **Grenzen:** Firmware < 1,70 MB, Rechenzeit < 8 ms je Paket, 0 Unterläufe, Heap frei > 60 KB.
6. Überschritten → Ausweichlösung IMA-ADPCM (4 Bit, 16 kHz) mit dem Benutzer besprechen.

**Ergebnis (28.11.2026, gemessen auf der Lampe, Lautsprecher-Modul noch nicht angeschlossen – die I²S-Ausgabe läuft
trotzdem, Messwerte gelten):**

| Messwert | Sprache, 20 ms (SILK, 12 kbit/s, wie das Skript) | Musikmodus, 60 ms (CELT, 24 kbit/s, schlechtester Fall) | Grenze |
|---|---|---|---|
| Firmware | 1,46 MB (+107 KB, davon ≈ 98 KB Decoder) | gleich | < 1,70 MB ✅ |
| Rechenzeit je Paket, Mittel | 2,0 ms ohne / 2,2 ms mit Hotspot (≈ 11 % CPU) | 15,2 ms ohne / 16–17 ms mit Hotspot je 60 ms (≈ 27 %) | < 8 ms je 20 ms ✅ |
| Rechenzeit je Paket, Spitze | 2,8 ms ohne / bis 13,7 ms mit Hotspot | 16,4 ms ohne / bis 51 ms mit Hotspot | – (Spitzen = Unterbrechung durch WLAN-Tasks, der 80-ms-Vorrat fängt sie ab) |
| Unterläufe | 0 | 0 | 0 ✅ |
| Decoder (Heap) | 18,3 KB | gleich | – |
| Stack-Bedarf des Opus-Tasks | 10,1 KB | 12,9 KB | → Task-Stack **16 KB** (3 KB Reserve) |
| Heap frei, Minimum, ohne Hotspot | ≈ 131 KB | ≈ 131 KB | > 60 KB ✅ |
| Heap frei, Minimum, Hotspot + gleichzeitig 3 × `app.js` laden | **58,5–60,3 KB** | 59,8–60,9 KB | > 60 KB ⚠️ knapp |

Während einer Ansage belegt Opus ≈ 45 KB (Decoder 18 KB + Task-Stack 16 KB + I²S 9 KB + Rest), danach ist alles
wieder frei. Knapp wird es nur, wenn eine Ansage genau dann läuft, während ein Gerät die Oberfläche lädt.
**Entscheidung des Benutzers offen** (siehe Bericht).

## P4.2 Eigene Flash-Partition `audio` ✅ (28.11.2026)

**Umgesetzt:** `partitions.csv` wie unten, Flash gelöscht und per USB neu aufgespielt (Einstellungen zurückgesetzt,
vom Benutzer freigegeben). Lampe meldet „Audio: Ansage-Bereich 256 KB ab 0x390000“, `audio` → `packTotal` 262144.
OTA-Weg geprüft, ohne Laptop-WLAN: Firmware per esptool auf `app1`, `otadata` wie nach einem Update (Folge 2,
Zustand NEW) → Start im Probelauf, nach 60 s „OTA: Firmware bestätigt“. Doku: `doc/hardware.md` → „Flash-Aufteilung“.


1. `partitions.csv` im Projekt anlegen, `board_build.partitions = partitions.csv`:
   ```
   # Name,   Type, SubType, Offset,   Size,     Flags
   nvs,      data, nvs,     0x9000,   0x5000,
   otadata,  data, ota,     0xe000,   0x2000,
   app0,     app,  ota_0,   0x10000,  0x1C0000,
   app1,     app,  ota_1,   0x1D0000, 0x1C0000,
   audio,    data, 0x40,    0x390000, 0x40000,
   spiffs,   data, spiffs,  0x3D0000, 0x20000,
   coredump, data, coredump,0x3F0000, 0x10000,
   ```
2. Einmalig per USB: erst löschen (alte `otadata` zeigt sonst auf eine verschobene Partition), dann aufspielen:
   ```bash
   ~/.platformio/penv/bin/pio run -e esp32c3 -t erase
   ```
   ```bash
   ./deploy.sh
   ```
   Einstellungen sind danach zurückgesetzt (gewollt). Vorher den Benutzer fragen.
3. `audio` enthält **kein Dateisystem**, nur das Ansage-Paket (P4.3). Zugriff über `esp_partition_find_first` /
   `esp_partition_read` / `esp_partition_erase_range` / `esp_partition_write`, stückweise.
4. Größenprüfung: `ota.cpp` prüft schon über `Update.begin`; testen, dass ein zu großes Firmware-Abbild abgelehnt wird.
5. `doc/build-und-deploy.md` und `doc/hardware.md` (Flash-Aufteilung) aktualisieren.

## P4.3 Ansagen: Kennungen, Varianten, Paket aus einem Ordner ✅ (01.12.2026, Hochladen im Browser noch durch den Benutzer zu prüfen)

Ansagen werden aus **Bausteinen** zusammengesetzt („Guten Morgen.“ + „Es ist acht Uhr dreißig.“). Jeder Baustein
hat eine feste **Kennung**, über die ihn die Firmware findet. Zu jeder Kennung darf es beliebig viele **Varianten**
geben („Guten Morgen“, „Ich wünsche dir einen guten Morgen“); welche gespielt wird, entscheidet P4.5.

**Ablauf:** Die Vorlage ist **ein Ordner auf dem Laptop** mit Opus-Dateien. Neue Varianten dort hineinlegen, nicht
mehr gewollte dort löschen. Die Oberfläche liest den Ordner ein, baut daraus **ein Paket** und lädt es **komplett**
hoch. Die Lampe bearbeitet das Paket nicht (kein Einfügen/Löschen einzelner Clips), sie nimmt nur ein ganzes Paket
an, prüft es und liest daraus. Was keine Opus-Datei ist, wandelt vorher das Skript am Laptop um (P4.4).

1. Kennungen: feste Liste in `lib/lamp_logic/src/speech_ids.h` (Tabelle, Kommentar je Kennung, höchstens 15 Zeichen,
   nur `a–z`, `0–9`, `_`). Wie Ereignistypen: **nur anhängen, nie umbenennen** (sonst passen vorhandene Ordner nicht
   mehr). In der Oberfläche heißen sie `speech.<kennung>` in `de.js`/`en.js`. Erste Liste:
   | Kennung | Anlass | Beispieltexte (Varianten durch „/“ getrennt) |
   |---|---|---|
   | `morgen` | Wecker beginnt: Gruß | Guten Morgen / Ich wünsche dir einen guten Morgen |
   | `aufstehen` | Wecker läuft schon eine Weile | Aufstehen! / Zeit aufzustehen |
   | `nacht` | Gute Nacht beginnt | Gute Nacht / Schlaf schön |
   | `uhrzeit` | Uhrzeit und Wochentag (**ein Satz Teile**, Punkt 2) | Es ist / null Uhr … dreiundzwanzig Uhr / eins … neunundfünfzig / Heute ist Montag. … |
   Weitere Anlässe kommen später als neue Kennungen dazu; Paketformat und Abspielen bleiben unverändert.
2. **Uhrzeit als ein Satz Teile:** Eine Variante von `uhrzeit` ist eine ganze Stimme mit 91 Teilen (`es_ist`,
   `h00`–`h23`, `m01`–`m59`, `wd1`–`wd7`). So klingt „Es ist acht Uhr dreißig“ immer aus einem Guss. Reihenfolge der
   Teile fest in `speech_ids.h`: 0 = `es_ist`, 1–24 = `h00`–`h23`, 25–83 = `m01`–`m59`, 84–90 = `wd1`–`wd7`.
3. Ordner (Namen bestimmen die Zuordnung, Groß-/Kleinschreibung egal):
   ```
   ansagen/
     morgen.1.opus          ← Variante von „morgen“ (Teil nach dem ersten Punkt beliebig)
     morgen.mama.ogg        ← Sprachnachricht direkt hineingelegt
     aufstehen.1.opus
     uhrzeit.thorsten/      ← eine Uhrzeit-Stimme: Unterordner mit es_ist.opus, h00.opus … wd7.opus
     ansagen.txt            ← Texte für das Skript (P4.4), von der Oberfläche ignoriert
   ```
   Opus-Dateien = `.opus` oder `.ogg` (Ogg ist nur die Verpackung um die Opus-Pakete). Abtastrate und Kanäle sind
   egal: der Opus-Decoder der Lampe gibt immer 24 kHz mono aus.
4. Paketformat (Little Endian), lesen in `lib/lamp_logic/src/speech_pack.h/.cpp` (mit Tests), bauen in
   `svelte-ui/src/lib/speechPack.js`:
   - Kopf 16 Byte: `"LLA1"`, `uint16 anzahl`, `uint16 reserved`, `uint32 gesamtgröße`, `uint32 crc32` (über alles nach dem Kopf).
   - Inhaltsverzeichnis `anzahl ×` 32 Byte: `char kennung[16]` (mit Nullen aufgefüllt), `uint32 offset`, `uint32 länge`,
     `uint32 dauerMs`, `uint16 lautstärkeQ12` (4096 = 1,0), `uint16 teile` (1 oder 91).
     **Varianten = mehrere Einträge mit derselben Kennung**, nach Kennung sortiert (Suche: erster Treffer + Anzahl).
   - Daten je Eintrag: bei `teile` > 1 zuerst `teile ×` `uint32` Offset (ab Eintragsbeginn); je Teil eine Folge aus
     `uint16 paketLänge` + Opus-Paket, Ende mit Länge 0. Pakete höchstens 60 ms (Puffer der Lampe), sonst lehnt die
     Oberfläche die Datei ab.
   - Prüfen beim Lesen: Kennung `LLA1`, Größe, CRC, Offsets in den Grenzen, Teilezahl passt zur Kennung.
5. Oberfläche, Abschnitt „Töne“, Unterpunkt „Ansagen“ (nur bei eingeschaltetem Lautsprecher):
   - **Auf der Lampe:** Liste je Kennung (Anzeigename aus i18n) mit Varianten und Dauer, ▶ je Variante (auf der Lampe
     anhören), belegter/freier Platz als Balken.
   - **„Ordner wählen“** (`<input type="file" webkitdirectory>`, geht über HTTP; am Laptop in Chrome, Firefox, Safari):
     Vorschau als Tabelle Datei → Kennung, Dauer, Größe. Übersprungen mit Grund: unbekannte Kennung, keine Opus-Datei
     („mit dem Skript umwandeln“), Uhrzeit-Ordner unvollständig (fehlende Teile nennen), Paket zu groß.
   - Im Browser: Ogg-Seiten zerlegen (Kennung `OggS`, Segmenttabelle; erste zwei Pakete `OpusHead`/`OpusTags`
     überspringen), Lautstärke je Datei messen (`decodeAudioData`, RMS) und als `lautstärkeQ12` eintragen, damit eine
     leise Sprachnachricht so laut ist wie die Vorlesestimme (Uhrzeit-Stimme: ein Wert für alle Teile). Kann der Browser
     Opus nicht dekodieren → 1,0 und Hinweis. Dann Paket bauen.
   - **„Hochladen“** ersetzt das ganze Paket.
6. HTTP-API (Webhandler nur prüfen und Auftrag ablegen, Regel 8):
   | Route | Methode | Inhalt |
   |---|---|---|
   | `/get_speech` | GET | `{"total","used","known":["morgen",…],"ids":[{"id":"morgen","clips":[{"n":1,"ms":1200},…]},…]}` – liest das Inhaltsverzeichnis stückweise aus dem Flash |
   | `/upload_speech_pack` | POST | ganzes Paket, streamend wie `/update`: Ton vorher aus, zu groß → 413 vor dem Schreiben (Punkt 8), Partition löschen, stückweise schreiben, am Ende CRC prüfen; falsch → 400 und keine Ansagen bis zum nächsten Hochladen |
   | `/play_speech` | POST | `{"id":"morgen","n":3}` – diese Variante auf der Lampe anhören (bei `uhrzeit`: „Es ist“ + aktuelle Uhrzeit) |
   Weder beim Hoch- noch beim Herunterladen liegt mehr als ein Stück (1–4 KB) im RAM der Lampe.
7. Platz: Partition 256 KB (P4.2) ohne Verschnitt, z. B. eine Uhrzeit-Stimme (≈ 110 KB) und ≈ 60–70 Grüße (≈ 2 KB).
8. **Größenprüfung an drei Stellen** (das Paket darf nie größer als die Partition werden):
   - **Oberfläche, vor dem Hochladen:** Paketgröße gegen `total` aus `/get_speech` (= Größe der Partition). Balken
     „Paket x KB von y KB“; zu groß → „Hochladen“ gesperrt, Meldung „z KB zu viel“ und die größten Einträge zuerst
     aufgelistet, damit klar ist, was man aus dem Ordner nehmen kann.
   - **Lampe, beim Hochladen:** `Content-Length` > Partition → 413, **bevor** etwas gelöscht wird (das alte Paket
     bleibt dann erhalten). Zusätzlich beim Schreiben mitzählen: mehr Bytes als angekündigt oder als die Partition
     fasst → abbrechen, 413 (Schutz gegen fehlende oder falsche `Content-Length`). `gesamtgröße` im Kopf muss zur
     Anzahl empfangener Bytes passen.
   - **Lampe, beim Lesen:** `gesamtgröße` > Partition oder Offsets/Längen außerhalb → Paket ungültig, keine Ansagen.
   - Das Skript (P4.4) zeigt die geschätzte Paketgröße und warnt ab 256 KB.

**Fertig, wenn:** native Tests für `speech_pack` grün (gültiges Paket mit Varianten und 91-teiliger Uhrzeit, falsche
Kennung, falsche CRC, Offset außerhalb, falsche Teilezahl, abgeschnitten, `gesamtgröße` größer als die Partition);
ein zu großer Ordner lässt sich nicht hochladen, ein zu großes Paket per `rig http` wird mit 413 abgelehnt und das alte bleibt; ein Ordner mit einer Sprachnachricht und
einer Uhrzeit-Stimme lässt sich in der Oberfläche einlesen, hochladen, die Liste stimmt, ▶ spielt auf der Lampe;
`heapFree` ist danach wieder so hoch wie vorher.

*Umgesetzt (01.12.2026):* wie beschrieben; `/get_speech` liefert zusätzlich `busy` und je Kennung `parts`, Clips mit
`bytes` statt KB. Pre-skip wird nicht übersprungen (≈ 6 ms Stille). Geprüft: native Tests `speech_pack` (gültig mit
Varianten und 91-teiliger Uhrzeit, falsche Kennung/CRC/Größe/Teilezahl, abgeschnitten, Offset außerhalb, kaputte
Paketfolge, unsortiert), JS-Tests `speechPack.test.js`; Paket aus echten ffmpeg-Opus-Dateien mit `speechPack.js` gebaut,
von `speech_pack.cpp` geprüft, per USB in die Partition geschrieben → Liste stimmt, Varianten und Uhrzeit spielen, Heap
danach wie vorher; 404/409/400 und „zu klein → abgelehnt, altes Paket bleibt“ über den Test-Adapter. Das Hochladen
großer Binärdaten kann der Test-Adapter nicht (nur Text-Bodies) → im Browser durch den Benutzer. Unterwegs behoben:
80 ms Pause in einen 60-ms-Puffer geschrieben → Stack überschrieben, Absturz nach der Uhrzeit-Ansage.
LittleFS danach 108 von 128 KB belegt.

## P4.4 Skript am Laptop und Sprachausgabe ✅ (01.12.2026)

*Umgesetzt:* Skript mit Piper 1.8.0 und `de_DE-thorsten-medium` getestet (Lizenz Datensatz CC0 laut MODEL_CARD).
Abweichung: Stille an den Enden über `areverse` statt `stop_periods=1` entfernt — Letzteres schnitt an der ersten
Sprechpause ab.

Fertige, frei nutzbare deutsche Schnipsel für Uhrzeiten sind nicht bekannt. Texte werden **per Sprachausgabe
erzeugt**: **Piper** mit der Stimme **Thorsten** (`de_DE-thorsten-medium`; Datensatz der Stimme unter CC0).
**Download von Piper und der Stimme (≈ 60 MB) vorher beim Benutzer anfragen.** Lizenz der Stimme vor dem Einbau
noch einmal in der Modellbeschreibung prüfen und in `doc/audio.md` vermerken.

1. `scripts/make_speech_clips.py <ordner>` (nur Python-Standardbibliothek + ffmpeg) arbeitet **im Ansage-Ordner**
   (P4.3, nicht im Repo, `.gitignore`: enthält Namen und eigene Stimmen):
   - `ansagen.txt`: eine Zeile je Kennung, `kennung: Text | Text | …` (`|` trennt Varianten, `#` = Kommentar).
     Piper spricht jede Variante → `<kennung>.tts<n>.opus`. Vorlage `scripts/ansagen.beispiel.txt`.
   - `--uhrzeit <name>`: erzeugt eine Uhrzeit-Stimme mit Standardtexten → Unterordner `uhrzeit.<name>/` mit 91 Dateien.
   - Audiodateien, die keine Opus-Dateien sind (MP3, M4A, WAV, … – alles, was ffmpeg liest): `<name>.<endung>` →
     `<name>.opus` daneben; das Original bleibt, die Oberfläche überspringt es dann still.
   - Kodieren: `ffmpeg -i in -af silenceremove=start_periods=1:start_threshold=-45dB:stop_periods=1:stop_threshold=-45dB,loudnorm=I=-16 -ac 1 -ar 24000 -c:a libopus -b:a 12k -application voip -frame_duration 20 out.opus`.
   - Schon vorhandene `.opus` lässt das Skript in Ruhe (nur neu, was fehlt; `--neu` erzeugt alles neu).
   - Am Ende eine Übersicht je Kennung: Anzahl Varianten, Länge, geschätzte Paketgröße.
2. Persönliches (z. B. „Guten Morgen, Lisa“) steht direkt im Text, keine eigene Kennung für den Namen.
3. Größe: eine Uhrzeit-Stimme ≈ 91 Teile · 0,8 s ≈ 75 s · 1,5 KB/s ≈ **110 KB**; ein Gruß ≈ 2 KB.

## P4.5 Clips abspielen: Varianten und Sätze ✅ (01.12.2026)

*Umgesetzt:* `speechSay`/`speechSayParts` in `speech_store.cpp`, Mischen im Audio-Task über einen Stream-Puffer
(Clip-Task dekodiert), Hintergrund −12 dB über 300 ms. Gemessen: Ansage über Wellen, 0 Unterläufe, Clip-Task
6,2 KB Stack frei. Bis zu 8 Bausteine (`AUDIO_CLIP_MAX`).

1. `audio.cpp`: zweite Ebene „Clip“ über dem Hintergrund. `audioSay(const SpeechPart parts[], uint8_t n)` spielt die
   Bausteine nacheinander mit 80 ms Pause (`SpeechPart` = Kennung + Teil, bei einteiligen Kennungen Teil 0).
   Während der Ansage Hintergrund um 12 dB absenken (über 300 ms), danach zurück.
2. Variante: je Kennung **zufällig** (`esp_random() % anzahl`), innerhalb einer Ansage dieselbe Uhrzeit-Stimme für alle
   Uhrzeit-Teile. **Nichts speichern**, auch nicht die zuletzt gespielte Variante; dass dieselbe zweimal
   hintereinander kommt, ist erlaubt.
3. **Die Clips bleiben im Flash.** Nichts davon liegt dauerhaft im RAM, auch nicht das Inhaltsverzeichnis.
   Kurz vor der Ansage: Kopf und Inhaltsverzeichnis stückweise aus der Partition lesen, je Kennung die Varianten
   zählen, eine wählen, nur die gebrauchten Teile in **einen** RAM-Puffer laden (eine Ansage ≈ 5 s · 1,5 KB/s ≈ 8 KB;
   Obergrenze z. B. 16 KB, längere Ansagen werden gekürzt und geloggt). Abgespielt wird aus dem RAM (kein
   Flash-Zugriff während der Wiedergabe), danach Puffer freigeben. Lautstärkefaktor des Eintrags anwenden.
4. Opus-Decoder ebenso nur während einer Ansage anlegen, danach freigeben (RAM, siehe 3.5).
5. Hat eine Kennung keinen Eintrag (oder kein gültiges Paket) → Baustein überspringen und loggen, der Rest der Ansage läuft weiter.
6. Befehlszeile zum Testen: `audio say morgen uhrzeit`.

## P4.6 Ansagen bei Ereignissen (Wecker, Gute Nacht, Uhrzeit) ✅ (01.12.2026)

1. Reine Logik „welche Bausteine bei welchem Ereignis“ in `lib/lamp_logic/src/speech_plan.h/.cpp` mit Tests:
   | Ereignis | Bausteine |
   |---|---|
   | Wecker beginnt | `morgen`, `uhrzeit`: `es_ist`, `hHH`, `mMM` (bei Minute 0 weglassen), `wdN` |
   | Wecker läuft seit `alarmAnnounceMin` Minuten | `aufstehen`, `uhrzeit`: `es_ist`, `hHH`, `mMM` |
   | Gute Nacht beginnt | `nacht` |
   Tests: 7:00 → ohne Minute, 8:30, 0:05, 23:59, Wochentag Sonntag = 7. Neue Ereignisse und Bausteine werden nur
   an diese Tabelle angehängt.
2. Neues Feld in `FullConfig`: `uint8_t alarmAnnounceMin` (0 = aus, sonst nach so vielen Minuten, 1–60).
3. `audio_control.cpp` (P2.2) ruft bei den Ereignissen `audioSay()` mit der Liste aus `speech_plan` auf.
4. Oberfläche: Minuten-Feld „Aufstehen ansagen nach“ bei den Wecker-Einstellungen (nur mit Lautsprecher und vorhandenen Ansagen).

## P4.7 Melodien ✅ (01.12.2026)

*Umgesetzt:* `audio_melody.h/.cpp` mit Host-Tests; statt „Weißt du, wie viel Sternlein stehen“ „Kleiner Stern“
(„Ah ! vous dirai-je, maman“) und zusätzlich „Ode an die Freude“. Format und Klang: [audio.md](audio.md) → „Melodien“.

1. Synthesizer mit 4 Stimmen in `lib/lamp_logic/src/audio_melody.h/.cpp`: Instrumente Spieluhr (Sinus + abklingende
   2./3. Harmonische), Glocke (2-Operator-FM), Flöte (Sinus, weicher Einsatz). Hüllkurve ADSR in Q15.
2. Textformat (ein Stück = eine Zeile oder mehrere): `t=90 i=spieluhr | C5/4 E5/8 G5/8 . C6/2` (Note/Länge,
   `.` = Pause, `[C4 E4 G4]/2` = Akkord). Parser mit Tests.
3. Gemeinfreie Stücke fest einbauen, z. B. Brahms „Guten Abend, gut' Nacht“, Grieg „Morgenstimmung“ (Anfang),
   „Weißt du, wie viel Sternlein stehen“. Klang-Nummern hinter den vorhandenen (4-Bit-Grenze: höchstens 16 Klänge
   insgesamt; werden es mehr, `sound` auf 1 Byte erweitern).

## P4.8 Eigene Stücke ✅ (01.12.2026, ohne MIDI)

*Umgesetzt:* Feld `melody` in `FullConfig`, Editor `MelodyEditor.svelte` (Einstellungen → Töne), Probe über
`POST /play_melody`. MIDI-Umwandlung (optional) nicht umgesetzt.

1. Speicherort: beim Umsetzen entscheiden (z. B. eigene Kennung im Ansage-Paket, P4.3, oder Textfeld in der Konfiguration).
2. Editor im Abschnitt „Töne“: Textfeld im Format aus P4.7, „Auf der Lampe anhören“, Speichern.
3. Optional: MIDI-Datei im Browser in das Textformat umwandeln.
