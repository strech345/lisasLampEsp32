# Lautsprecher: Aufbau der Tonausgabe

_Stand: 01.12.2026 · Paket 1 abgeschlossen (P1.1–P1.5, siehe [plan-lautsprecher.md](plan-lautsprecher.md))_

Die Lampe spielt Töne über einen I²S-Verstärker **MAX98357A** an den Pins **G5 (BCLK), G6 (LRC), G7 (DIN)**. Das sind
dieselben Pins wie beim RDS-Modul: Es ist immer nur eins angeschlossen, die Firmware lässt nur eins von beiden
einschalten. Verdrahtung und Messwerte: [hardware.md](hardware.md) → „Lautsprecher (MAX98357A) statt RDS“.

## Bausteine

| Datei | Aufgabe |
|---|---|
| `lib/lamp_logic/src/audio_sounds.h` | Klang-Nummern (0 Aus, 1 Wellen … 5 Wind, 6 Klangschale, 7 Kalimba, 8 Windspiel; 15 nur intern: Probeton), Abtastrate 24 kHz (Klänge; Ausgabe 48 kHz) |
| `lib/lamp_logic/src/audio_synth.h/.cpp` | Klangerzeuger in Ganzzahl-Rechnung (der ESP32-C3 hat keine FPU) |
| `lib/lamp_logic/src/audio_upsample.h/.cpp` | Abtastrate 24 → 48 kHz verdoppeln (Halbband-Filter) für den Verstärker |
| `lib/lamp_logic/src/audio_gain.h/.cpp` | Lautstärke-Stufen, Grenze aus Ohm/Belastbarkeit, Lautstärke-Kurven (`curveGainQ15`), Ansage-Anhebung (`voiceGainQ15`), Blenden (`Fade`) |
| `include/audio.h`, `src/audio.cpp` | Audio-Task, Befehls-Queue, I²S-Treiber, Zustand |
| `src/web_commands.cpp` | Probeton (`/speaker_test`) und Klang-Probe (`/play_sound`): Start in `loop()`, nach 3 s bzw. 20 s ausblenden |
| `src/route_handlers.cpp` | `/get_speaker`, `/speaker_test`, `/play_sound`, Ausschluss RDS ↔ Lautsprecher bei `/set_option` |

Die Teile in `lib/lamp_logic/src/` laufen ohne Arduino und haben Host-Tests (`./test/native/run.sh`).

## Ablauf

```
loop() / Webhandler / Befehlszeile
        │  audioPlay(sound, fadeInMs) · audioStop(fadeOutMs)   (threadsicher: nur in die Queue legen)
        ▼
   Queue (4 Befehle)
        │
        ▼
audio-Task (Priorität 11: über dem Webserver, unter lwIP/WLAN; 4 KB Stack)
   ├─ wartet ohne Ton blockierend auf die Queue (kostet keine Rechenzeit)
   ├─ PLAY: I²S anlegen, DMA mit Stille vorfüllen, Takte starten
   ├─ je 10-ms-Block (240 Proben): Queue prüfen → Klang rechnen (16 Bit) → Verstärkung anwenden (32 Bit) → i2s_channel_write()
   │     i2s_channel_write() blockiert, bis im DMA-Puffer Platz ist — das gibt den Takt vor
   └─ STOP: ausblenden, 100 ms Stille, I²S abbauen, Pins G5–G7 Ausgang LOW (Verstärker stumm)
```

Ein neues PLAY während eines Tons wechselt den Klang ohne Pause (neu einblenden).

## Klänge

Alle Klänge rechnet `audio_synth.cpp` zur Laufzeit, nur mit Ganzzahlen; Zufall per xorshift32 (gleicher Startwert →
gleiche Ausgabe, im Audio-Task je Start `esp_random()`).

| Nr. | Klang | Aufbau |
|---:|---|---|
| 15 | Probeton (Sanfter Ton, nur `/speaker_test`, nicht wählbar) | C5 + Oktave (30 %), Anschlag alle 4 s, Abklingen mit 1 s Zeitkonstante |
| 1 | Wellen | gleichmäßiger Puls wie Brandung: Hauptwelle ≈ 10 s (±10 %, je Welle 75–100 % stark) plus schwächere Nebenwelle ≈ 14 s; braunes Rauschen durch zwei Tiefpässe, die am Kamm heller werden (175 → 850 Hz); im Tal nie unter 40 % (nie still); etwas Gischt nur am Kamm |
| 2 | Regen | gedämpftes rosa Rauschen (Voss-McCartney, 8 Zeilen + weißer Anteil) (zwei Tiefpässe ≈ 600 Hz) plus ≈ 15 weiche Tropfen je Sekunde (30–100 % stark, ≈ 4 ms, höchstens 4 gleichzeitig) |
| 3 | Gewitter | Regen plus Donnergrollen, erstes nach 2–5 s, danach etwa alle 30–60 s (Pause 15–40 s, wenn der vorige auf −37 dB abgeklungen ist): rollendes Rauschen im Band ≈ 180–450 Hz (darunter gibt ein kleiner Lautsprecher fast nichts wieder; mit 140 Hz war der Donner auf der Lampe kaum zu hören), schwillt 0,6–1,8 s an, klingt 2,5–5 s ab, über 250 Hz ≈ 2,5–3 × Regen-Pegel; der Regen wird unter dem Donner bis 40 % leiser, Spitzen über ±22000 weich begrenzt (nie hart abgeschnitten), kein Knall |
| 4 | Handpan | ruhige Melodie in D-Kurd (D3 · A3 B♭3 C4 D4 E4 F4 G4 A4), 60–72 Schläge/min, Phrasen aus 4–8 Tönen meist schrittweise, 2–4 Schläge Pause, manchmal Zweiklang oder Ding; Ton = Grundton + Oktave (0,5 Hz verstimmt gedoppelt → Schweben) + Duodezime, Nachklang 2,8 / 1,8 / 0,9 s; Grundton unter ≈ 400 Hz zurückgenommen und Hochpass ≈ 200 Hz, Anschlag 15 ms weich (kleine Lautsprecher klirren und scheppern bei tiefen reinen Tönen und harten Spitzen); höchstens 6 Töne klingen nach, ein weiterer blendet den leisesten in 10 ms aus (9 Stimmen) — vorher wurde er hart überschrieben, das klirrte bei fast jedem Anschlag auch auf guten Lautsprechern; jedes Mal anders (Zufall) |
| 5 | Wind im Baum | Böen alle 2–7 s (20–100 %, sanft angesteuert): Rosa-Rauschen, in der Böe heller und lauter (nie unter 30 %), dazu raschelnde Blätter (Hochpass-Rauschen mit schnellem Flattern, Stärke ≈ Böe²) |
| 6 | Klangschale | zwei Schalen (A3, E4), alle 12–20 s angeschlagen, meist die tiefe; Grundton doppelt mit 0,8 Hz Abstand (Schweben), dazu 2,76 × und 5,04 × Grundton; Nachklang 14 / 6 / 2,5 s, weicher Einsatz 25 ms |
| 7 | Kalimba | gezupfte Melodie in C-Pentatonik (C5 … E6), 66–75 Schläge/min, Phrasen aus 3–7 Tönen, dann 3–5 Schläge Pause, manchmal Zweiklang; Grundton (1,3 s) + Zinken-Oberton 5,6 × (70 ms) + wenig 3 ×, dazu ≈ 4 ms Zupfgeräusch |
| 8 | Windspiel | fünf Röhren in D-Pentatonik (D5 E5 G5 A5 H5), Teiltöne 1 : 2,76 : 5,40 : 8,93 (frei schwingender Stab), Nachklang 5 / 2,5 / 1,2 / 0,6 s; vom „Wind“ angestoßen: Stärke wechselt alle 8–20 s, Anschläge ≈ 0,06 + 0,6 · Böe² je Sekunde (gemessen 12–17 je Minute), nie schneller als alle 0,8 s |

Klangschale, Kalimba und Windspiel teilen sich eine „Modal“-Stimme (`SynthModal`, 6 Stimmen à 4 Teiltöne mit eigenem
Nachklang): Ist keine frei, blendet die leiseste in 10 ms aus. Pegel so gewählt, dass die Spitzen wie bei der
Handpan bei ≈ 20 000–25 000 liegen (Host-Test `synth_modal_instruments`, nie über 30 000).

Sinus aus einer Tabelle mit 2048 Werten (256 erzeugten bei klaren Tönen hörbare Nebentöne). Die Tabellen füllt
`synthPrepareTables()` schon beim Start in `initAudio()` (69 ms Gleitkomma in Software): Lief das erst beim ersten
Ton, war I²S schon gestartet und der DMA-Vorrat lief leer (7 Unterläufe bei jedem ersten Ton nach dem Booten).
`synthInit()` läuft außerdem vor dem I²S-Start. Tiefpässe und Hüllkurven
im Tonpfad in 32 Bit (64-Bit-Produkte rechnet der ESP32-C3 in Software); Hüllkurven der Handpan alle 8 Proben.
Rechenzeit auf dem Gerät je 10-ms-Block (01.12.2026): Wellen 0,61 ms, Gewitter 0,82 ms, Wind 0,72 ms, Regen 0,73 ms,
Handpan 1,1–1,3 ms; Grenze 2 ms. Der Task loggt einmal pro Minute
`Audio: Block max … us in 60 s, Unterlaeufe …`, dazu jeden Unterlauf sofort (`Audio: Unterlauf (n seit Start)`) und
jede Lücke über 40 ms (`Audio: … ms nicht drangekommen`) — so lässt sich ein Aussetzer einer Ursache zuordnen.

Rauschen, Sanfter Ton (als Klang), die vier Lieder und eigene Stücke sind am 04.12.2026 entfernt worden; die
Klänge wurden dabei neu nummeriert.

**Klänge probehören** (Einstellungen → Töne → Klänge, `svelte-ui/src/components/SoundPreview.svelte`): Liste aller Klänge
1 … `SOUND_COUNT` − 1 mit Knopf „▶ 20 s“. `POST /play_sound {"sound"}` spielt den Klang 20 s und blendet dann wie der
Probeton aus; `{"sound":0}` beendet die Probe (400 bei unbekannter Nummer, 409 bei RDS an). Währenddessen wartet die
Szenen-Steuerung und setzt danach ihren Klang fort.

## Klang je Modus (Szene, Wecker, Gute Nacht)

Jede Szene hat ein 4-Bit-Feld `sound` (im selben Byte wie `animationMode`, die Szene bleibt 5 Byte), dazu
`SystemSettings` je eine eigene Szene `alarmScene` und `goodNightScene` (`LightSet`: Farbe, Animation, Klang;
Einstellungen → Wecker / Schlafen). `audio_control.cpp` bestimmt in jedem
`loop()`-Durchlauf (nach `updateLed()`) Kontext und Klang — Vorrang **Wecker > Gute Nacht > Szene**, jeweils nach dem
Grundzustand (während eines Hinweises oder der Hotspot-Animation zählt der Zustand davor) — und schickt nur bei einer
Änderung Befehle:

| Lage | Befehl |
|---|---|
| Wecker beginnt | `audioPlay(alarmScene.sound, 2000)` — die Lautstärke selbst kommt aus `alarmCurve` (siehe unten) |
| Gute Nacht beginnt | `audioPlay(goodNightScene.sound, 2000)` — Lautstärke aus `goodNightCurve` |
| Szene | `audioPlay(Klang, 2000)` — Lautstärke `volume` |
| kein Klang mehr (Licht aus, Wecker gestoppt, Sleep, Party, Lautsprecher aus) | `audioStop(1500)` — ein kürzeres Stopp übernimmt auch ein laufendes langes Ausblenden |
| anderer Klang / anderer Kontext | `audioStop(500)`, sobald der Task frei ist der neue |
| Ton von außen beendet (Probeton, `audio stop`, OTA) | neu starten |
| Probeton läuft | warten |

Blenden über 2 s verlaufen gleichmäßig in dB (`fadeStartDb`, Tabelle −45 … 0 dB in 0,5-dB-Schritten, darunter Stille),
kürzere linear. Log je Änderung: `Audio: Kontext <alarm|goodnight|scene|none> Klang <nr>` (bei Szenen zusätzlich
`Audio: Szene <nr> Klang <nr>`), beim Start `Audio: <kontext> einblenden <ms> ms`, bei einer Änderung der
Lautstärke um mehr als ≈ 1 dB (oder nach/von still) `Audio: level <q15>`.

## Lautstärke und Blenden

Verstärkung je Probe = **Lautstärke** · **Blende** (beides Q15, 32767 = 1,0):

- **Lautstärke** = Soll-Wert je Lage · Grenze aus `speaker4Ohm`/`speakerPower` (`min(1, sqrt(W / P_max))`,
  P_max = 3,0 W an 4 Ω bzw. 1,6 W an 8 Ω, feste Tabelle in `audio_gain.cpp`). Den Soll-Wert rechnet
  `audio_control.cpp` (`updateLevels`) in jedem `loop()`-Durchlauf nach dem Grundzustand und übergibt ihn mit
  `audioSetLevel(klang, ansage)`; der Audio-Task gleitet bei jeder Änderung über **300 ms** auf den neuen Wert:
  - **Szene** (auch Probeton, Klang-Probe): Stufe `volume` 0–7 = −56 … 0 dB in 8-dB-Schritten (vorher −28 … 0 dB,
    die leiseste Stufe war zu laut).
  - **Ende von Wecker / Gute Nacht** (Zeit um, Stopp, Testlauf abgebrochen): Die Lautstärke bleibt auf dem letzten
    Wert, bis ihr Klang ausgeblendet ist oder der nächste Klang startet — sonst würde der ausblendende Klang auf die
    Szenen-Lautstärke hochgleiten und zum Schluss laut. Danach (z. B. nach dem Aufwachen) gilt wieder `volume`.
  - **Gute Nacht** klingt in den letzten 5 s (`GOOD_NIGHT_END_FADE_MS`) auf Stille aus, auch wenn die Kurve nicht bei
    0 endet: Schläft die Lampe, ist der Ton sicher aus (Deep Sleep wartet ohnehin, bis der Audio-Task fertig ist).
  - **Wecker / Gute Nacht**: Kurve `alarmCurve` bzw. `goodNightCurve` (`LevelCurve`, 2 Byte in `SystemSettings`):
    Anfang, Mitte und Ende als Stufe 0–7 — **0 = still**, 1 … 7 = −56 … 0 dB in gleichen Abständen (≈ 9,3 dB) — und
    die Lage der Mitte `midPos` 0–7 = 1/9 … 8/9 der Dauer (Abstand zum Rand = ein Schritt; ganz am Rand bräuchte es
    Anfang bzw. Ende nicht). Dazwischen gleichmäßig in dB (`curveGainQ15`, mit `float`, einmal je Durchlauf;
    „still“ wird als −90 dB gerechnet, am Ziel genau 0). Nach der Dauer gilt das Ende. Standard: Wecker 2 → 4 (Position 2 ≈ 33 %)
    → 5, Gute Nacht 3 → 2 (Position 3 ≈ 44 %) → still.
  - **Ansagen**: dieselbe Lautstärke mit `voiceBoost` verschoben (Stufe 0–8 = −12 … +12 dB in 3-dB-Schritten,
    4 = gleich laut, Standard +6 dB; höchstens 1,0 vor der Grenze, `voiceGainQ15`) — die Stimmen waren neben den
    Klängen zu leise; zu laute Aufnahmen lassen sich so auch leiser stellen.
- **Blende**: `audioPlay` blendet über `fadeInMs` ein, `audioStop` über `fadeOutMs` aus — **mindestens 10 ms**, damit
  Start und Ende nie knacken.
- Innerhalb eines Blocks wird linear vom Wert am Anfang zum Wert am Ende interpoliert (kein „Zippern“).

Standard: 4 Ω, 1 W, Stufe 4 von 8. 4 Ω ist die strengere Grenze und damit auch an einem 8-Ω-Lautsprecher sicher.

**Testlauf** (Einstellungen → Töne, unter dem Kurven-Diagramm): `POST /test_run {"mode": "alarm" | "goodnight" |
"stop"}` startet Wecker bzw. Gute Nacht sofort mit **1 min** Dauer (`TEST_RUN_MINUTES`; Licht, Klang, Ansagen und
Kurve wie echt, `alarmDurationMin` / `goodNightDurationMin`) oder bricht ab. Am Ende (Zeit um oder Stopp) kehrt
die Lampe in den Zustand von vor dem Lauf zurück (`s_stateBeforeTest` in `lamp_state.cpp`, Licht an bzw. aus wie
vorher). Ein laufender Wecker oder Gute-Nacht-Modus endet dafür (danach: Licht an); ein Knopfdruck während des
Laufs wirkt wie beim echten. `GET /test_run` → `{"mode", "leftMs"}`; die
Oberfläche fragt jede Sekunde nach, solange ein Lauf läuft, und zeigt den Knopf als „Stopp · m:ss“.

## Ansagen (eigene Clips, Paket in der Partition „audio“)

Eigene Sprach- und Klangschnipsel kommen als **ein Paket** in die Flash-Partition `audio` (256 KB, kein Dateisystem).
Vorlage ist ein **Ordner am Rechner** mit Opus-Dateien; die Oberfläche (Einstellungen → Töne → Ansagen) liest ihn ein,
baut das Paket und lädt es komplett hoch. Die Lampe bearbeitet das Paket nie, sie prüft es nur und liest daraus.

| Datei | Aufgabe |
|---|---|
| `lib/lamp_logic/src/speech_ids.h/.cpp` | feste Kennungen (`aufstehen`, `aufstehen2`, `aufstehen3`, `nacht`, `uhrzeit` mit 91 Teilen) in der Reihenfolge der Anzeige — nicht umbenennen; entfernte (z. B. `morgen`, 12.2026) bleiben in alten Paketen gültig, werden aber ignoriert |
| `lib/lamp_logic/src/speech_pack.h/.cpp` | Format lesen und prüfen (Kopf, CRC-32, Einträge, jede Paketfolge), stückweise über eine Lese-Funktion |
| `lib/lamp_logic/src/speech_plan.h/.cpp` | welche Bausteine bei welchem Ereignis (Wecker, Aufstehen, Gute Nacht, Uhrzeit) |
| `src/speech_store.cpp` | Prüfen beim Start, `GET /get_speech`, `POST /upload_speech_pack`, `POST /play_speech`, Variante wählen (`speechSay`) |
| `src/audio.cpp` (Clip-Task) | Bausteine in einen Puffer (≤ 16 KB), Opus dekodieren, 80 ms Pause dazwischen, in einen Stream-Puffer (100 ms); der Audio-Task mischt ihn ein |
| `src/audio_control.cpp` | Ansagen bei Ereignissen auslösen |
| `svelte-ui/src/lib/speechPack.js` | Ogg zerlegen, Dateien zuordnen, Paket bauen (gleiches Format, Tests in `speechPack.test.js`) |
| `svelte-ui/src/components/SpeechAnnouncements.svelte` | Liste mit ▶, Ordner wählen, Vorschau, Größe, Hochladen |

**Ordner** (Groß-/Kleinschreibung egal): `<kennung>.<beliebig>.opus` oder `.ogg` je Variante (z. B. `aufstehen.1.opus`,
`nacht.mama.ogg`); Uhrzeit-Stimme als Unterordner `uhrzeit.<name>/` mit allen 91 Teilen (`es_ist`, `h00`–`h23`,
`m01`–`m59`, `wd1`–`wd7`); `ansagen.txt` wird ignoriert; MP3/M4A/WAV … werden übersprungen („mit dem Skript
umwandeln“, P4.4), es sei denn, die umgewandelte `.opus` liegt daneben. Opus-Pakete höchstens 60 ms.

**Paket** (Little Endian): Kopf 16 Byte `"LLA1"`, `uint16 anzahl`, `uint16 0`, `uint32 gesamtgröße`, `uint32 crc32`
(über alles danach); Verzeichnis `anzahl × 32 Byte` (`char kennung[16]`, `uint32 offset`, `uint32 länge`,
`uint32 dauerMs`, `uint16 lautstärkeQ12`, `uint16 teile`), nach Kennung sortiert, Varianten = gleiche Kennung; Daten
je Eintrag: bei 91 Teilen zuerst 91 × `uint32` Offset, je Teil `uint16 länge` + Opus-Paket …, Ende `0`. Der Opus-
Vorlauf (pre-skip, ≈ 6 ms) wird nicht übersprungen — er ist praktisch Stille.

**Lautstärke je Clip:** Die Oberfläche misst jede Datei (`decodeAudioData`, RMS) und trägt einen Faktor ein, der auf
−20 dBFS angleicht (¼ … 4); die Uhrzeit-Stimme bekommt einen gemeinsamen Wert. Kann der Browser Opus nicht
dekodieren, gilt 1,0 (Hinweis in der Vorschau).

**Hochladen** (`POST /upload_speech_pack`, Body roh, `application/octet-stream`; nur über den Hotspot oder angemeldet,
Origin muss passen): größer als die Partition → **413, bevor etwas gelöscht wird** (das alte Paket bleibt); jeder
4-KB-Sektor wird erst gelöscht, wenn Daten für ihn kommen; mehr Daten als angekündigt → 413; der Kopf wird erst am
Ende geschrieben, nachdem Länge, CRC und das ganze Paket geprüft sind → ein abgebrochener oder kaputter Upload
hinterlässt **kein** gültiges Paket (die Oberfläche lädt danach den Stand neu). Währenddessen ist der Ton aus und die
Szenen-Steuerung wartet. Im RAM liegt nur das aktuelle Stück der HTTP-Verbindung.

**Anhören** (`POST /play_speech {"id","n"}`): Variante n (ab 1); bei `uhrzeit` „Es ist“ + Stunde + Minute (volle
Stunde ohne Minute). 404 ohne diese Variante, 409 ohne gültiges Paket oder bei RDS an.

**Abspielen** (`speechSay` / `audioPlayClips`): je Kennung wird **eine Variante zufällig** gewählt (`esp_random`,
nichts gespeichert); alle Uhrzeit-Teile einer Ansage kommen aus derselben Stimme. Fehlt eine Kennung im Paket, wird
der Baustein übersprungen (Log), der Rest läuft. Der Clip-Task dekodiert in einen Stream-Puffer; der Audio-Task mischt
die Ansage mit der Ansage-Lautstärke (Lautstärke der Lage + `voiceBoost`) · Einblenden des Klangs (ohne Klang oder beim
Gute-Nacht-Gruß, `audioSetLevel(…, voiceFixed)`, nur die Ansage-Lautstärke)
· Faktor des Eintrags in seine Blöcke. Ein **laufender Klang spielt weiter,
um 12 dB abgesenkt** (über 300 ms), und kommt danach zurück. Ohne Klang spielt der Audio-Task Stille als Hintergrund
und hört mit der Ansage auf. `audioStop(ms, false)` (Szenen-Steuerung) lässt eine Ansage zu Ende sprechen,
`audioStop(ms)` (Befehlszeile, Probeton, OTA, Hochladen) bricht sie ab.

**Ereignisse** (`speech_plan.cpp`, ausgelöst in `audio_control.cpp`, auch ohne gewählten Klang; nur mit
eingeschaltetem Lautsprecher und gültigem Paket). Der Wecker beginnt ohne Ansage:

| Ereignis | Bausteine |
|---|---|
| Aufsteh-Stufe 1 bei `getupPct[0]` % der Weckdauer (Standard 25; alle Stufen nur mit `getupEnabled`, Standard an) | `aufstehen`, „Es ist“, Stunde, Minute (Uhrzeit nur mit `getupSayTime`, Standard an) |
| Aufsteh-Stufe 2 bei `getupPct[1]` % (Standard 50) | `aufstehen2`, „Es ist“, Stunde, Minute |
| Aufsteh-Stufe 3 bei `getupPct[2]` % (Standard 75) | `aufstehen3`, „Es ist“, Stunde, Minute |
| Gute Nacht beginnt | `nacht` — Rückmeldung auf das Starten: mit der Lautstärke der Szenen (`volume` + `voiceBoost`), unabhängig von `goodNightCurve` und vom Einblenden des Klangs |

Die Stufen berechnet `speechGetupLevel()` (`speech_plan.cpp`, Host-Test `speech_getup_levels`). Je Stufe wird wie
sonst eine Variante zufällig gewählt; hat eine Stufe 2/3 keine Clips im Paket, spricht die nächstniedrigere
(`speechSay`). Die Zeitpunkte stellt man im Wecker-Diagramm mit den Markern 1–3 am unteren Rand ein (0–100 % in
5-%-Schritten, aufsteigend). Jede Stufe kommt genau bei ihrem Anteil der Weckdauer (dort, wo Marker und Zeitlinie im Diagramm stehen), höchstens aber 5 s vor dem Ende (`SPEECH_GETUP_END_MS`), damit auch 100 %
noch vor dem Ende kommt. Liegen zwei Stufen gleich, kommt nur die höhere. Beispiel Wecker 30 min mit 25/50/75 %:
Stufe 1 nach ≈ 7,5 min, Stufe 2 nach ≈ 15 min, Stufe 3 nach ≈ 22,5 min.

Ist die Uhrzeit unbekannt, fallen die Uhrzeit-Teile weg. Probeton, Hochladen oder eine laufende Ansage: Die Ansage
wartet. Endet der Wecker vorher, entfällt sie.

Gemessen (01.12.2026, Testpaket 68,9 KB, 4 Einträge mit 91-teiliger Uhrzeit): Prüfung beim Start 88 ms; Heap nach
mehreren Ansagen wie vorher; 0 Unterläufe.

### Ansagen vorbereiten (Skript)

`scripts/make_speech_clips.py <ordner>` (Python-Standardbibliothek + ffmpeg) arbeitet im Ansage-Ordner (nicht im Repo):

- wandelt MP3, M4A, WAV, … in `<name>.opus` daneben um (Stille an den Enden weg, Lautheit −16 LUFS, 24 kHz mono,
  12 kbit/s, 20-ms-Pakete); das Original bleibt, die Oberfläche überspringt es dann still;
- spricht mit **Piper** jede Zeile aus `ansagen.txt` (`kennung: Text | Text`, Vorlage `scripts/ansagen.beispiel.txt`) →
  `<kennung>.tts<n>.opus`;
- `--uhrzeit <name>` erzeugt eine Uhrzeit-Stimme `uhrzeit.<name>/` mit allen 91 Teilen („Es ist“, „sieben Uhr“,
  „einundzwanzig“, „heute ist Montag“);
- lässt vorhandene `.opus` in Ruhe (`--neu` erzeugt alles neu) und zeigt am Ende Varianten, Längen und die geschätzte
  Paketgröße (Warnung über 256 KB). Ohne Piper wird nur umgewandelt.

Piper einrichten (einmalig, ≈ 60 MB; Piper läuft nur am Rechner):

```bash
python3 -m venv ~/piper/venv && ~/piper/venv/bin/pip install piper-tts
mkdir -p ~/piper/voices && cd ~/piper/voices
B=https://huggingface.co/rhasspy/piper-voices/resolve/main/de/de_DE/thorsten/medium
for f in de_DE-thorsten-medium.onnx de_DE-thorsten-medium.onnx.json MODEL_CARD; do curl -sSfLO "$B/$f"; done
```

Aufruf: `scripts/make_speech_clips.py <ordner> --uhrzeit thorsten --piper ~/piper/venv/bin/piper --modell
~/piper/voices/de_DE-thorsten-medium.onnx`. Lizenzen: Datensatz der Stimme „Thorsten“ **CC0** (laut `MODEL_CARD`,
geprüft 01.12.2026), Piper selbst GPL-3 (nur Werkzeug am Rechner, nichts davon kommt auf die Lampe).

Gemessen (01.12.2026, piper-tts 1.8.0): Beispieltexte (7 Varianten) + Uhrzeit-Stimme in ≈ 60 s; Uhrzeit-Stimme
63 s Sprache, 115 KB; Paket ≈ 118 KB von 256 KB.

## Klang verzerrt: Ursachen und Messung (08.12.2026)

Die Handpan schepperte auf der Lampe, am Rechner nicht. Gefunden mit einem einzigen Messtest (Ruhe, Startsignal,
1-kHz-Pegeltreppe, Gleitton 60 Hz – 10 kHz, Zweiton 400 + 500 Hz, echte Hang-Aufnahme; als Opus-Testclip abgespielt
und mit dem Handy ≈ 10 cm vor dem Lautsprecher aufgenommen, ausgewertet gegen die Quelldatei):

| Befund | Wert |
|---|---|
| Pegeltreppe 1 kHz (Stufe 5) | 3. Oberwelle −59/−51 dB, dann **sprunghaft −25 dB** ab einer festen Schwelle (≈ −43 dBFS am Verstärker), oben gestaucht |
| Zweiton 400 + 500 Hz | Mischtöne bei 300/600/1300/1400 Hz bis −37 dB |
| Hang-Aufnahme | über 1,6 kHz fast nur noch Verzerrung |
| Versorgung VIN | bricht nicht ein |

Ursache: **sättigende Ferritperlen am Ausgang des (Klon-)Moduls** (bekannt, siehe
[ESP32-audioI2S, Diskussion #1406](https://github.com/schreibfaul1/ESP32-audioI2S/discussions/1406)) — Umbau
Schritt für Schritt in [hardware.md](hardware.md) → „Umbau MAX98357A: Ferritperlen am Ausgang überbrücken“. Danach
klang die Handpan sauber.

Unabhängig davon korrigiert: **24 kHz unterstützt der MAX98357A laut Datenblatt nicht** (nur 8, 16, 32, 44,1, 48,
88,2, 96 kHz). Die Ausgabe läuft deshalb mit 48 kHz; gerechnet wird weiter mit 24 kHz und in `writeBlock` verdoppelt
(`lib/lamp_logic/src/audio_upsample.cpp`: Halbband-Filter, 31 Taps, Durchlass bis 8 kHz < 0,01 dB, Spiegelungen ab
16 kHz −73 dB; Host-Test: Fehler −84 dB bis 4 kHz, −70 dB bei 8 kHz). Ausgabe in 32 Bit je Kanal (Lautstärke ohne
Auflösungsverlust).

Merksatz für die Fehlersuche: **erst die Kette teilen** (echte Aufnahme am Laptop gegen die Lampe), dann mit einem
Messtest Pegel- und Frequenzabhängigkeit messen — nicht am Klang drehen, solange die Ursache nicht feststeht.

## Ausschluss RDS ↔ Lautsprecher

- `/set_option` lehnt `rdsClock` an mit **409** ab, solange der Lautsprecher an ist, und umgekehrt.
- `processWebCommands()` prüft das noch einmal mit dem Stand in `loop()` (zwei Aufträge können sich kreuzen).
- `audioPlay()` und `/speaker_test` lehnen ab, solange RDS an ist (dann gehören G5–G7 dem RDS-Modul).
- Bei eingeschaltetem Lautsprecher fasst die RDS-Initialisierung G5–G7 nicht an.

## Einschalten in der Oberfläche

Einstellungen → **Töne** → **Testen** spielt 3 s den Probeton, auch bei ausgeschaltetem Lautsprecher. Ist er noch aus,
fragt die Oberfläche danach **„Ton gehört?“**: Nur **Ja** schaltet ihn ein, **Nein** zeigt einen Hinweis zur
Verdrahtung. Ausschalten geht immer am Schalter.

## Gemessen (ESP32-C3, Klang 24 kHz/16 Bit, Ausgabe 48 kHz/32 Bit)

| Wert | Messung |
|---|---|
| RAM während eines Tons | ≈ 33 KB (DMA 8 × 480 Frames × 2 × 32 Bit bei 48 kHz + Block-Puffer), danach wieder frei |
| Ausgabe | 48 kHz (der MAX98357A kann keine 24 kHz), 32 Bit je Kanal: die Lautstärke wird erst beim Schreiben verrechnet (16 Bit · Q15 → 31 Bit). Vorher in 16 Bit: Störabstand in leisen Stellen ≈ 45 dB bei Stufe 5, ≈ 10 dB bei der leisesten Stufe → ausklingende Töne klangen körnig (07.12.2026) |
| Stack des Audio-Tasks | 4096 Byte (bei 3072 nur noch 596 frei, seit Handpan und Wind im Klangzustand, 01.12.2026) |
| Rechenzeit | ≈ +3 Prozentpunkte CPU |
| Unterläufe | 0 in 60 s mit Hotspot; mit Wellen und ≈ 35 HTTP-Abfragen/s über den Hotspot: **9 in 12 s bei Priorität 4**, **0 bei Priorität 11** (`test_ton`, 01.12.2026) |
| Heap während eines Tons (Wellen, Hotspot, Dauerabfragen) | frei 111 KB, Minimum 103 KB, größter Block 99 KB |
| Deep Sleep | nicht, solange ein Ton läuft (`isAudioBusy()`); davor Pins LOW mit Hold |

## Befehle und Tests

- Befehlszeile (über den Test-Adapter): `audio`, `audio play 1`, `audio stop` (300 ms ausblenden),
  `audio say nacht uhrzeit` (Bausteine aus dem Paket, `uhrzeit` = jetzige Uhrzeit) — siehe
  [testrig.md](testrig.md#befehlszeile-der-lampe-über-rx).
- Hardware-Test `test_ton`: Felder von `/get_speaker`, Probeton im Log (Start, Ende nach ≤ 5 s), Ausschluss RDS ↔
  Lautsprecher in beide Richtungen (409), Klang je Szene unter Last (Wellen + 12 s Dauerabfragen über den Hotspot →
  keine Unterläufe, Heap im Testausdruck).
- Systemmonitor (Einstellungen → System): Zeile **Ton** mit laufendem Klang und Unterläufen seit dem Start.
