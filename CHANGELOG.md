# Änderungen

## Dezember 2026

- **TSF-Liste:** Router mit unplausiblem Gang (über ±200 ppm, z. B. +649 ppm ≈ 56 s/Tag) werden gelöscht — auch
  schon gespeicherte beim Start —, damit andere Router ihren Platz bekommen. Die Beschreibung in den Einstellungen
  erklärt jetzt, was TSF heißt (Timing Synchronization Function).
- **Anmeldung im Heimnetz ohne Aufblitzen:** Beim Neuladen über das Heimnetz ohne bzw. mit ungültigem Token
  erscheint sofort die Anmeldung; vorher war kurz die Oberfläche zu sehen. Die Oberfläche prüft das Token jetzt
  zuerst und fragt erst danach Daten und Push-Nachrichten ab. Über den Hotspot ändert sich nichts.

- **Systemmonitor zeigt den Speicher mit Balken:** Jede Speicherzeile hat jetzt Zahl und Balken. Unter
  „Arbeitsspeicher“ stehen RAM gesamt, Heap (mit Höchststand seit dem Start), Programmcode IRAM, feste Variablen und
  RTC-RAM; unter „Flash-Speicher“ der ganze Chip und jeder Bereich einzeln — Bootloader, Partitionstabelle,
  Einstellungen, Update-Auswahl, beide Firmware-Plätze, Ansagen, Oberfläche und Absturzbericht. Fast volle Bereiche
  werden orange bzw. rot.

- **Fehler beim Speichern sichtbar:** Aufträge an die Lampe haben jetzt ein Zeitlimit von 10 s (vorher hing eine
  Anfrage bei weggefallenem WLAN je nach Gerät minutenlang ohne Meldung). Klappt das Speichern nicht, erscheint
  „Speichern fehlgeschlagen: …“ und das Feld springt auf den zuletzt geladenen Stand zurück — auch wenn die Lampe
  gerade gar nicht erreichbar ist.

- **Schneller wieder verbunden:** Kommt man zur Seite zurück (Handy war aus, Tab im Hintergrund, WLAN wieder da) oder
  bricht die Verbindung ab, prüft die Oberfläche sofort und fasst bei Bedarf nach 1, 2 und 4 s nach; die
  Push-Verbindung wird gleich mit neu aufgebaut. Danach wieder nur alle 10 s, im Hintergrund gar nicht.
- **Feldhöhen am Handy:** Auswahllisten in Szenen- und Wecker-Zeilen sind wieder so hoch wie die Uhrzeit-Felder (die
  Regel dafür war verloren gegangen); das Farbquadrat der eigenen Farbe ragt nicht mehr über das Feld.

- **Kein lautes Ende mehr:** Endete Wecker oder Gute Nacht (auch beim Abbrechen des Testlaufs), sprang die
  Lautstärke auf die der Szenen, während der Klang noch 1,5 s ausblendete — er wurde zum Schluss laut. Jetzt bleibt
  sie beim Ausblenden auf dem letzten Wert. Gute Nacht klingt außerdem in den letzten 5 s immer auf Stille aus.

- **Wecker und Schlafen ohne Helligkeitssprünge:** Die Helligkeit folgt der Kurve jetzt alle 100 ms in 1/256-Stufen
  statt alle 5 s in ganzen Stufen; zwischen Stufe 6 und 7 wird die hellere Farbe eingeblendet statt umgeschaltet.
  Eine laufende Animation (Atmen, Flamme) beginnt beim erneuten Anwenden derselben Szene nicht mehr von vorn.

- **Testlauf im Diagramm:** Beim Testen von Wecker und Schlafen zeigt eine senkrechte Linie im Diagramm, wo der Lauf
  gerade steht (`GET /test_run` liefert dafür auch `totalMs`). Sie ist auf die nächste Abfrage vorausgerechnet und
  hinkt nicht hinterher. Die Aufsteh-Ansagen kommen jetzt genau dort, wo ihr Marker steht (vorher wurde über die
  Dauer minus 5 s gerechnet — im 1-min-Test kamen sie bis zu 3,75 s zu früh); nur Marker in den letzten 5 s werden
  auf 5 s vor dem Ende vorgezogen.

- **Wecker und Schlafen wie eine Szene:** In Einstellungen → Wecker bzw. Schlafen stellt man jetzt Lichtfarbe
  (auch eigene Farbe), Animation und Klang in einer Zeile wie bei den Szenen ein — unabhängig von der aktiven Szene
  (Standard: Wecker Warmweiß, Schlafen Kerzenlicht, beide statisch, ohne Klang). Neues Häkchen **Aufstehen ansagen**
  (Standard an); aus → keine Aufsteh-Ansagen, ihre Marker verschwinden aus dem Diagramm und „Uhrzeit nach
  Aufstehen-Ansage“ ist gesperrt. Die Einstellungen werden beim Update einmal zurückgesetzt.
- **Szenen:** Die Lücke hinter dem Farbfeld ist weg (der unsichtbare Farbwähler nahm Platz ein).

- **Ansagen zu Beginn:** Der Wecker beginnt ohne Ansage (Uhrzeit und Wochentag entfallen; „Aufstehen“ und die
  Uhrzeit alle 15 min bleiben). Der Gute-Nacht-Gruß ist Rückmeldung auf das Starten und kommt jetzt mit der
  Lautstärke der Szenen — vorher folgte er dem Einblenden des Klangs und war in den ersten Sekunden fast stumm.

- **Vorschau im Diagramm:** Solange man in „Zeitlicher Verlauf“ einen Punkt hält, zeigt die Lampe diese Helligkeit
  bzw. spielt den Klang in dieser Lautstärke; beim Loslassen ist alles wieder wie vorher.

- **Aufstehen-Ansagen im Diagramm, ohne „Guten Morgen“:** Die drei Aufsteh-Stufen stellt man im Wecker-Diagramm als
  Marker 1–3 am unteren Rand ein (nur waagerecht, 0–100 % der Weckdauer, Standard 25/50/75 %); das Feld „Aufstehen
  ansagen nach“ entfällt. Neues Häkchen **Uhrzeit nach Aufstehen-Ansage** (Standard an). Die Ansage `morgen` gibt es nicht mehr — zu Beginn des
  Weckers sagt die Lampe nur Uhrzeit und Wochentag. Alte Pakete mit `morgen` bleiben gültig (der Eintrag wird
  ignoriert und fällt beim nächsten Hochladen weg). Unter Töne → Ansagen stehen die drei Aufsteh-Stufen
  untereinander. Die Dauer-Felder zeigen kein „min“ mehr dahinter, die Diagramme haben die Überschrift „Zeitlicher
  Verlauf“ und unten eine Zeitleiste passend zur Dauer (statt „Anfang“/„Ende“).

- **Helligkeit nach Kurve:** Wecker und Schlafen zeigen Helligkeit (orange) und Lautstärke (blau) in einem Diagramm
  mit Legende (gleicher Aufbau: Anfang, Mitte an 8 Positionen, Ende; Stufe 0 = aus … 7). Standard wie bisher: Wecker 1 → voll
  nach ≈ 2/3 der Dauer, Gute Nacht von voll bis aus. Gute Nacht wird nie heller als die eingestellte Helligkeit. Die
  Abschnitte Wecker und Schlafen stehen jetzt direkt unter „Persönlich“.

- **Neue Einstellungs-Abschnitte Wecker und Schlafen:** Weckdauer, Klang, Lautstärke-Kurve
  und „Testen (1 min)“ stehen jetzt unter Einstellungen → **Wecker**, Gute-Nacht-Dauer, Klang, Kurve und Test unter
  **Schlafen** — je ein eigenes Diagramm. Die Startseite zeigt nur noch Weckzeiten und Szenen. Das Animationstempo
  ist unter **LEDs** einstellbar (vorher gar nicht). Diese Werte liegen jetzt in den Systemeinstellungen. Szenen und
  Weckzeiten werden getrennt gespeichert (`lightConfig`, `alarmConfig` statt `fullConfig`); **beim Update werden
  Einstellungen, Szenen und Weckzeiten einmal auf Standard gesetzt**.

- **Lautstärke-Kurven für Wecker und Gute Nacht:** Einstellungen → Töne zeigt ein Diagramm mit zwei Linien (Wecker,
  Gute Nacht). Je Linie Anfang, Mitte und Ende in 8 Stufen (0 = still); die Mitte lässt sich auch zeitlich an
  8 Positionen verschieben. Klang und Ansagen folgen der Kurve. Bisher: Wecker ab 30 % und nach 1 min voll, Gute Nacht immer bis
  zur Stille. Knöpfe **Wecker testen (1 min)** / **Gute Nacht testen (1 min)** spielen beides sofort verkürzt ab
  (Knopf wird zum Stopp; danach ist die Lampe wieder wie vorher). Die bisherige Lautstärke gilt jetzt nur für die Szenen; neu **Ansagen**
  (−12 … +12 dB gegenüber dem Klang, Standard +6 dB), weil die Stimmen neben den Klängen zu leise waren. **Die Systemeinstellungen werden
  beim Update einmal auf Standard gesetzt** (neue Felder).

- **Hotspot zu, wenn man übers Heimnetz angemeldet ist:** Bedient man die Lampe angemeldet über die Heimnetz-Adresse
  und hängt niemand am Hotspot, geht der Hotspot zu — er wird dann nicht gebraucht. Fällt das Heimnetz weg, geht er
  von selbst wieder an; ein langer Druck öffnet ihn ebenfalls (dann bleibt er offen). Neue Protokoll-Ereignisse
  „Hotspot aus: Bedienung über das Heimnetz“ und „Hotspot wieder an“.

- **Langer Druck bei laufendem WLAN:** Bisher passierte sichtbar nichts, das WLAN wirkte wie „nicht startbar“. Jetzt
  läuft der blaue Komet kurz (2,4 s) als Bestätigung, und die Hotspot-Laufzeit beginnt neu. Drücken oder Drehen
  beendet den Kometen, das WLAN bleibt an.

- **Lampe wurde nach einem Blitz dunkler:** Nach jedem Farb-Blitz (z. B. rot beim Beenden von Gute Nacht) stellte die
  Lampe die Helligkeit 1 Wert zu dunkel wieder her (Stufe 1: 20 → 19) und begann das Atmen von ganz dunkel. Auf
  Stufe 1 ging sie dadurch beim Atmen kurz aus. Jetzt pausiert der Blitz die Animation nur, und die Helligkeit kommt
  immer aus der Stufe.

- **Drei Aufsteh-Stufen:** Neben `aufstehen` gibt es die Ansagen `aufstehen2` und `aufstehen3`. Stufe 1 kommt nach
  „Aufstehen ansagen nach … min“, Stufe 3 in der letzten Weckminute, Stufe 2 genau dazwischen — jeweils mit Uhrzeit.
  Je Stufe wählt die Lampe zufällig eine Variante; fehlt eine Stufe im Paket, kommt die niedrigere.

- **Klänge probehören:** Einstellungen → Töne → **Klänge** listet alle Klänge mit „▶ 20 s“ zum Anhören auf der Lampe;
  danach läuft wieder der Klang der Szene. Der Knopf „Ordner wählen“ bei den Ansagen sieht jetzt aus wie die anderen.

- **Weniger Klänge:** Rauschen, Sanfter Ton, die vier Lieder und das eigene Stück (Editor, `/play_melody`) sind raus.
  Übrig: Wellen, Regen, Gewitter, Handpan, Wind im Baum. Sanfter Ton bleibt nur als Probeton bei „Testen“. Die Klänge
  sind neu nummeriert; **die Lampen-Konfiguration wird beim Update einmal auf Standard gesetzt** (Feld entfernt).

- **Blauer Komet nur nach Knopfdruck:** Er läuft nur nach dem langen Druck und nur, bis sich zum ersten Mal ein Gerät
  verbindet. Verlässt jemand die Oberfläche, bleibt der Hotspot noch 1 min an, die Lampe aber dunkel bzw. normal.

- **Wecker-Klang und Uhrzeit:** Der Weckklang beginnt bei 30 % und ist nach 1 min voll (vorher: von Stille über 70 %
  der Weckdauer). Solange der Wecker läuft, sagt die Lampe alle 15 min die Uhrzeit an. Ansagen sind so laut wie der
  Klang gerade ist.

- **Weckablauf erklärt:** Unter der Wecker-Dauer steht jetzt z. B. „Ab der Weckzeit 21 min lang heller und lauter,
  nach 30 min aus.“ — die Weckzeit ist der Beginn.

- **Gewitter mit hörbarem Donner:** Das Grollen liegt jetzt höher (≈ 180–450 Hz statt 140 Hz), damit der kleine
  Lautsprecher es wiedergibt; erster Donner nach 2–5 s, danach etwa alle 30–60 s.

## November 2026 — Nach der Bereinigung

- **Neue Klänge: Klangschale, Kalimba, Windspiel.** Wählbar wie die anderen Klänge für Szenen, Wecker und Gute
  Nacht. Die Klangschale wird alle 12–20 s angeschlagen und klingt lange schwebend nach, die Kalimba spielt eine
  ruhige gezupfte Melodie, das Windspiel klingt je nach „Wind“ etwa 12–17-mal pro Minute.

- **Behoben: Handpan und Musik schepperten auf der Lampe.** Ursache waren die Ferritperlen am Ausgang des billigen
  MAX98357A-Moduls, die schon bei wenigen Milliwatt sättigen (gemessen mit einem Messtest; Abhilfe: Ferrite
  überbrücken, Anleitung in doc/hardware.md → „Umbau MAX98357A“, Quelle: ESP32-audioI2S, Diskussion #1406 auf GitHub).
  Außerdem: Ausgabe jetzt mit 48 kHz statt 24 kHz (24 kHz unterstützt der Verstärker laut
  Datenblatt nicht) und in 32 Bit; bei der Handpan blendet ein verdrängter Ton kurz aus, statt abzureißen.

- **Skript für Ansagen:** `scripts/make_speech_clips.py <ordner>` wandelt MP3/M4A/WAV … in Opus um und kann mit der
  Sprachausgabe Piper Texte aus `ansagen.txt` und eine ganze Uhrzeit-Stimme erzeugen (Anleitung in doc/audio.md).

- **Melodien:** vier neue Klänge — Wiegenlied (Brahms, Spieluhr), Morgenstimmung (Grieg, Flöte), Kleiner Stern
  (Spieluhr) und Ode an die Freude (Glocke) — wählbar für Szenen, Wecker und Gute Nacht; sie wiederholen sich mit
  kurzer Pause. Dazu **Eigenes Stück:** Einstellungen → Töne → Eigenes Stück als Notentext (z. B. `t=90 i=glocke
  C5/4 E5 G5 [C5 E5 G5]/2`), **Auf der Lampe anhören** spielt es einmal, **Speichern** prüft es (Fehler mit
  Zeichenposition). Vorlage: „Alle meine Entchen“. **Die Lampen-Konfiguration wird beim Update einmal auf Standard
  gesetzt** (neues Feld).

- **Ansagen bei Wecker und Gute Nacht:** Beginnt der Wecker, sagt die Lampe den Gruß (`morgen`), die Uhrzeit und den
  Wochentag an; Gute Nacht beginnt mit `nacht`. Neu auf der Startseite unter dem Wecker-Klang: **„Aufstehen ansagen
  nach … min“** (0 = aus) — dann folgen `aufstehen` und die Uhrzeit. Je Ansage wird eine Variante zufällig gewählt;
  ein laufender Klang wird währenddessen um 12 dB leiser statt auszugehen. Fehlt etwas im Paket, wird es
  übersprungen. **Die Lampen-Konfiguration wird beim Update einmal auf Standard gesetzt** (neues Feld).

- **Leiser einstellbar:** Die 8 Lautstärke-Stufen reichen jetzt von −56 bis 0 dB (8 dB je Stufe, vorher −28 bis 0 dB);
  die leiseste ist 28 dB leiser. Gespeicherte Stufen bleiben, klingen aber ab Stufe 7 abwärts leiser.
- **Handpan scheppert weniger:** Hochpass bei ≈ 200 Hz, weicherer Anschlag (15 ms), niedrigere Spitzen.

- **Ansagen (eigene Clips):** Einstellungen → Töne → **Ansagen**: Ordner mit Opus-Dateien am Rechner wählen
  (`morgen.1.opus`, `nacht.mama.ogg`, Uhrzeit-Stimme `uhrzeit.<name>/`), Vorschau mit Dauer, Größe und Gründen für
  Übersprungenes, Lautstärke je Datei angeglichen, **Hochladen** ersetzt das ganze Paket in der Flash-Partition
  `audio` (256 KB). Auf der Lampe: Liste mit ▶ je Variante, Uhrzeit spricht „Es ist“ + aktuelle Zeit. Abgebrochene
  oder kaputte Uploads hinterlassen nie ein halb gültiges Paket; zu große werden abgelehnt, bevor etwas gelöscht ist.

- **Klang für Wecker und Gute Nacht:** Auf der Startseite lässt sich unter der Weck- bzw. Gute-Nacht-Dauer je ein Klang
  wählen (bei Lautsprecher an). Der Wecker-Klang blendet wie das Licht über 70 % der Weckdauer von leise bis zur
  Lautstärke ein; Gute Nacht beginnt laut und wird über die Dauer bis zur Stille leiser — beides gleichmäßig in dB.
  Vorrang Wecker > Gute Nacht > Szene. **Die Lampen-Konfiguration (Szenen, Wecker, Dauern) wird beim Update einmal
  auf Standard gesetzt** (neues Feld).

- **Behoben: Aussetzer beim ersten Ton nach dem Start.** Die Tabellen der Klangerzeuger (Sinus, Handpan) wurden erst
  beim ersten Ton berechnet (≈ 70–100 ms Gleitkomma ohne FPU), während I²S schon lief → 7 Unterläufe. Jetzt beim
  Start. Neu im Log: jeder Unterlauf und jede Lücke über 40 ms im Audio-Task mit Zeitpunkt.

- **Klänge zum Einschlafen überarbeitet und erweitert:** Wellen mit gleichmäßigem Puls (≈ 10 s), nie ganz still;
  Regen dunkler und sanfter. Neu: **Gewitter** (Regen + fernes Grollen), **Handpan** (ruhige, immer neue Melodie in
  D-Kurd) und **Wind im Baum** (Böen, raschelnde Blätter). Sauberere Töne (Sinustabelle 2048 statt 256 Werte),
  weniger Rechenzeit (Tonpfad in 32 Bit).

- **Lautsprecher, Paket 2 fertig:** Systemmonitor zeigt eine Zeile „Ton“ (Klang, Unterläufe). Behoben: Bei vielen
  gleichzeitigen Abfragen über den Hotspot setzte der Ton kurz aus (9 Aussetzer in 12 s) — der Audio-Task läuft jetzt
  über dem Webserver (Priorität 11 statt 4), gemessen 0 Aussetzer. `test_ton` prüft den Szenen-Klang unter Last.

- **Klang je Szene:** Jede Szene hat jetzt einen Klang (Aus, Sanfter Ton, Rauschen, Wellen, Regen), auswählbar auf der
  Hauptseite, sobald der Lautsprecher an ist. Er spielt, solange die Szene leuchtet, blendet weich ein/aus und
  wechselt mit der Szene; Hinweise und Hotspot unterbrechen ihn nicht. Behoben: Die Oberfläche lud Name, Party-Tage
  und Lautsprecher beim ersten Öffnen nicht.

- **Neue Klänge: Rauschen, Wellen, Regen** (Klang 2–4), in der Firmware berechnet (Ganzzahl, keine Dateien). Vorerst
  über die Befehlszeile (`audio play 2` … `4`); die Zuordnung zu Szenen folgt. Rechenzeit ≤ 0,64 ms je 10-ms-Block,
  0 Unterläufe.

- **Lautsprecher, Paket 1 fertig:** Einschalten mit Probeton und „Ton gehört?“, Lautstärke in 8 Stufen mit Grenze nach
  Lautsprecher, weiche Blenden, Ausschluss RDS ↔ Lautsprecher. Aufbau in [doc/audio.md](doc/audio.md), neuer
  Hardware-Test `test_ton`.

- **Töne: „Ton gehört?“:** Nach „Testen“ fragt die Oberfläche bei ausgeschaltetem Lautsprecher „Ton gehört?“ — nur
  **Ja** schaltet ihn ein, **Nein** zeigt einen Hinweis zur Verdrahtung. Neu: `GET /get_speaker`
  (`on`, `playing`, `sound`, `underruns`).

- **Lautstärke wirkt:** Die 8 Stufen (−28 … 0 dB) und die Grenze aus Ohm und Belastbarkeit regeln jetzt den Ton
  (vorher fest Stufe 4). Eine Änderung gleitet in 300 ms auf den neuen Wert, auch während ein Ton läuft; Töne blenden
  ein und aus (mindestens 10 ms, kein Knacken beim Ein-/Ausschalten), `audio stop` blendet 300 ms aus. Rechnung in
  `lib/lamp_logic/src/audio_gain.cpp` (feste Tabellen, mit Host-Tests).
  Standard ist jetzt **4 Ω** (vorher 8 Ω): die strengere Grenze, sicher auch an einem 8-Ω-Lautsprecher (gilt
  nach Werksreset bzw. für neue Lampen).

- **Befehlszeile: `led <0-7>`** setzt die Helligkeit wie der Drehknopf (0 = aus, dann gehen keine NeoPixel-Daten
  mehr raus), `led` allein nennt die Stufe. Drehknopf und Befehl nutzen dieselbe Funktion `setBrightnessManual()`.

- **Töne: Knopf „Testen“:** Einstellungen → Töne spielt 3 s einen Probeton (Sanfter Ton), auch bei
  ausgeschaltetem Lautsprecher, um die Verdrahtung zu prüfen (`POST /speaker_test`; 409 bei RDS an).

- **Neue Flash-Aufteilung mit 256 KB für Ansagen:** Beide Firmware-Plätze sind 1,75 MB statt 1,875 MB groß, der
  frei gewordene Bereich `audio` nimmt später das Ansage-Paket auf. **Einmalig per USB mit Löschen aufspielen, alle
  Einstellungen werden zurückgesetzt.** OTA-Updates gehen weiter wie bisher. Details:
  [doc/hardware.md](doc/hardware.md) → „Flash-Aufteilung“.

- **Ansagen vorbereitet: Opus-Decoder (Prototyp):** Die Firmware enthält jetzt einen Opus-Decoder (Festkomma,
  `codec-opus`, +107 KB). Er läuft nur während einer Ansage in einem eigenen Task und gibt danach den Speicher
  wieder frei (≈ 45 KB solange). Gemessen: ≈ 11 % CPU, 0 Aussetzer, auch mit Hotspot. Testclip über die
  Befehlszeile `audio opus` (nur wenn mit `scripts/make_opus_test_clip.py` erzeugt).

- **Lautsprecher: I²S-Treiber und Sanfter Ton:** Ein eigener Audio-Task spielt über den MAX98357A einen Gong
  (C5 mit Oberton, Anschlag alle 4 s), vorerst nur über die serielle Befehlszeile (`audio play 1`, `audio stop`,
  `audio`). I²S und Puffer gibt es nur während eines Tons (≈ 10,5 KB, danach frei); kein Deep Sleep, solange er
  spielt; ein OTA-Upload stoppt ihn. Gemessen: 0 Unterläufe in 60 s mit Hotspot, CPU ≈ +3 Prozentpunkte.

- **Neuer Abschnitt „Töne“ (Vorbereitung Lautsprecher):** Einstellungen → Töne mit „Lautsprecher verwenden“
  (MAX98357A an G5–G7), Lautstärke (8 Stufen), 8/4 Ω und Belastbarkeit (0,25–3 W). RDS und Lautsprecher teilen
  sich die Pins und schließen sich aus: Ist das eine an, ist das andere gesperrt (409, Hinweis in der Oberfläche);
  bei eingeschaltetem Lautsprecher fasst RDS die Pins nicht an. Noch ohne Ton. Die Systemeinstellungen werden beim
  Update einmal auf Standard gesetzt (neues Feld).

- **8 KB mehr freier RAM:** Der Webserver-Task (`async_tcp`) bekam von der Bibliothek 16 KB Stack, braucht aber
  gemessen nur ≈ 3,3 KB — jetzt 8 KB. Messwerte und weitere Stellschrauben: [doc/hardware.md](doc/hardware.md) → „RAM“.

- **Browser-Icon:** Die Weboberfläche zeigt im Tab ein Erdmännchen-Piktogramm mit leuchtender Lampe (Vorlage
  `svelte-ui/favicon.svg`, als data:-URL in `index.html`/`index.prod.html` eingebettet — keine Datei auf der Lampe).

- **„Heimnetz mit dem Hotspot verbinden“ ist jetzt Standard:** Nach einem Werksreset (bzw. bei neuer Lampe) ist der
  Heimnetz-Zugang eingeschaltet. Bestehende Einstellungen bleiben, wie sie sind.

- **Kein Blitz beim Einschalten und beim WLAN-Start:** Schaltet ein Druck die Lampe aus dem Sleep ein, blitzt sie
  nicht mehr grün — das Angehen ist Rückmeldung genug. Auch der lange Druck (WLAN) blitzt nicht mehr (der gelbe
  Hinweis wirkte auf den LEDs grün); es läuft gleich der blaue Komet.

- **Webserver-Bibliothek gewechselt, Absturz beim Trennen von Push-Clients behoben:** `mathieucarbou/ESPAsyncWebServer
  3.6.0` griff beim Abmelden eines SSE-Clients auf einen gelöschten Listeneintrag zu und brachte die Lampe zum
  Absturz — oft beim Messlauf über das Heimnetz (die offene Seite verbindet sich bei jedem Mess-Schritt neu).
  Jetzt `esp32async/ESPAsyncWebServer 3.12.1` mit `esp32async/AsyncTCP 3.5.0` (der gepflegte Nachfolger).
  Regressionstest `test_wlan` test_5a (Push-Verbindung 10× auf und zu).

- **Messlauf auch über das Heimnetz, mit Seitensperre:** „Messlauf starten“ geht jetzt auch, wenn die Seite über
  das Heimnetz offen ist; die Lampe ist dort währenddessen (3–5 min) nicht erreichbar und verbindet danach wieder,
  die Seite wartet ohne Fehlermeldung und zeigt dann die Ergebnisse. Während jedes Messlaufs sperrt ein Overlay mit
  Spinner und Schritt („Teste x/y …“) die Einstellungsseite.

- **Abmelden im Heimnetz:** Einstellungen → Persönlich zeigt über das Heimnetz einen Knopf **Abmelden** (nur
  dieses Gerät). Das Passwortfeld der Anmeldung hat einen Augen-Knopf zum Anzeigen des Passworts.

- **Heimnetz mit dem Hotspot: Hotspot bleibt bei jedem Router-Zustand erreichbar:** Nach dem langen Druck sucht
  die Lampe zuerst den Router (zuletzt bekannter Kanal, sonst einmal alle Kanäle), startet den Hotspot gleich auf
  dessen Kanal und meldet sich höchstens 5 s gezielt an (Kanal + Router-Adresse, keine Wiederholungen der
  Bibliothek). Scheitert das (Router aus, Passwort falsch, Verbindung weg), läuft bis zum nächsten langen Druck
  nur der Hotspot, ohne neue Versuche und ohne Kanalwechsel. Vorher versuchte die Lampe es gestaffelt alle 1–10 min
  erneut, jedes Mal mit mehreren Suchen auf allen Kanälen, und die TSF-Erfassung sprang danach über die Kanäle —
  der Hotspot war dabei jeweils Sekunden lang kaum zu finden. Zeitabgleich und TSF-Erfassung warten jetzt bis zum
  Ende der Sitzung; der Zeitabgleich beginnt seine Suche auf dem zuletzt bekannten Router-Kanal. Gemessen: Router
  da → Hotspot 0,4 s, Heimnetz 1,6 s; anderer Kanal → 2,6 s / 3,7 s; falsches Passwort → aufgegeben nach 5,3 s.
  Neue Ereignisse „Heimnetz nicht gefunden, nur Hotspot“ und „Anmeldung am Heimnetz gescheitert, nur Hotspot“.
  Die Hauptseite zeigt über den Hotspot oben den Stand des Heimnetzes (sucht, verbunden mit Link auf die
  Heimnetz-Adresse, oder nicht gefunden / Passwort falsch? / verloren — nur Hotspot); `/get_net_info` liefert dazu
  `sta.home` und `sta.reason`.
  Hardware-Tests: `test_sitzung`, jeder Test mit harter Zeitgrenze (30 s).

- **Szenen: eigene Farbe als Farbquadrat:** Statt des farbigen Rahmens steht bei „Eigene Farbe“ rechts im
  Auswahlfeld ein Quadrat in der gewählten Farbe (ohne Rahmen, gleiche Rundung wie das Feld); ein Klick darauf
  öffnet den Farbwähler. Der Auswahlpfeil bleibt links daneben.

- **Langer Druck bei ausgeschalteter Lampe:** Die Lampe geht sofort beim Drücken an (wie beim kurzen Klick),
  nach 2 s Halten startet zusätzlich das WLAN. Vorher blieb sie bis zum WLAN-Start dunkel; nach dem Aufwecken
  aus dem Deep Sleep startete das Halten gar kein WLAN, weil der Weck-Druck komplett ignoriert wurde.

- **TSF: Gang-Filter (Kalman) statt Messung in 2-h-Abschnitten:** Je Router werden Phase und Gang samt
  Unsicherheit aus allen NTP-Snapshots geschätzt; Ausrutscher (falscher NTP-Wert) werden verworfen, Zählersprünge
  und Gangänderungen erkannt, ein falscher Start-Gang korrigiert sich selbst. Simulation über 15 Szenarien
  (`test/sim/tsf_gang_sim.py`, `doc/plan-gangmessung.md`): bei stabilem Gang nach 30 Tagen ohne NTP 41 ms statt
  526 ms, mit 3 % NTP-Ausrutschern 42 ms statt 44 s. „Ohne NTP noch gültig“ kommt direkt aus der Unsicherheit des
  Filters (`reachS`), die Tabelle zeigt statt der letzten Messungen die Unsicherheit des Gangs. Neues Format
  `tsfData7` (32 Byte je Router), der bisherige Genauigkeitstest entfällt (er ist jetzt die Prüfung jeder Messung).

- **TSF: Router mit Gastnetz bekommen einen Gang:** Haupt- und Gastnetz eines Routers haben oft BSSIDs, die sich
  nur im ersten Byte unterscheiden, und trafen beim Snapshot denselben Eintrag. Der wurde aktualisiert und gleich
  darauf als „Doppel“ gelöscht — der stärkste Router (das eigene Heimnetz) verlor so bei jedem NTP-Abgleich
  Messpunkt und Gang. Der Genauigkeitstest zählte ihn außerdem doppelt. Laufen die Zähler solcher WLANs
  getrennt, bleibt der Eintrag bei dem WLAN, dessen Zähler zu ihm passt.

- **TSF-Genauigkeitstest bei der Gangmessung:** Der Test lief bei jedem Snapshot gegen die zuletzt erneuerten
  Bezüge; zwei Abgleiche kurz hintereinander ersetzten ihn so durch einen über 24 s — die Anzeige sprang auf
  „noch offen“. Jetzt entsteht er nur bei einer Gangmessung (≥ 2 h): Vorhersage mit dem bisherigen Gang gegen
  NTP, nur Router, die schon einen Gang hatten, Median aus mindestens 3. Er bleibt bis zur nächsten Gangmessung.
- **TSF-Gültigkeit ab jetzt:** „Ohne NTP noch gültig“ (vorher „Eignung ohne NTP“) zieht die Zeit seit dem letzten
  Snapshot von der Reichweite ab: 2 Monate Reichweite und 3 Monate ohne NTP → „abgelaufen seit ~4 Wochen“.
- **TSF-Werte überstehen Stromausfall:** Der Genauigkeitstest liegt mit der Router-Liste im Flash, der letzte
  Snapshot wird aus dem neuesten NTP-Bezug abgeleitet — nach dem Deep Sleep stand vorher „noch keiner“ / „noch
  offen“. Sichern und Einspielen über die serielle Befehlszeile (`tsf`, `scripts/lampe-tsf`); der Werksreset nach
  den Hardware-Tests behält die Router.

- **TSF-Eignung realistisch:** Der Genauigkeitstest beim Snapshot rechnet jetzt wie der Fallback (Median der
  Router ohne Ausreißer) statt mit dem schlechtesten Router. Ein einzelner Router mit springendem Zähler
  (gemessen: 16 s nach 6,8 h) drückte die „Eignung ohne NTP“ vorher auf ~6 h. JSON-Feld `checkMaxDevMs` heißt
  jetzt `checkErrMs`, `checkSpanS` ist das mittlere Alter der Bezüge.
- **TSF-Liste behält vermessene Router:** Neue Router verdrängen nur noch Einträge, die beim Snapshot nicht gehört
  wurden, obwohl auf ihrem Kanal gelauscht wurde; ein bekannter Gang zählt mehr als die Laufzeit. Vorher
  verdrängten lang laufende fremde Router frisch vermessene Einträge.

- **WLAN-Optimierung misst auch die Strecke zum Handy:** Ist man beim Start über den Hotspot verbunden, lädt die
  Seite während des Messlaufs Testdaten, und die Lampe misst nach dem HT40-Versuch jeder Sendeleistung 3 s lang
  Durchsatz und Ping zum Handy. Zum Router misst sie nach jedem Verbinden ebenfalls Ping und Verlust. Neue
  Tabelle mit den Gruppen „Router (STA)“ und „Handy (AP, HT40)“ (je Erfolg, Verlust, Ping, beim Handy KB/s);
  die Empfehlung ist hinterlegt und fett und berücksichtigt beide Seiten. Die gesammelten Messwerte werden
  dabei einmal zurückgesetzt (neues Format).
  An-/Abmeldungen am Hotspot stehen mit Grund und Sendeleistung im seriellen Log.

- **Eine Sendeleistung für Hotspot und Heimnetz:** Die Einstellung „Sendeleistung“ (WLAN → Funkwerte, Standard
  17 dBm) gilt jetzt auch für den Hotspot; vorher sendete er fest mit 17 dBm und nur während einer
  Heimnetz-Verbindung mit dem eingestellten Wert. JSON-Feld `staTxPower` heißt jetzt `txPower`.
- **Serielle Befehlszeile** über UART0 (RX/TX) zum Debuggen und für Hardware-Tests: Einstellungen lesen und
  setzen, Hotspot ein/aus, WLAN-Suche, -Test und -Optimierung starten und Ergebnisse holen — auch wenn die
  Weboberfläche nicht erreichbar ist. Vom Rechner aus über den Test-Adapter: `scripts/lampe-cmd`.
  `backup`/`restore` sichern die Einstellungen für Tests. Neue Hardware-Tests `test_heimnetz`: Der Adapter
  spannt ein eigenes Testnetz auf, die Lampe läuft mit dem normalen Image und einer Test-Config.
- **Vollständiger Werksreset über die Befehlszeile** (`factory_reset`): löscht die ganze NVS-Partition und die
  RTC-Daten und startet neu — die Lampe ist danach wie neu. Die Hardware-Tests setzen sie damit einmal am Ende
  des Testlaufs zurück (dazwischen nicht, um den Flash zu schonen) und schreiben nur geänderte Werte zurück.
- **Tests ohne Internet:** Der Test-Adapter (esp-testrig) beantwortet NTP im Testnetz mit der Uhrzeit des PCs;
  die Heimnetz-Tests prüfen damit den NTP-Abgleich (auch eine falsch gehende Uhr), und die Uhr-/Wecker-Tests
  stellen die Uhr vorher selbst, statt übersprungen zu werden. Befehlszeile: `time`.
- **Hotspot bei unerreichbarem Heimnetz:** Nach einem gescheiterten Heimnetz-Versuch schaltet die Lampe die
  Heimnetz-Schnittstelle bis zum nächsten Versuch ganz ab — vorher scheiterten Einwahlen in den Hotspot
  (Handy kam nicht drauf, gemessen 5 von 8; jetzt 12 von 12).
- **Heimnetz-Zugang:** Neuversuche gestaffelt (1, 2, 5, dann alle 10 min) und nie, solange ein Gerät am
  Hotspot hängt — jeder Versuch stört den Hotspot einige Sekunden.
- **WLAN-Test:** Ein unbekanntes Netz meldet wieder „nicht gefunden“ statt „fehlgeschlagen“ (der Grund des
  selbst ausgelösten Trennens überschrieb den eigentlichen).
- **Weboberfläche auch über das Heimnetz:** Solange der Hotspot läuft (langer Druck), ist die Lampe auch
  mit dem Heim-WLAN verbunden und unter ihrer Heimnetz-Adresse erreichbar; geht der Hotspot aus, trennt sie
  auch das Heimnetz. Hat der Hotspot ein Passwort, fragt die Seite im Heimnetz einmal danach und merkt sich
  die Anmeldung (Token, unbegrenzt gültig; neues Hotspot-Passwort = alle abgemeldet). Ohne Hotspot-Passwort
  geht es ohne Anmeldung. Bedienung über das Heimnetz hält den Hotspot wie am Hotspot selbst am Laufen.
  Einstellungen → WLAN zeigt Adresse und Kanal von Hotspot und Heimnetz (sonst die zuletzt bekannten) und
  weist darauf hin, dass beide denselben Kanal nutzen; der Hotspot startet gleich auf dem Kanal des Routers.
  WLAN-Suche, -Test und -Optimierung gehen nur über den Hotspot. Einzuschalten unter WLAN → Hotspot →
  „Heimnetz mit dem Hotspot verbinden“ (**Standard aus**: dann verhält sich die Lampe wie vorher); das Update
  setzt die Systemeinstellungen einmalig zurück (neues Feld).
- **Einstellungen → WLAN → Funkwerte und Verbindung optimieren:** Sendeleistung (2–21 dBm) und Bandbreite fürs
  externe WLAN selbst wählbar. Ein Messlauf probiert alle Kombinationen durch; die Tabelle summiert alle Läufe,
  markiert eine Empfehlung und lässt sich nach einem Standortwechsel löschen. Übernommen wird nichts
  automatisch. Das Update setzt die Systemeinstellungen einmalig zurück (neue Felder).
- **TSF-Uhrzeit:** sucht die Router jetzt auf mehreren Kanälen (Snapshot: alle, Fallback: zuerst die
  Kanäle der gespeicherten Router), solange kein Gerät am Hotspot hängt — vorher lauschte sie nur auf dem
  Hotspot-Kanal, der absichtlich wenig belegt ist, und fand oft zu wenige Router. Mehrere WLANs eines
  Routers zählen einmal; Liste 24 statt 16 Router, neue erst ab −85 dBm; Tabelle zeigt den Kanal. Das
  Update verwirft die gespeicherten TSF-Bezüge einmalig (neuer Aufbau nach dem nächsten NTP-Abgleich).
- **Einstellungen → WLAN:** Checkboxen „Passwort entfernen“ entfallen — leeres Passwortfeld = kein
  Passwort. Neue Icon-Knöpfe: **Lupe** sucht WLANs in der Nähe (Auswahlliste), **gestrichelter Haken** testet die
  Verbindung mit den eingegebenen Daten (erfolgreich / Passwort falsch / Netz nicht gefunden).
- **Einstellungen → Persönlich:** Name der Lampe (Titel der Seite, Standard „Liza“) und bis zu 8
  **Party-Tage** frei wählbar; Standardwerte aus `include/secrets.h` (`SECRET_LAMP_NAME`,
  `SECRET_CELEBRATIONS`). Die Ballons der Weboberfläche folgen derselben Liste.
- **Einstellungen → Debug:** Status-LED, Ereignisprotokoll und serielle Logs einzeln abschaltbar;
  Log-Ausgabe wahlweise über UART (RX/TX-Pins) oder USB. Das Update setzt die Systemeinstellungen
  (inkl. WLAN-Daten) einmalig zurück.
- **Wecker:** bis zu 16, zusätzlich **einmalige Termine** mit Datum (Auswahl „Datum“ in der Zeile); Weckzeit über
  die Sommer-/Winterzeit-Umstellung hinweg korrigiert. Das Update setzt die Lampen-Konfiguration
  einmalig zurück.
- **„Licht-Sets“ heißen jetzt „Szenen“** (englisch „Scenes“).
- **Sprache Deutsch/Englisch** in den Einstellungen; Protokoll-Meldungen der Firmware einheitlich englisch,
  bei Deutsch in der Weboberfläche übersetzt.
- **Hardware-Erkennung:** Quarz und RDS-Modul werden bei jedem Einschalten geprüft; nicht vorhandene
  lassen sich nicht aktivieren.
- **Termine:** Vorschlag jetzt + 1 h, abgelaufene blass und nicht einschaltbar (aber bearbeitbar); aktives Set folgt dem Drehknopf in der UI;
  Zeitquellen mit Datum/Uhrzeit statt „vor X“; „Liza“ statt „Lisa“.
- **Weboberfläche ohne Verbindung:** alle Eingaben gesperrt, bis die Lampe wieder erreichbar ist.
- **Weboberfläche:** Licht-Sets, Wecker und Dauer je einzeilig mit gleich großen Feldern; Lösch-Knöpfe
  quadratisch wie der Einstellungs-Knopf mit kräftigem ✕.
- **Licht-Sets:** bis zu 6 Kombinationen aus Lichtfarbe und Animation, in der Weboberfläche
  verwaltbar; Standard: Neutralweiß statisch, Warmweiß atmend (aktiv), Kerzenlicht als Flamme.
  Das Update setzt die Lampen-Konfiguration (inkl. Wecker) einmalig zurück.
- **Drehknopf:** gedrückt halten + drehen wechselt das Set; Hotspot jetzt nach 2 s Halten (ohne Drehen).
- **Animation „Flamme“:** jedes Pixel flackert unabhängig, Töne aus der gewählten Lichtfarbe abgeleitet
  (dunkler = röter).
- **Lichtfarben:** Warm- und Neutralweiß klar unterscheidbar (weiße LED für warme/kalte Töne
  zurückgenommen), neuer Ton **Kerzenlicht**; Auswahl in der UI von warm nach kalt, auf Deutsch.
- **Helligkeit:** Stufen an das Auge angepasst (geometrisch statt linear); **Stufe 7 = Boost** mit
  zusätzlichen Farb-Chips für deutlich mehr Licht.
- **Hotspot nur per langem Tastendruck:** Beim Start verbindet sich die Lampe nur mit dem Heimnetz.
- **Status-LED:** langsam = WLAN aus, 1× Heimnetz, 2× Hotspot, 3× beides.
- **Hotspot schaltet nach 10 min ohne Bedienung ab**, auch wenn ein Gerät verbunden bleibt.
- **Hotspot-Animation:** blauer Komet, solange der Hotspot auf ein Gerät wartet; Vorrang vor dem
  Wecker; Drücken/Drehen bricht den Hotspot ab.
- **LED-Anzahl** in der Weboberfläche einstellbar (1–16, Standard 4), gespeichert in `SystemSettings`.
  Dieses Update setzt die Systemeinstellungen einmalig zurück (Strukturgröße geändert).
- **Ereignisprotokoll** lieferte ungültiges JSON (ArduinoJson 7 leert den Ziel-String) — behoben.
- **`main.cpp` aufgeräumt** (373 → 121 Zeilen, Auftragsablage in `web_commands.cpp`); Zeitzone und
  gespeicherte Uhrzeit werden jetzt vor den Weckern gesetzt.

## November 2026 — Bereinigung (Branch `cleanup2026`)

Kompletter Durchgang durch Firmware, Weboberfläche und Doku; am Gerät getestet.

### Fehler behoben
- NTP-Status flackerte (`sntp_get_sync_status()` setzt sich nach dem Lesen zurück) → Status im Sync-Callback.
- Web-Handler liefen mit Seiteneffekten im `async_tcp`-Task → Auftragsablage, Ausführung in `loop()`.
- Ungültige Hotspot-SSID/-Passwörter konnten das Gerät aussperren → Prüfung in Firmware und UI.
- UI überschrieb die Helligkeit; Config-Änderungen stoppten laufende Wecker.
- Drehen beendete Gute Nacht nicht; Drehen im Sleep ließ LEDs im Deep Sleep leuchten.
- Systemwarnungen schalteten eine ausgeschaltete Lampe ein; Hinweise hoben Sleep auf.
- Wecker konnten bei verspätetem Aufwachen verpasst werden (jetzt 10-min-Fenster, realistischer Drift).
- Taster-Wakeup aus dem Deep Sleep (Pullup statt Pulldown) und verlorene Config vor dem Schlaf.
- RDS-Uhrzeit war um den Zeitzonen-Offset falsch; jetzt mit Blockfehler- und Plausibilitätsprüfung.
- Drehknopf verschluckte Rastungen (Bibliotheks-Beschleunigung, Rundung) → rastungsgenaue Auswertung.
- Licht beim Aufwecken kam erst nach ca. 3,4 s → nach ca. 60 ms.

### Sicherheit
- POSTs nur als JSON, Origin-Prüfung, Body-Limit 4 KB; Passwörter nicht mehr im Log.
- OTA-Upload entfernt; Hotspot-Passwort standardmäßig gesetzt (`include/secrets.h`).

### Struktur
- Pins zentral in `include/pins.h`, Zugangsdaten in `include/secrets.h`, Ports in `platformio_override.ini`.
- Schalter-Endpunkte zu `POST /set_option` zusammengelegt.
- Tote Dateien und Funktionen entfernt, Bibliotheksversionen gepinnt, Log ruhiger.
- Doku neu gegliedert (siehe README).

### Offen
- Einstellungen bei Firmware-Updates mit geänderter Strukturgröße erhalten (siehe TODO in der README).
