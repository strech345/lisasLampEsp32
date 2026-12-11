# Hardware und GPIO-Belegung

_Stand: November 2026 · Board: ESP32-C3 Super Mini_

Maßgeblich im Code ist [`include/pins.h`](../include/pins.h). Pins nur dort ändern, nie direkt in den Modulen.
Jeder Pin lässt sich für eine andere Hardware-Variante per `build_flags = -DPIN_…=x` überschreiben.

![ESP32-C3 Super Mini](esp32c3supermini.jpeg)

---

## Verdrahtung (Draufsicht)

```
                              ┌─── USB-C ───┐   ← Aufspielen (USB-JTAG, GPIO18/19)
                              │             │
    RDA5807M SDA ─── G5 ──────┤             ├──── 5V  ──────────── [5V Netzteil]
    RDA5807M SCL ─── G6 ──────┤             ├──── GND ──────────── [GND Sammelschiene]
    RDA5807M VCC ─── G7 ──────┤  ESP32-C3   ├──── 3V3 ──────────── [3V3]
   (Onboard LED) ─── G8 ──────┤  Super Mini ├──── G4  ── CLK ─┐
   (Boot-Taster) ─── G9 ──────┤             ├──── G3  ── SW  ─┤── KY-040 Encoder
    WS2812B Data ─── G10 ─────┤  ┌───────┐  ├──── G2  ── DT  ─┘
      (RX0 frei) ─── G20 ─────┤  │ Chip  │  ├──── G1  ──────────── XTAL_32K_N ─┐
  Serial-Log TX0 ─── G21 ─────┤  └───────┘  ├──── G0  ──────────── XTAL_32K_P ─┴─ 32k Quarz (opt.)
                              │             │
                              └─────────────┘

Stromversorgung der Peripherie:
  RDA5807M VCC/GND    ── über G7 geschaltet (LOW = stromlos)
  WS2812B  VCC        ── 5V direkt
  KY-040   VCC        ── 3V3
```

---

## Belegung

| GPIO | Konstante (`pins.h`) | Funktion | Modul | Richtung | Anmerkungen |
|-----:|---|---|---|:---:|---|
| 0 | — | XTAL_32K_P | RTC-Quarz (optional) | — | fest im Chip; Anlauf-Pulse bei Suche/Aktivierung |
| 1 | — | XTAL_32K_N | RTC-Quarz (optional) | — | fest im Chip; nichts anderes anschließen |
| 2 | `PIN_ENCODER_DT` | Encoder DT | KY-040 | IN | interner Pullup (Modul hat eigene Pullups) |
| 3 | `PIN_ENCODER_SW` | Encoder-Taster | KY-040 | IN | gedrückt = LOW; Pullup + Pad-Hold im Deep Sleep → **Wakeup** |
| 4 | `PIN_ENCODER_CLK` | Encoder CLK | KY-040 | IN | Pullup + Pad-Hold im Deep Sleep → **Wakeup** bei Drehung |
| 5 | `PIN_RDS_SDA` | I²C SDA | RDA5807M | BIDIR | 4,7 kΩ Pullup auf 3V3 empfohlen |
| 6 | `PIN_RDS_SCL` | I²C SCL | RDA5807M | OUT | 4,7 kΩ Pullup auf 3V3 empfohlen |
| 7 | `PIN_RDS_POWER` | Modul-Strom | RDA5807M | OUT | HIGH = an, LOW = stromlos |
| 5 / 6 / 7 | `PIN_I2S_BCLK` / `PIN_I2S_LRC` / `PIN_I2S_DIN` | I²S Bittakt / Kanaltakt / Daten | MAX98357A (statt RDA5807M) | OUT | **entweder RDS oder Lautsprecher**, siehe unten |
| 8 | `PIN_STATUS_LED` | Status-LED | Onboard (blau) | OUT | invertiert (LOW = an) |
| 9 | `PIN_BOOT_BUTTON` | Boot-Taster | Onboard | IN | gedrückt = LOW; 10 s halten = Werksreset (rot blinkender Countdown) |
| 10 | `PIN_LED_STRIP` | LED-Daten | WS2812B GRBW (Anzahl einstellbar, Standard 4) | OUT | 300–500 Ω Serienwiderstand empfohlen |
| 18 | — | USB D− | USB-JTAG | BIDIR | Aufspielen + USB-Log; im Deep Sleep abgeschaltet · **Reserve-Pin**, siehe unten |
| 19 | — | USB D+ | USB-JTAG | BIDIR | Aufspielen + USB-Log; im Deep Sleep abgeschaltet · **Reserve-Pin**, siehe unten |
| 20 | — | RX0 | UART0 | IN | frei |
| 21 | — | TX0 | UART0 | OUT | serielles Log (115200 Baud), mitgelesen vom Test-Adapter (C6 GPIO18, [testrig.md](testrig.md)); alternativ USB, Einstellungen → System |
| 12–17 | — | Flash-SPI | internes Flash | — | reserviert, nie als GPIO verwenden |

### Lautsprecher (MAX98357A) statt RDS an G5–G7

Es ist immer nur **eins** angeschlossen: RDA5807M **oder** MAX98357A. Die Firmware schließt beides aus
(Einstellungen → **Töne** → „Lautsprecher verwenden“ geht nur bei ausgeschaltetem RDS und umgekehrt, sonst 409).
Bei eingeschaltetem Lautsprecher fasst die RDS-Initialisierung G5–G7 nicht an (kein `Wire.begin`, keine
Modulsuche). Beim Umbau auf den Lautsprecher die 4,7-kΩ-I²C-Pullups an G5/G6 entfernen.

| MAX98357A | an | Hinweis |
|---|---|---|
| VIN | 5V | **eigene Leitung direkt von der 5-V-Einspeisung** (nicht über Strip/gemeinsame Steckbrett-Schiene); 470–1000 µF Elko (≥ 10 V, Minus an GND) direkt am Modul |
| GND | GND | **eigene, kurze Leitung direkt zum GND des ESP** — über sie darf kein LED-Strom fließen (siehe unten) |
| BCLK | **G5** | 100 kΩ nach GND empfohlen (ruhiger Pegel beim Start/Deep Sleep) |
| LRC | **G6** | – |
| DIN | **G7** | 100 kΩ nach GND empfohlen |
| SD | VIN | an VIN legen: nicht jedes Modul hat den Pull-up nach VIN (Adafruit ja, Klone oft nicht) — offen schaltet der Verstärker dann zufällig an/aus (Knacken oder Stille). An VIN = linker Kanal, die Firmware sendet L = R |
| GAIN | offen (9 dB) | leiser/feiner für kleine Lautsprecher: GAIN an VIN (6 dB) |
| + / − | Lautsprecher | 4 Ω oder 8 Ω (Gleichstrom-Messung ≈ 3–4 Ω bzw. 6–7 Ω); kein Pol an GND (Brückenausgang) |

**Verkabelung gegen Knacken (gemessen 01.12.2026):** Teilen sich LED-Strip und Verstärker die 5-V-/GND-Leitungen
(Kette oder gemeinsame Steckbrett-Schiene), knackt der Lautsprecher, sobald die LEDs leuchten — schon auf Stufe 1.
Ursache sind die PWM-Strompulse der WS2812: Sie verschieben die Masse des Verstärkers gegenüber der des ESP, auf die
sich BCLK/LRC/DIN beziehen. Ein Elko am Strip half nicht, die Unterläufe der Firmware standen dabei auf 0. Geholfen
hat: **Verstärker mit eigenen Leitungen für 5 V und GND direkt an die Einspeisung bzw. den ESP (sternförmig)**.
Kein Lackdraht und keine blanke Litze im Steckbrett (schlechter Kontakt → Knistern).

**Pflicht-Umbau des Verstärker-Moduls:** Ferritperlen am Ausgang überbrücken, siehe unten (sonst scheppern Musik und
Handpan schon leise).

Probeton: Einstellungen → Töne → **Testen** oder Befehlszeile `audio play 1` / `audio stop`
(Plan: [plan-lautsprecher.md](plan-lautsprecher.md)).

**Deep-Sleep-Wakeup** funktioniert nur an RTC-fähigen GPIOs (0–5). `PIN_ENCODER_SW` und `PIN_ENCODER_CLK`
müssen deshalb dort liegen. CLK weckt nur, wenn der Pin vor dem Schlaf HIGH ist (Encoder in Rastung).

### Umbau MAX98357A: Ferritperlen am Ausgang überbrücken

**Quelle:** [ESP32-audioI2S, Diskussion #1406 „MAX98357A (Adafruit / Clones): Persistent Crackling & Noise
Fix“](https://github.com/schreibfaul1/ESP32-audioI2S/discussions/1406) — in der README der Bibliothek ESP32-audioI2S
verlinkt; dort mit Foto, auf dem die Stellen markiert sind. Mehrere Nutzer berichten dasselbe Fehlerbild und dieselbe
Abhilfe.

**Fehlerbild:** Musik und Klänge mit mehreren Tönen (Handpan, Hang-Aufnahme) klingen übersteuert/scheppernd, schon bei
geringer Lautstärke; reine Einzeltöne klingen dagegen noch „in Ordnung, nur schrill“. Wird es leiser (Stufe 3), ist
es sauber, aber kaum zu hören. Firmware, Versorgung (VIN bricht nicht ein), Lautsprecher und Verdrahtung waren in
Ordnung; das war auch in der Diskussion so (dort zusätzlich erfolglos: andere Lautsprecher, Netzteile, Module, ESP32,
Abtastraten, Bibliotheken, Kondensatoren, Widerstände in den I²S-Leitungen).

**Ursache:** Auf billigen Modulen (Klone) sitzt am Lautsprecher-Ausgang ein Entstörfilter aus Ferritperlen, die für
den Strom zu schwach ausgelegt sind. Sie sättigen schon bei wenigen Milliwatt und verzerren dann. Analog Devices
empfiehlt solche Filter nur gegen Abstrahlung bei langen Lautsprecherleitungen; der Chip darf laut Datenblatt direkt
an den Lautsprecher.

**Messung bei uns (08.12.2026, Messtest mit Handy-Aufnahme, siehe [audio.md](audio.md) → „Klang verzerrt“):**

| | vor dem Umbau |
|---|---|
| 1-kHz-Pegeltreppe | 3. Oberwelle −59 / −51 dB, dann **sprunghaft −25 dB** ab einer festen, sehr niedrigen Schwelle; oben gestaucht |
| Zweiton 400 + 500 Hz | Mischtöne bei 300 / 600 / 1300 / 1400 Hz bis −37 dB (deshalb klingen Klänge mit mehreren Tönen schlimm) |
| Hang-Aufnahme | über 1,6 kHz fast nur noch Verzerrung |

Nach dem Umbau: Handpan sauber (Höreindruck).

**Umbau (so beschreibt es die Diskussion, Bild dort):**

1. Strom aus. Das Modul von oben ansehen, die Lautsprecher-Schraubklemme oben.
2. Direkt unter der Klemme sitzen **vier kleine SMD-Bauteile in einer Reihe** (im Foto rote Linie): außen je ein
   **beiges**, in der Mitte zwei **schwarze**.
3. **Alle vier** auslöten bzw. entfernen.
4. Auf den Plätzen der **beiden mittleren (schwarzen)** je eine **Zinnbrücke** von einer Lötfläche zur anderen setzen
   (im Foto grüne Linien) — so ist jeder Ausgang (OUT+ und OUT−) direkt mit der Klemme verbunden.
5. Auf den Plätzen der beiden äußeren (beigen) **keine** Brücke.

Einordnung (eigene Deutung, nicht aus der Diskussion): Die schwarzen sind die Ferritperlen in den beiden
Lautsprecherleitungen — ohne Brücke wäre der Lautsprecher abgetrennt. Die beigen sind vermutlich die kleinen
Kondensatoren des Filters gegen Masse; ohne sie bleibt der Ton verbunden.

**Danach beachten:** Ohne Filter strahlt der Ausgang (Klasse D, ≈ 300 kHz) über die Lautsprecherleitung stärker ab —
Leitungen kurz halten (unter ≈ 30 cm). Ein anderes Modul (z. B. Original Adafruit) hat bessere Ferrite; laut
Diskussion tritt das Problem dort nicht auf.

### Reserve-Pins GPIO18/19 (USB D−/D+)

Noch nicht belegt. Beide lassen sich als normale GPIOs nutzen, wenn die Pins knapp werden. Dabei gilt:

- **Kein USB, solange die Pins anders genutzt werden.** USB-Log und Aufspielen per USB fallen dann weg.
  Aufspielen geht weiter über den Download-Modus (BOOT halten, Reset), denn der ROM-Bootloader schaltet
  USB dort wieder ein.
- **USB-Pad vorher abschalten.** Sonst bleibt der interne 1,5-kΩ-Pullup an D+ aktiv.
- **Ist ein PC angesteckt, liegt USB-Datenverkehr auf den Leitungen.** Passend sind deshalb nur Signale
  ohne Pullups, die Störimpulse vertragen und selten gebraucht werden, z. B. I2S-Ton (MAX98357A).
  Ungeeignet sind WS2812B-Daten, I²C (wegen der Pullups) und Wakeup-Pins.
- `HWCDC::isPlugged()` erkennt einen angeschlossenen Host an den SOF-Paketen. Damit kann die Firmware
  die Pins nur dann umschalten, wenn kein PC dran ist. Das funktioniert nur, solange die Pins im USB-Modus sind.
- **Beim Super Mini nicht auf der Stiftleiste:** Man muss an die USB-Buchse oder die Pads daneben löten.
  Die Drähte möglichst kurz halten.

---

## Empfohlene Schutzbeschaltung

| Bauteil | Maßnahme |
|---|---|
| WS2812B Data | 300–500 Ω Serienwiderstand direkt an GPIO10 |
| RDA5807M I²C | 4,7 kΩ Pullups SDA und SCL → 3V3 |
| RDA5807M Strom | GPIO7 → NPN-Transistor oder P-Kanal-MOSFET |
| 32-kHz-Quarz | so nah wie möglich an GPIO0/GPIO1 |

---

## CPU-Takt: fest 160 MHz

Der Takt steht fest in `platformio.ini` (`board_build.f_cpu = 160000000L`) und wird zur Laufzeit
nicht geändert. Der Systemmonitor zeigt ihn unter **System → CPU-Takt** (`cpuMhz` in `/get_system_info`).

- **Warum nicht 80 MHz:** Damit verlor der Hotspot nach jeder Einwahl 10–20 s lang ICMP-/TCP-Pakete,
  die Weboberfläche lud erst danach – auch am Handy. Mit 160 MHz ist sie nach 0,1–0,5 s erreichbar
  (Messung mit dem Test-Adapter, [testrig.md](testrig.md); `test_wlan` erlaubt höchstens 5 s).
- **Warum kein Umschalten (Entscheidung Nov. 2026):**
  - *Automatisch nach Last* (ESP-IDF-Energieverwaltung) bräuchte `CONFIG_PM_ENABLE`, das im
    vorkompilierten Arduino-Core aus ist – eigene Framework-Builds und neue Tests von LED-Timing,
    UART, Encoder und WLAN wären nötig.
  - *Selbst nach gemessener CPU-Last* käme zu spät: Der Engpass ist eine kurze Spitze direkt nach
    der Einwahl.
  - *Nach WLAN-Zustand* (160 MHz nur mit WLAN) wäre einfach, spart aber nur einige mA – gegenüber den
    LEDs vernachlässigbar, im Deep Sleep spielt der Takt keine Rolle, und die Lampe hängt am Netzteil.
- Wird der Takt doch einmal geändert: danach `rig test test_wlan` laufen lassen (`test_6_einwahl_dauer` prüft die Grenzen).

---

## Flash-Aufteilung

4 MB Flash, Tabelle in [`partitions.csv`](../partitions.csv) (seit 28.11.2026; vorher `min_spiffs.csv`):

| Bereich | Adresse | Größe | Inhalt |
|---|---|---|---|
| `nvs` | 0x9000 | 20 KB | Einstellungen, Wecker, Szenen (Preferences) |
| `otadata` | 0xE000 | 8 KB | welcher Firmware-Platz startet (OTA) |
| `app0` | 0x10000 | 1,75 MB | Firmware, Platz 1 |
| `app1` | 0x1D0000 | 1,75 MB | Firmware, Platz 2 (ein OTA-Update schreibt in den gerade nicht laufenden Platz) |
| `audio` | 0x390000 | 256 KB | Ansage-Paket (Lautsprecher, [plan-lautsprecher.md](plan-lautsprecher.md) P4.2/P4.3); kein Dateisystem |
| `spiffs` | 0x3D0000 | 128 KB | LittleFS mit der Weboberfläche (`data/`) |
| `coredump` | 0x3F0000 | 64 KB | Absturzprotokoll |

- Die Firmware war beim Umstellen 1,46 MB groß (mit Opus-Decoder) → ≈ 290 KB Luft je Platz.
- Die Lampe meldet den Ansage-Bereich beim Start („Audio: Ansage-Bereich 256 KB ab 0x390000“) und in
  `audio` auf der Befehlszeile (`packTotal`).
- **Die Tabelle lässt sich nur per USB ändern, mit vorherigem Löschen** (sonst zeigt `otadata` auf einen verschobenen
  Platz); alle Einstellungen sind danach zurückgesetzt:
  ```bash
  ~/.platformio/penv/bin/pio run -e esp32c3 -t erase
  ```
  ```bash
  ./deploy.sh
  ```
- Ein Firmware-OTA lässt `audio`, `spiffs` (nur beim Paket mit Oberfläche) und `nvs` unberührt. Geprüft nach der
  Umstellung: Firmware auf `app1` gelegt, Start im Probelauf, nach 60 s bestätigt.

---

## RAM

Der Systemmonitor zeigt unter **Arbeitsspeicher → Heap** den belegten Anteil des Heaps (`heapTotal − heapFree`,
≈ 276 KB gesamt). Statischer RAM (globale Variablen) liegt bei ≈ 52 KB und ist schon abgezogen; er steht dort
als eigene Zeile „Feste Variablen“, ebenso der Programmcode im RAM (IRAM) und das RTC-RAM. Die Belegung jeder
Flash-Partition zeigt die Gruppe **Flash-Speicher** (Aufteilung siehe unten).

**Messung (27.11.2026, temporärer Diagnose-Build, Hotspot an, ein Gerät verbunden):**

| Schritt | belegt |
|---|---|
| vor `setup()` (Tasks des Kerns, NVS, Arduino) | ≈ 45 KB |
| LEDs (WS2812FX + Pixelpuffer) | ≈ 4 KB |
| `initWiFiController` (WLAN-Treiber für den Kanal-Scan, Webserver-Routen) | ≈ 30 KB |
| `startWifi` (STA, Webserver, `async_tcp`-Task) | ≈ 53 KB |
| Hotspot + Verbindungen + `async_udp` (DNS des Captive-Portals) | ≈ 15–20 KB |

**Task-Stacks** (frei = kleinster je gemessener Rest):

| Task | Größe | frei | einstellbar |
|---|---|---|---|
| `async_tcp` (Webhandler) | 8 KB (Bibliothek: 16 KB) | ≈ 4,8 KB | `CONFIG_ASYNC_TCP_STACK_SIZE` in `platformio.ini` |
| `loopTask` (`setup()`/`loop()`) | 8 KB | ≈ 5,6 KB | `SET_LOOP_TASK_STACK_SIZE()` |
| `async_udp` | 4 KB | ≈ 3,7 KB | `-DARDUINO_UDP_TASK_STACK_SIZE` |
| `audio` (Lautsprecher) | 3 KB | ≈ 1,2 KB | `AUDIO_TASK_STACK` in `src/audio.cpp` |
| `esp_timer`, `Tmr Svc`, `sys_evt`, `tiT`, `wifi`, `arduino_events` | 2–8 KB | | nein (vorkompilierter Kern) |

- `async_tcp` brauchte mit allen GET-Routen, den Dateien der Weboberfläche und `/login` ≈ 3,3 KB.
  Die 8 KB lassen Reserve für ungetestete Wege (OTA-Upload, `set_config`).
  Ändern sich Webhandler stark: Stack-Rest erneut messen (`uxTaskGetSystemState`, nur im Diagnose-Build).
- **Lautsprecher** (gemessen 27.11.2026, Sanfter Ton 60 s bei Hotspot und Seitenabrufen): dauerhaft ≈ 3,5 KB
  (Task-Stack, Sinustabelle, Queue), während eines Tons zusätzlich ≈ 10,5 KB (I²S-DMA 8 × 240 Frames, Block-Puffer,
  Treiber) — nach dem Stoppen wieder frei. CPU-Last ≈ +3 Prozentpunkte, 0 Unterläufe.
- WLAN-Treiberpuffer, lwIP und IPv6 stecken im vorkompilierten Arduino-Kern (`sdkconfig`) und lassen sich
  ohne eigenen Framework-Build nicht verkleinern.

---

## Encoder (KY-040)

- 4 Signalwechsel pro Rastung (voller Quadratur-Zyklus), in der Rastung sind DT und CLK beide HIGH.
- Die Firmware zählt die Rohflanken und wertet erst in der Rastung aus (`handleRotation()` in
  `src/button.cpp`). Prellen und verlorene Flanken verschieben die Zählung dadurch nicht dauerhaft.
- Die Beschleunigung der Bibliothek AiEsp32RotaryEncoder ist abgeschaltet.

---

## Optionaler 32,768-kHz-Uhrenquarz (XTAL_32K)

| Taktquelle | Typische Abweichung |
|---|---|
| Interner RC-Oszillator | ca. 1–2 % (bei 5 h Deep Sleep einige Minuten) |
| Externer 32k-Quarz | ca. 20–100 ppm (wenige Sekunden pro Tag) |

`src/rtc_crystal.cpp` sucht den Quarz per `rtc_clk_cal()` (schwingt er mit 32.000–33.000 Hz?):

- **Deaktiviert:** beim Start keine Suche. Nach dem Anlöten in der Weboberfläche (Einstellungen →
  Synchronisation) **Quarz suchen** drücken (`POST /search_rtc_crystal`); die Suche läuft nicht blockierend
  in `rtcCrystalLoop()`. Erst mit gefundenem Quarz lässt sich der Schalter einschalten.
- **Aktiviert, beim Einschalten/Neustart:** Prüfung, dann Umschalten der Taktquelle. Ein Quarz braucht nach dem
  ersten Einschalten eine Weile zum Anschwingen (am Gerät gemessen 0,5–0,8 s); die Prüfung misst deshalb sofort
  und dann bis zu 2 s lang alle 50 ms. Nach einem Neustart schwingt er meist noch (≈ 35 ms). Nach dem Umschalten
  wird der Kalibrierwert der Systemzeit neu gesetzt (`esp_clk_slowclk_cal_set`), sonst rechnete die RTC-Zeit
  mit der Periode des RC-Oszillators weiter.
- **Aktiviert, nach Deep Sleep:** dieselbe Prüfung (der Quarz schwingt im Schlaf weiter → ≈ 35 ms), denn der
  Startcode stellt die Taktquelle bei jedem Start auf den RC-Oszillator zurück. War der Quarz beim Einschalten
  nicht da, wird nach dem Aufwachen nicht erneut gesucht (sonst 2 s pro Aufwachen).
- **Aktiviert, aber fehlt** (abgelötet, kalte Lötstelle): Die Prüfung schlägt fehl, die Lampe bleibt auf dem
  RC-Oszillator, protokolliert „RTC: kein Quarz“ und meldet in der Oberfläche „Beim letzten Einschalten nicht
  gefunden“. Fällt er **während** des Betriebs aus, bemerkt das die Firmware nicht (siehe README → Mögliche TODOs).

Das Log zeigt `RTC: Kalibrierung … Anlauf … ms` und `RTC: Kalibrierwert alt -> neu`. Die Umschaltung
erfordert einen Neustart.
Der Deep-Sleep-Vorlauf rechnet mit 1,5 % (RC) bzw. 100 ppm (Quarz) Abweichung.
Der Systemmonitor zeigt unter **System → RTC-Takt** die aktive Quelle und die live gemessene Frequenz mit
Abweichung vom Nennwert (`rtcSrc`/`rtcNomHz`/`rtcHz` in `/get_system_info`, gemessen in `systemInfoLoop()` nur bei offenem Monitor
per `rtc_clk_cal()` gegen den 40-MHz-Hauptquarz, der selbst ±10 ppm hat).
