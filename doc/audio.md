# Lautsprecher: Aufbau der Tonausgabe

_Stand: 01.12.2026 · Paket 1 abgeschlossen (P1.1–P1.5, siehe [plan-lautsprecher.md](plan-lautsprecher.md))_

Die Lampe spielt Töne über einen I²S-Verstärker **MAX98357A** an den Pins **G5 (BCLK), G6 (LRC), G7 (DIN)**. Das sind
dieselben Pins wie beim RDS-Modul: Es ist immer nur eins angeschlossen, die Firmware lässt nur eins von beiden
einschalten. Verdrahtung und Messwerte: [hardware.md](hardware.md) → „Lautsprecher (MAX98357A) statt RDS“.

## Bausteine

| Datei | Aufgabe |
|---|---|
| `lib/lamp_logic/src/audio_sounds.h` | Klang-Nummern (0 Aus, 1 Sanfter Ton, 2 Rauschen, 3 Wellen, 4 Regen), Abtastrate 24 kHz |
| `lib/lamp_logic/src/audio_synth.h/.cpp` | Klangerzeuger in Ganzzahl-Rechnung (der ESP32-C3 hat keine FPU) |
| `lib/lamp_logic/src/audio_gain.h/.cpp` | Lautstärke-Stufen, Grenze aus Ohm/Belastbarkeit, lineare Blenden (`Fade`) |
| `include/audio.h`, `src/audio.cpp` | Audio-Task, Befehls-Queue, I²S-Treiber, Zustand |
| `src/web_commands.cpp` | Probeton (`/speaker_test`): Start in `loop()`, nach 3 s ausblenden |
| `src/route_handlers.cpp` | `/get_speaker`, `/speaker_test`, Ausschluss RDS ↔ Lautsprecher bei `/set_option` |

Die Teile in `lib/lamp_logic/src/` laufen ohne Arduino und haben Host-Tests (`./test/native/run.sh`).

## Ablauf

```
loop() / Webhandler / Befehlszeile
        │  audioPlay(sound, fadeInMs) · audioStop(fadeOutMs)   (threadsicher: nur in die Queue legen)
        ▼
   Queue (4 Befehle)
        │
        ▼
audio-Task (Priorität 11: über dem Webserver, unter lwIP/WLAN; 3 KB Stack)
   ├─ wartet ohne Ton blockierend auf die Queue (kostet keine Rechenzeit)
   ├─ PLAY: I²S anlegen, DMA mit Stille vorfüllen, Takte starten
   ├─ je 10-ms-Block (240 Proben): Queue prüfen → Klang rechnen → Verstärkung anwenden → i2s_channel_write()
   │     i2s_channel_write() blockiert, bis im DMA-Puffer Platz ist — das gibt den Takt vor
   └─ STOP: ausblenden, 100 ms Stille, I²S abbauen, Pins G5–G7 Ausgang LOW (Verstärker stumm)
```

Ein neues PLAY während eines Tons wechselt den Klang ohne Pause (neu einblenden).

## Klänge

Alle Klänge rechnet `audio_synth.cpp` zur Laufzeit, nur mit Ganzzahlen; Zufall per xorshift32 (gleicher Startwert →
gleiche Ausgabe, im Audio-Task je Start `esp_random()`).

| Nr. | Klang | Aufbau |
|---:|---|---|
| 1 | Sanfter Ton | C5 + Oktave (30 %), Anschlag alle 4 s, Abklingen mit 1 s Zeitkonstante |
| 2 | Rauschen | rosa (Voss-McCartney, 8 Zeilen + weißer Anteil), ≈ −13 dBFS |
| 3 | Wellen | zwei Wellen (Periode je 7–13 s, zufällig): braunes Rauschen durch einen Tiefpass, der am Kamm heller wird (70 → 700 Hz), plus Gischt (Hochpass · Hüllkurve⁴) |
| 4 | Regen | gedämpftes rosa Rauschen (60 %) plus ≈ 25 Tropfen je Sekunde (kurze gefilterte Rauschstöße, ≈ 8 ms, höchstens 4 gleichzeitig) |

Rechenzeit auf dem Gerät je 10-ms-Block: höchstens 0,64 ms (Regen), Grenze 2 ms. Der Task loggt einmal pro Minute
`Audio: Block max … us in 60 s, Unterlaeufe …`.

## Klang je Szene

Jede Szene hat ein 4-Bit-Feld `sound` (im selben Byte wie `animationMode`, die Szene bleibt 5 Byte).
`audio_control.cpp` vergleicht in jedem `loop()`-Durchlauf (nach `updateLed()`) den Soll-Klang mit dem, den sie
gestartet hat, und schickt nur bei einer Änderung einen Befehl:

| Lage | Befehl |
|---|---|
| Soll aus (Licht aus, Lautsprecher aus, Wecker/Gute Nacht/Party/Sleep, Szene ohne Klang) | `audioStop(1500)` |
| anderer Klang | `audioStop(500)`, sobald der Task frei ist `audioPlay(neu, 2000)` |
| gleicher Klang, aber der Task ist still (Probeton vorbei, `audio stop`, OTA) | neu starten |
| Probeton läuft | warten |

Soll-Klang nur im **Grundzustand** Normalbetrieb, Systemwarnung oder Systemfehler mit Helligkeit > 0; während
eines Hinweises oder der Hotspot-Animation zählt der Zustand davor. Jede Änderung des Solls loggt
`Audio: Szene <nr> Klang <nr>`.

## Lautstärke und Blenden

Verstärkung je Probe = **Lautstärke** · **Blende** (beides Q15, 32767 = 1,0):

- **Lautstärke** = Stufe (`volume` 0–7: −28 … 0 dB in 4-dB-Schritten) · Grenze aus `speaker4Ohm`/`speakerPower`
  (`min(1, sqrt(W / P_max))`, P_max = 3,0 W an 4 Ω bzw. 1,6 W an 8 Ω). Beides feste Tabellen in `audio_gain.cpp`.
  Der Task liest die drei Felder je Block aus `SystemSettings`; eine Änderung gleitet über **300 ms** auf den neuen Wert.
- **Blende**: `audioPlay` blendet über `fadeInMs` ein, `audioStop` über `fadeOutMs` aus — **mindestens 10 ms**, damit
  Start und Ende nie knacken.
- Innerhalb eines Blocks wird linear vom Wert am Anfang zum Wert am Ende interpoliert (kein „Zippern“).

Standard: 4 Ω, 1 W, Stufe 4 von 8. 4 Ω ist die strengere Grenze und damit auch an einem 8-Ω-Lautsprecher sicher.

## Ausschluss RDS ↔ Lautsprecher

- `/set_option` lehnt `rdsClock` an mit **409** ab, solange der Lautsprecher an ist, und umgekehrt.
- `processWebCommands()` prüft das noch einmal mit dem Stand in `loop()` (zwei Aufträge können sich kreuzen).
- `audioPlay()` und `/speaker_test` lehnen ab, solange RDS an ist (dann gehören G5–G7 dem RDS-Modul).
- Bei eingeschaltetem Lautsprecher fasst die RDS-Initialisierung G5–G7 nicht an.

## Einschalten in der Oberfläche

Einstellungen → **Töne** → **Testen** spielt 3 s den Probeton, auch bei ausgeschaltetem Lautsprecher. Ist er noch aus,
fragt die Oberfläche danach **„Ton gehört?“**: Nur **Ja** schaltet ihn ein, **Nein** zeigt einen Hinweis zur
Verdrahtung. Ausschalten geht immer am Schalter.

## Gemessen (ESP32-C3, 24 kHz, 16 bit)

| Wert | Messung |
|---|---|
| RAM während eines Tons | ≈ 10,5 KB (DMA 8 × 240 Frames + Block-Puffer), danach wieder frei |
| Stack des Audio-Tasks | 3072 Byte, davon 1272 frei (mit Blenden, 01.12.2026) |
| Rechenzeit | ≈ +3 Prozentpunkte CPU |
| Unterläufe | 0 in 60 s mit Hotspot; mit Wellen und ≈ 35 HTTP-Abfragen/s über den Hotspot: **9 in 12 s bei Priorität 4**, **0 bei Priorität 11** (`test_ton`, 01.12.2026) |
| Heap während eines Tons (Wellen, Hotspot, Dauerabfragen) | frei 111 KB, Minimum 103 KB, größter Block 99 KB |
| Deep Sleep | nicht, solange ein Ton läuft (`isAudioBusy()`); davor Pins LOW mit Hold |

## Befehle und Tests

- Befehlszeile (über den Test-Adapter): `audio`, `audio play 1`, `audio stop` (300 ms ausblenden) — siehe
  [testrig.md](testrig.md#befehlszeile-der-lampe-über-rx).
- Hardware-Test `test_ton`: Felder von `/get_speaker`, Probeton im Log (Start, Ende nach ≤ 5 s), Ausschluss RDS ↔
  Lautsprecher in beide Richtungen (409), Klang je Szene unter Last (Wellen + 12 s Dauerabfragen über den Hotspot →
  keine Unterläufe, Heap im Testausdruck).
- Systemmonitor (Einstellungen → System): Zeile **Ton** mit laufendem Klang und Unterläufen seit dem Start.
