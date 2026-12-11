# Bedienung

_Stand: November 2026_

Die Lampe hat zwei Bedienelemente: den **Drehknopf** (KY-040, drehen und drücken) und die
**Boot-Taste** auf dem ESP32-Board. Alles Weitere läuft über die Weboberfläche
(Hotspot `Lampe-XXXX` bzw. eigener Name aus `secrets.h`, siehe [README](../README.md)).

---

## Drehknopf drehen

| Richtung | Wirkung |
|---|---|
| Rechts | Helligkeit eine Stufe heller (0–7) |
| Links | Helligkeit eine Stufe dunkler; Stufe 0 = aus |

- Die Stufen sind an das Auge angepasst (jede etwa 1,5-mal heller als die vorige); Stufe 1 eignet
  sich als Nachtlicht.
- **Stufe 7 = Boost:** Zusätzlich zur weißen LED schalten Farb-Chips dazu, deutlich heller, der Ton
  verschiebt sich etwas. Gilt für Kerzenlicht, Warm-, Neutral- und Kaltweiß (nicht für eigene Farben).
- Jede Rastung ist genau eine Stufe. Die Helligkeit wird nach 5 s ohne weitere Änderung gespeichert
  (schont den Flash; vor dem Deep Sleep wird sofort gespeichert).
- Drehen heißt „Lampe benutzen“: Aus **Gute Nacht**, **Sleep** und einer **Systemwarnung** wechselt
  die Lampe in den Normalbetrieb. Ein laufender **Wecker** und kurze Hinweise bleiben unverändert.
- Die Weboberfläche ändert die Helligkeit nie, der Drehknopf ist dafür allein zuständig.

## Drehknopf gedrückt halten und drehen

- Wechselt das **Szene** (nächstes/vorheriges, rundum), die Helligkeit bleibt.
- Ist die Lampe aus (Sleep oder Helligkeit 0), geht sie auf Stufe 1 an. Gute Nacht, Sleep und
  Systemwarnung wechseln in den Normalbetrieb; ein laufender Wecker behält seine eigene Szene.
- Wurde gedreht, löst das Loslassen weder einen kurzen Druck noch den Hotspot aus.

## Drehknopf kurz drücken (höchstens 0,5 s, ohne Drehen)

Länger gehalten, aber vor 2 s losgelassen, löst keine Aktion aus.

Die Wirkung hängt vom aktuellen Zustand ab (Details: [zustaende.md](zustaende.md)):

| Zustand | Wirkung | Rückmeldung |
|---|---|---|
| Kurzer Hinweis aktiv | Hinweis beenden, vorheriger Zustand | — |
| Sleep (Lampe aus) | Lampe einschalten (schon beim Drücken) | keiner — die Lampe geht an |
| Wecker läuft | Wecker stoppen | roter Blitz |
| Gute Nacht läuft | Gute Nacht beenden | roter Blitz |
| Feier-Modus läuft | Feier-Modus beenden (für heute) | roter Blitz |
| Normalbetrieb | **Gute-Nacht-Modus starten** | grüner Blitz |

Ist die Lampe aus (Sleep, auch im Deep Sleep), geht sie schon beim **Drücken** an, nicht erst beim Loslassen.
Hält man weiter, startet nach 2 s zusätzlich das WLAN (siehe unten) — die Lampe bleibt dabei an.

## Drehknopf lang drücken (2 s halten, ohne Drehen)

- Hotspot einschalten (Weboberfläche erreichbar); er startet noch während des Haltens nach 2 s.
  War die Lampe aus, ist sie da schon an (sie geht beim Drücken an, auch beim Aufwecken aus dem Deep Sleep).
  Das ist der **einzige** Weg zum Hotspot — beim
  Start verbindet sich die Lampe nur mit dem Heim-WLAN.
- Mit eingetragenem Heim-WLAN und eingeschaltetem **Heimnetz mit dem Hotspot verbinden** (Standard: an)
  verbindet sich die Lampe gleichzeitig mit dem Heimnetz und bleibt es, solange
  der Hotspot läuft: Die Weboberfläche ist dann auch unter ihrer Heimnetz-Adresse erreichbar (steht unter
  **Einstellungen → WLAN → Externes WLAN**). Hat der Hotspot ein Passwort, fragt die Seite im Heimnetz einmal
  danach; das Gerät bleibt danach angemeldet, bis das Hotspot-Passwort geändert wird. Hotspot und Heimnetz
  senden dabei auf demselben Kanal (dem des Routers). Geht der Hotspot aus, trennt die Lampe auch das
  Heimnetz.
  - Ablauf: Die Lampe sucht zuerst den Router (auf dem zuletzt bekannten Kanal, sonst einmal auf allen Kanälen,
    zusammen höchstens etwa 2,5 s), startet dann den Hotspot auf dessen Kanal und meldet sich höchstens 5 s lang
    an. Gemessen: Router da → Hotspot nach 0,4 s, Heimnetz nach 1,6 s; Router auf anderem Kanal → 2,6 s bzw. 3,7 s.
  - Klappt das nicht (Router aus oder außer Reichweite, Passwort falsch, Verbindung bricht später ab), läuft bis
    zum **nächsten langen Druck** nur der Hotspot. Die Lampe versucht es in der Zwischenzeit nicht erneut und
    wechselt den Kanal des Hotspots nicht — er bleibt so ungestört erreichbar.
  - Den Kanal des Routers lernt die Lampe bei jeder Verbindung neu (auch beim automatischen Zeitabgleich).
  - Wird die Einstellung bei laufendem Hotspot eingeschaltet oder werden die Heimnetz-Daten gespeichert, verbindet
    die Lampe sofort — aber nur, wenn der Router auf dem Kanal des Hotspots sendet; sonst beim nächsten langen Druck.
  - Solange der Hotspot läuft, wartet der automatische Zeitabgleich ohne Heimnetz-Verbindung bis danach.
  - **Anzeige in der Weboberfläche:** Über den Hotspot geöffnet zeigt die Hauptseite oben, wie es um das Heimnetz
    steht: „Heimnetz wird gesucht …“ bzw. „Verbindung wird aufgebaut …“ (grau), „Heimnetz verbunden – die Lampe ist
    auch erreichbar unter 192.168.…“ mit Link (grün) oder „Heimnetz nicht gefunden / Anmeldung gescheitert
    (Passwort falsch?) / Verbindung verloren – nur Hotspot“ mit dem Hinweis auf den nächsten langen Druck
    (orange). Die Seite fragt das während der Suche alle 1,5 s ab, danach alle 10 s (`/get_net_info`, `sta.home`).
- Ohne Blitz läuft gleich ein **blauer Komet** über die Pixel, bis sich ein
  Gerät verbindet (am Hotspot oder über das Heimnetz). Dann kehrt die Lampe in ihren vorherigen Zustand
  zurück (aus bleibt aus). Der Komet kommt nur nach dem Knopfdruck und nur, bis sich zum ersten Mal jemand
  verbunden hat: Geht das Gerät wieder, bleibt der Hotspot noch 1 min an, die Lampe bleibt dabei aber normal.
  Startet der Hotspot anders (nach einem Update, über die Befehlszeile, nach geändertem Hotspot-Namen), gibt es
  keinen Kometen.
- **WLAN läuft schon:** Ein langer Druck zeigt dann den Kometen kurz (2,4 s, zwei Durchläufe) als Bestätigung und
  startet Hotspot-Laufzeit und „1 min ohne Gerät“ neu. War der Hotspot zu, geht er wieder auf.
- **Hotspot zu bei Bedienung über das Heimnetz:** Ist man über das Heimnetz angemeldet und hängt kein Gerät am
  Hotspot, schließt die Lampe den Hotspot; die Weboberfläche bleibt unter der Heimnetz-Adresse erreichbar. Fällt
  das Heimnetz weg, geht der Hotspot von selbst wieder an. Drücken oder Drehen beendet ihn vorzeitig, das WLAN
  bleibt dabei an.
- Die Animation hat Vorrang vor einem Wecker; der läuft im Hintergrund weiter.
- **Abbrechen:** Kurzer Druck während der Animation schaltet Hotspot (samt Heimnetz) und Animation aus,
  sonst nichts. Drehen bricht ebenfalls ab und ändert zusätzlich die Helligkeit. Ein gerade laufender
  Zeitabgleich darf noch fertig werden.

## Szenen (Hauptseite der Weboberfläche)

Eine Szene ist eine Kombination aus Lichtfarbe, Animation und **Klang**. Es gibt bis zu **6 Szenen**; eine ist aktiv
(in der Weboberfläche auswählen oder am Drehknopf: gedrückt halten + drehen). Szenen lassen sich
hinzufügen, ändern und löschen (mindestens eine bleibt).

**Klang je Szene** (nur sichtbar, wenn unter Einstellungen → Töne der Lautsprecher an ist): Aus,
Wellen, Regen, Gewitter, Handpan oder Wind im Baum — ruhige Klänge zum Einschlafen, die sich laufend leicht verändern (nichts wiederholt sich). Der Klang spielt, solange die Szene im Normalbetrieb leuchtet (auch bei
Systemwarnung); er blendet über 2 s ein und beim Ausschalten über 1,5 s aus. Wechselt die Szene auf einen anderen
Klang, blendet der alte kurz aus (0,5 s), dann der neue ein. Hinweise und die Hotspot-Animation unterbrechen ihn
nicht; im Feier-Modus gibt es keinen Klang. Wecker und Gute Nacht haben eine eigene Szene mit Farbe, Animation und Klang (Einstellungen → Wecker bzw. Schlafen). Auf schmalen Bildschirmen steht die
Klang-Auswahl in einer zweiten Zeile unter Farbe und Animation. Standard: alle Szenen ohne Klang.

| Standard-Szene | Lichtfarbe | Animation |
|---|---|---|
| 1 | Neutralweiß | Statisch |
| 2 (aktiv) | Warmweiß | Atmen |
| 3 | Kerzenlicht | Flamme |

| Lichtfarbe | Ton |
|---|---|
| Kerzenlicht | ca. 2200 K, fast nur Rot/Bernstein |
| Warmweiß | ca. 2700 K |
| Neutralweiß | ca. 4000 K, nur die weiße LED |
| Kaltweiß | ca. 6000 K |
| Eigene Farbe | frei wählbar: Eintrag „Eigene Farbe“ anklicken öffnet den Farbwähler; der Rand zeigt die Farbe (ohne Boost auf Stufe 7) |

| Animation | Wirkung |
|---|---|
| Statisch | gleichmäßiges Licht |
| Atmen | langsames Auf- und Abschwellen |
| Flamme | jedes Pixel flackert unabhängig; dunkle Phasen werden röter (Glut). Die Farbe kommt aus der Lichtfarbe — Kerzenlicht = Kerze, Blau = Gasflamme |

## Wecker (Hauptseite der Weboberfläche)

Bis zu **16 Wecker**, je Zeile: Ein/Aus, Wochentag bzw. Datum, Uhrzeit, Löschen.

- **Wecker hinzufügen:** neuer wöchentlicher Wecker (Montag 7:00); beim Maximum ausgegraut.
- **Einmaliger Termin:** in der Wochentag-Auswahl den letzten Eintrag **„Datum“** wählen. Statt des
  Wochentags erscheint ein Datumsfeld, vorbelegt mit dem heutigen Datum der Lampe (ohne gültige
  Uhrzeit: 1.1.2026). Zurück zu einem Wochentag geht es danach nicht mehr.
- Ein Termin feuert nur an diesem Tag. Liegt er in der Vergangenheit, wird er blass angezeigt und
  lässt sich nicht einschalten; Datum und Uhrzeit bleiben bearbeitbar (in die Zukunft verschoben →
  wieder einschaltbar). Neuer Termin: Vorschlag Lampenuhr + 1 Stunde.

## Einstellungen in der Weboberfläche

**Sprache:** Unter **Einstellungen → Persönlich → Sprache / Language** zwischen Deutsch und Englisch wählen.
Die Wahl wird im Browser gespeichert (pro Gerät/Browser). Das Ereignisprotokoll speichert die Firmware
als Typnummern; die Weboberfläche zeigt sie in der gewählten Sprache (`ev.<nr>` in
`svelte-ui/src/lib/i18n/de.js` bzw. `en.js`).

Die Weboberfläche prüft alle 10 s die Verbindung zur Lampe (`/ping`). Ist sie nicht erreichbar, erscheint
„Verbindung zur Lampe verloren“ und **alle Felder und Knöpfe sind gesperrt** (nur ⚙ und „Zurück“ bleiben
bedienbar); kommt die Verbindung zurück, wird die Konfiguration neu geladen.

Bereiche der Einstellungen:

| Bereich | Inhalt |
|---|---|
| Persönlich | Sprache, Name der Lampe, Party-Tage; über das Heimnetz geöffnet zusätzlich **Abmelden** (nur dieses Gerät; danach fragt die Seite wieder nach dem Hotspot-Passwort) |
| WLAN | Hotspot (inkl. Laufzeit), externes WLAN, Fallback; **Funkwerte und Verbindung optimieren** (Auswahlfelder **Sendeleistung** 2–21 dBm für beide, **Bandbreite Hotspot** (Handy ↔ Lampe) und **Bandbreite Heimnetz** (Lampe ↔ Router) je Standard/HT20/HT40, darunter jeweils die genutzte Bandbreite, gemeinsamer Speichern-Haken; gilt sofort, eine neue Bandbreite startet Hotspot bzw. Heimnetz kurz neu; **Messlauf starten**, darunter der Kanal des laufenden bzw. letzten Laufs: jede Kombination einmal, 2–5 min; Tabelle summiert alle Läufe mit Erfolg, Zeit bis zur IP bzw. Fehlergrund, Signal, „Empfehlung“ fett und „gespeichert“; **Tabelle löschen** nach einem Standortwechsel. Übernommen wird nichts automatisch) |
| Synchronisation | Oben die Zeile „Uhrzeit von … (NTP, RDS, TSF oder Gerät), gestellt …, Abweichung …“. Danach je Quelle eine Rubrik: **NTP (Internet)** — NTP-Server (bis zu 3 Rechnernamen oder IPs, durch Komma getrennt, z. B. `fritz.box, de.pool.ntp.org`; genutzt wird der erste erreichbare, kein fester Rückfall; Standard `pool.ntp.org`), Intervalle **Nach Erfolg alle** (bis zum nächsten Abgleich) und **Nach Fehlschlag alle** (bis zum Wiederholversuch), **Wiederholungen je WLAN** (0–10, Standard 3: so oft verbindet sich die Lampe innerhalb eines Abgleichs erneut mit Heimnetz bzw. Ersatz-WLAN; insgesamt höchstens 1 min), Zeile „Letzter Erfolg … · nächster Versuch in …“ und Knopf **Synchronisieren von NTP** (nur mit gespeichertem Heimnetz; Meldung „per NTP gestellt“, „NTP nicht erreichbar – per TSF gestellt“ oder Fehlschlag). **TSF-Zeitfallback**: oben alle aktuellen Werte, je eine Zeile „Begriff: Wert“ — gespeicherte APs, letzter Snapshot, **Ohne NTP noch gültig** (z. B. „Ohne NTP noch gültig: ~2 Monate“: wie lange TSF ab jetzt noch reicht, bis die Uhr um 15 s danebenliegen kann (95 %), aus der Unsicherheit des Gang-Filters je Router (Median) — abzüglich der Zeit seit dem letzten Snapshot; ist sie aufgebraucht: „abgelaufen seit …“) und letzte Berechnung; darunter die aufklappbare Tabelle **Gespeicherte Router** (je Router eine Zeile, mehrere WLANs eines Routers zählen einmal: zuletzt gehörter Kanal, Bezug NTP oder abgeleitete Stufe, Laufzeit des Routers beim Bezug, Gang in ppm und umgerechnet in ms pro Tag, Unsicherheit des Gangs; ppm = Millionstel, 1 ppm ≈ 86 ms pro Tag) mit kurzer, fester Erklärung zu Bezug, Gang und Messungen (je eine Zeile). **RDS-Zeitfallback** mit Status, Intervall **Neuer Abgleich alle** (nach einem Erfolg, 60–1440 min; nach „kein Sender“ fest 1 h) und Knopf **Synchronisieren von RDS** (nur mit erkanntem Modul und eingeschaltetem Schalter; sofortiger Suchlauf, bis einige Minuten; Meldung „per RDS gestellt“ oder „kein Sender gefunden“). **Externer 32-kHz-Quarz** (Knopf **Quarz suchen** nach dem Anlöten, erst dann einschaltbar; Umschalten mit Neustart; fehlt ein eingeschalteter Quarz beim Einschalten, läuft die Lampe auf dem RC-Oszillator weiter). Zum Schluss **Synchronisieren vom Gerät** — schickt die Uhrzeit des Handys/Rechners (`POST /set_time`) und meldet, wie weit die Lampe vorher vor- oder nachging. Ausgegraute Knöpfe nennen darunter den Grund. Unter jeder Feldbezeichnung steht der Standardwert („Standard: 300 min“) — ebenso bei Hotspot-Laufzeit, LED-Anzahl, Animationstempo und den Dauern von Wecker und Schlafen; die Werte liefert die Firmware (`limits.defaults`) |
| LEDs | **Anzahl der LEDs** (1–16, Standard 4), **Animationstempo** (10–65535 ms je Durchlauf von Atmen und Flamme, kleiner = schneller, Standard 200 ms), LED-Warnungen, Status-LED auf der Platine |
| Wecker | Abschnitt direkt unter „Persönlich“. **Weckdauer** in Minuten (1–1440, Standard 30); darunter eine Zeile wie bei den Szenen: **Lichtfarbe** (bei „Eigene Farbe“ mit Farbquadrat), **Animation** und — mit Lautsprecher — **Klang** (Standard Warmweiß, statisch, ohne Klang); bei eingeschaltetem Lautsprecher **Aufstehen ansagen** (Häkchen, Standard an; aus: keine Aufsteh-Ansagen, die Marker verschwinden aus dem Diagramm und das nächste Häkchen ist gesperrt) und **Uhrzeit nach Aufstehen-Ansage** (Häkchen, Standard an: nach jeder Aufsteh-Stufe „Es ist …“); darunter unter **Zeitlicher Verlauf** ein Diagramm mit Zeitleiste (direkt unter der Null-Linie: Minuten ohne Einheit bzw. ab 2 h Stunden, Abstände passend zur Dauer; die Aufsteh-Marker dürfen sie überdecken) und Legende für **Helligkeit** (orange Linie, Stufe 0 = aus … 7, dazwischen linear; Standard 1 → 7 bei 6/9 → 7) und — mit Lautsprecher — **Lautstärke** (blaue Linie) sowie die **Aufstehen-Ansagen** als Marker 1–3 am unteren Rand (nur waagerecht ziehbar, 0–100 % der Weckdauer in 5-%-Schritten, auch ganz an den Rändern; ein Marker kommt nicht an seinem Nachbarn vorbei; Standard 25/50/75 %). Solange man einen Punkt hält, zeigt die Lampe live diese Helligkeit bzw. spielt den Klang des Abschnitts (ohne Klang den Probeton) in dieser Lautstärke; beim Loslassen ist alles wieder wie vorher. Bedienung der Linien: Anfang und Ende nur hoch/runter ziehen, die Mitte auch in der Zeit an 8 Positionen, 1/9 … 8/9 der Dauer, nie ganz am Rand; Stufen 0 = still … 7; gespeichert beim Loslassen; auch mit Tastatur: Punkt anwählen, ↑/↓ Stufe, ←/→ Mitte eine Position). Knopf **Testen (1 min)** startet den Wecker sofort mit 1 min Dauer, während des Laufs wird er zu „Stopp · Restzeit“, und eine senkrechte Linie im Diagramm zeigt, wo der Lauf gerade steht; danach ist die Lampe wieder wie vorher (an oder aus) |
| Schlafen | Abschnitt unter „Wecker“. **Gute-Nacht-Dauer** in Minuten (1–1440, Standard 30); darunter eine Zeile wie bei den Szenen: **Lichtfarbe**, **Animation** und — mit Lautsprecher — **Klang** (Standard Kerzenlicht, statisch, ohne Klang); darunter dasselbe Diagramm (**Zeitlicher Verlauf**) mit **Helligkeit** (orange, Standard 7 → 4 bei 4/9 → aus; nie heller als die eingestellte Helligkeit: ist die Lampe beim Start dunkler als die Kurve, gilt die eingestellte) und — mit Lautsprecher — **Lautstärke** (blau), Bedienung wie beim Wecker; Knopf **Testen (1 min)** wie beim Wecker |
| Töne | **Lautsprecher verwenden** (MAX98357A an G5–G7; nur bei ausgeschaltetem RDS, sonst ausgegraut mit Hinweis — umgekehrt ist RDS bei eingeschaltetem Lautsprecher gesperrt), **Lautstärke Szenen** (Regler, 8 Stufen, Standard 4, gespeichert beim Loslassen), **Ansagen** (−12 … +12 dB in 3-dB-Stufen gegenüber dem Klang, Mitte = gleich laut, Standard +6 dB; die blaue Linie geht von der Mitte bis zum Regler, bei „Lautstärke Szenen“ von links), **Lautsprecher** 8 Ω / 4 Ω und **Belastbarkeit** 0,25–3 W (Standard 4 Ω, 1 W — bei unbekanntem Lautsprecher 4 Ω lassen, das ist die strengere Grenze; begrenzen die Lautstärke). Alles wirkt sofort, ohne Neustart. Der Lautsprecher lässt sich direkt am Schalter ein- und ausschalten (einschalten nur bei ausgeschaltetem RDS); zum Prüfen dienen die Klänge darunter. Lautstärke Szenen (−56 … 0 dB in 8-dB-Stufen) und die Grenze aus Ohm/Belastbarkeit wirken sofort, auch während ein Ton läuft ([plan-lautsprecher.md](plan-lautsprecher.md)) Darunter **Ansagen** (nur bei eingeschaltetem Lautsprecher): Liste der Ansagen auf der Lampe mit ▶ zum Anhören je Variante und belegtem Platz; **Ordner wählen** (am Rechner) liest einen Ordner mit Opus-Dateien ein (`morgen.1.opus`, `nacht.mama.ogg`, Unterordner `uhrzeit.<name>/` mit 91 Teilen), zeigt eine Vorschau mit Dauer und Größe und was übersprungen wurde (mit Grund); **Hochladen** ersetzt alle Ansagen. Zu große Pakete lassen sich nicht hochladen (Hinweis, wie viel zu viel ist, und die größten Einträge) |
| System | Deep Sleep, Ereignisprotokoll, serielle Logs (siehe unten), Werksreset |
| Systemmonitor | Verlauf und Kennzahlen (siehe unten) |
| Ereignisprotokoll | letzte 200 Ereignisse mit Alter („vor 5 min“, Tooltip: Uhrzeit), minutengenau; übersteht Neustart und Deep Sleep, nicht Stromausfall oder Firmware-Update |

**Speichern ohne Knopf:** Zahlen- und Textfelder (Name, Party-Tage, Hotspot-Laufzeit, Sync-Intervalle,
LED-Anzahl, Animationstempo, Dauern von Wecker und Schlafen) werden gespeichert, sobald man das Feld verlässt.
**Klappt das Speichern nicht** (Lampe nicht erreichbar, keine Antwort binnen 10 s, Wert abgelehnt), erscheint
„Speichern fehlgeschlagen: …“, und das Feld springt auf den zuletzt von der Lampe geladenen Stand zurück — es bleibt
kein Wert stehen, der nur so aussieht, als wäre er gespeichert. Ausnahme: Persönliches und WLAN haben eigene
Speichern-Knöpfe; dort bleibt die Eingabe stehen und als ungespeichert markiert, damit man es erneut versuchen kann.

**Weckzeit = Beginn:** Der Wecker beginnt zur Weckzeit; Licht und Klang folgen ihren Kurven über die Weckdauer,
danach geht die Lampe aus.

**Szene für Gute Nacht und Wecker** (Einstellungen → Schlafen bzw. Wecker; Farbe und Animation unabhängig von der
aktiven Szene, Klang nur bei eingeschaltetem Lautsprecher, Standard: Aus): Der **Wecker**-Klang folgt der Wecker-Kurve; ein Druck
beendet ihn (1,5 s aus). Solange der Wecker läuft, sagt die Lampe alle 15 min die Uhrzeit an (mit Ansage-Paket; fällt
„Aufstehen“ auf dieselbe Viertelstunde, nur einmal). Ansagen folgen derselben Kurve, verschoben um „Ansagen“. Der **Gute-Nacht**-Klang folgt der
Gute-Nacht-Kurve (Standard: leiser werdend bis zur Stille) und ist in den letzten 5 s immer auf Stille ausgeblendet,
bevor die Lampe schläft. Endet Wecker oder Gute Nacht (auch beim Abbrechen des Tests), wird der Klang beim
Ausblenden nicht mehr lauter; beim nächsten Einschalten gilt wieder die normale Lautstärke. Die Kurven verlaufen zwischen den Punkten gleichmäßig in
dB (so, wie das Ohr Lautstärke hört).
Schalter, Monatsauswahl sowie Party-Tag hinzufügen/entfernen speichern sofort. Ungültige Eingaben werden
gemeldet und auf den gespeicherten Wert zurückgesetzt. Nur die WLAN-Zugangsdaten haben Haken (siehe unten).

Der **Systemmonitor** zeigt (alle 5 s aktualisiert, solange er offen ist) CPU-Last, RAM-Belegung und WLAN-Signalqualität zum Router sowie vom eigenen Gerät zum Hotspot (je in %, Lücke wenn nicht verbunden bzw. über den Router verbunden) als Verlauf der letzten 30 Minuten. Darunter stehen die Kennzahlen in Gruppen:

| Gruppe | Inhalt |
|---|---|
| Uhr | Systemzeit zum Zeitpunkt der letzten Abfrage (alle 5 s); **Uhrzeit von** (NTP, RDS, TSF mit NTP-Bezug oder abgeleiteter Stufe, Gerät, „Stand vor dem Stromausfall“ oder unbekannt) und **seit** wann; **geschätzte Abweichung** (siehe unten); letzter NTP-Abgleich, letzter NTP-Versuch (erfolgreich/fehlgeschlagen), nächster NTP-Abgleich; mit RDS-Modul zusätzlich letzter RDS-Abgleich und nächster RDS-Versuch („ruht, solange NTP funktioniert“) |
| WLAN | Heimnetz (verbunden/getrennt — ohne Hotspot ist getrennt der Normalfall, verbunden wird nur zum Abgleich; solange der Hotspot läuft, ist es verbunden), Signal zum Router, Geräte am Hotspot (IP und Signalstärke, das eigene fett mit „(du)“) |
| Arbeitsspeicher (RAM) | Je Zeile Zahl und Balken: RAM gesamt (Code + feste Variablen + Heap) und darunter eingerückt dessen Teile: Heap (Strich im Balken = Höchststand seit dem Start, darunter größter freier Block), Programmcode IRAM und feste Variablen als Anteil am RAM; danach das RTC-RAM (Variablen, die den Tiefschlaf überstehen) |
| Flash-Speicher | Flash-Chip gesamt (Summe aller belegten Bytes) und darunter jeder Bereich in Flash-Reihenfolge mit Zahl und Balken: Bootloader, Partitionstabelle, Einstellungen (NVS, in Einträgen zu 32 Byte), Update-Auswahl (otadata), Firmware (läuft) und Update-Platz (zweiter Firmware-Platz), Ansagen, Oberfläche (Dateisystem `spiffs`), Absturzbericht. Balken ab 85 % orange, ab 95 % rot |
| System | CPU-Last, CPU-Takt, Temperatur, Laufzeit, letzter Neustartgrund |

Die **geschätzte Abweichung** ist eine obere Grenze, keine Messung: Grundfehler der Quelle (NTP 50 ms, RDS 1 s, Gerät 500 ms, TSF die größte Abweichung einer verwendeten AP-Schätzung vom Median) plus Gang der eigenen Uhr seitdem — wach 20 ppm (Hauptquarz, ≈ 1,7 s pro Tag), im Deep Sleep der RTC-Takt (RC ≈ 1,5 % ≈ 54 s pro Stunde, mit 32-kHz-Quarz 100 ppm). Nach jedem Aufwachen gleicht die Lampe sofort ab, danach sinkt der Wert wieder. Berechnet in `getClockState()` (`clock_sync.cpp`).

Die Abgleich-Zeitpunkte überstehen Deep Sleep, Neustart und Absturz; nach einem Stromausfall steht dort „noch nie“. Der Verlauf liegt nur im Browser und ist nach einem Seiten-Reload leer.

**WLAN:** `******` im Passwortfeld steht für das gespeicherte Passwort. Wer das Feld leert, löscht das
Passwort beim Speichern (Hotspot dann offen — dann ist die Oberfläche auch im Heimnetz ohne Anmeldung
erreichbar). Die Sektion ist in die Rubriken **Hotspot**, **Externes WLAN** und **Externes WLAN Fallback** gegliedert, je eine Zeile SSID und Passwort.
Unter dem Hotspot-Namen stehen Adresse und Kanal des Hotspots, unter der SSID des externen WLANs die
Heimnetz-Adresse der Lampe (als Link) und der Kanal des Routers — ist ein Netz gerade aus, die zuletzt
bekannten Werte mit „(zuletzt)“. Unter der Hotspot-Laufzeit schaltet **Heimnetz mit dem Hotspot verbinden**
den Zugang über das Heimnetz ein oder aus (sofort gespeichert; über das Heimnetz bedient fragt die Seite vor
dem Ausschalten nach, weil es die eigene Verbindung trennt), darunter der Hinweis, dass Hotspot und Heimnetz
dann denselben Kanal nutzen. Ist die Seite über das Heimnetz geöffnet, sind Lupe und Test-Haken
gesperrt (sie trennen kurz das Heimnetz) — das geht nur über den Hotspot. Den **Messlauf** kann man auch über das
Heimnetz starten: Die Lampe ist dort währenddessen (3–5 min) nicht erreichbar, die Seite bleibt offen, wartet ohne
Fehlermeldung und zeigt danach die Ergebnisse, sobald die Lampe wieder verbunden ist. Während jedes Messlaufs sperrt ein dunkles Overlay
mit Spinner und Schritt („Teste x/y …“) die Einstellungsseite. Einen allgemeinen Speichern-Knopf gibt es nicht: Jede Zeilengruppe speichert über ihren eigenen **Haken** (`CheckButton.svelte`).
Ein **voller** Haken heißt „so gespeichert“, ein **gestrichelter** „ungespeicherte Änderung“.

| Knopf | Wirkung |
|---|---|
| Lupe (hinter SSID, externe WLANs) | Lampe sucht WLANs in der Nähe; Auswahlliste mit Signalstärke und 🔒, Auswahl übernimmt die SSID |
| Haken (hinter Passwort, externe WLANs) | Lampe verbindet sich testweise mit SSID + Passwort aus den Feldern (leeres Passwort = offenes Netz); Meldung: erfolgreich, Passwort falsch, Netz nicht gefunden oder Zeitüberschreitung. **Bei Erfolg** und ungespeicherten Änderungen wird dieses WLAN gleich gespeichert („erfolgreich – gespeichert“) und ein neuer Zeitabgleich startet. Leere SSID + Haken = WLAN entfernen (ohne Test) |
| Haken (hinter Passwort, Hotspot) | speichert Name und Passwort des Hotspots (testen lässt er sich nicht); bei Änderung startet der Hotspot neu, das Handy muss sich neu verbinden. Ein neues Passwort meldet alle Geräte im Heimnetz ab (sie fragen beim nächsten Aufruf nach dem neuen) |

Suche und Test dauern einige Sekunden (Test höchstens 15 s). Danach stellt die Lampe ihre gespeicherte
Verbindung wieder her. Während des Tests kann der Hotspot kurz den Kanal wechseln; das Handy verbindet
sich dann meist von selbst neu.

Zeiten in Minuten (gespeichert beim Verlassen des Feldes, ohne WLAN-Neustart; Hotspot-Laufzeit unter **WLAN → Hotspot**, die beiden Intervalle unter **Synchronisation**):

| Feld | Standard | Bereich | Bedeutung |
|---|---|---|---|
| Hotspot → Laufzeit (ohne Bedienung) | 10 | 0–1440 | danach schaltet sich der Hotspot aus; 0 = bleibt an, bis er per Drehknopf ausgeschaltet wird (kein Deep Sleep, solange er läuft) |
| Synchronisation → Nach Erfolg alle | 300 | 5–720 | so oft holt sich die Lampe die Uhrzeit aus dem Internet |
| Synchronisation → Nach Fehlschlag alle | 300 | 5–720 | so schnell versucht sie es erneut, wenn der letzte Abgleich nicht geklappt hat |

Im Deep Sleep wacht die Lampe spätestens zum nächsten Abgleich auf.

**Persönlich:** Name der Lampe (1–20 Zeichen, erscheint im Seitentitel, z. B. „Liza's Lampe“) und bis
zu 8 **Party-Tage** (Tag + Monat). An diesen Tagen startet um 7:00 der Feier-Modus und die Hauptseite
zeigt Ballons. Gespeichert wird beim Verlassen des Feldes bzw. sofort beim Hinzufügen/Entfernen; das WLAN wird dabei nicht neu gestartet. Standardwerte
(nach Werksreset) stehen in `include/secrets.h`.

**System** (jeder Schalter wirkt sofort und wird gespeichert; die Status-LED steht unter **LEDs**, blaue LED auf dem Board an/aus):

| Schalter | Wirkung |
|---|---|
| Ereignisprotokoll aufzeichnen | aus = keine neuen Einträge, vorhandene bleiben |
| Serielle Logs (Monitor) | Textausgabe für `pio device monitor` an/aus |
| Ausgabe über | **UART** (TX = GPIO21, RX = GPIO20; mitgelesen vom Test-Adapter, siehe [testrig.md](testrig.md)) oder **USB** (USB-CDC des ESP32-C3) |

USB-Logs gibt es nur, solange die Lampe wach ist: Im Deep Sleep ist der USB-Anschluss abgeschaltet.

## Boot-Taste

| Druck | Wirkung |
|---|---|
| kurz | ohne Funktion |
| gehalten ab 2 s | Countdown: die Lampe blinkt rot (jede Sekunde, ab 7 s schneller) — Loslassen bricht ab |
| **10 s gehalten** | **Werksreset**: alle Einstellungen auf Standard, danach Neustart |

Über die serielle Befehlszeile (`factory_reset`, siehe [testrig.md](testrig.md#befehlszeile-der-lampe-über-rx)) gibt es
zusätzlich einen **vollständigen** Werksreset: Er löscht auch TSF-Bezüge, Messwerte der WLAN-Optimierung,
Anmelde-Token und Ereignisprotokoll. Die Hardware-Tests nutzen ihn am Ende jedes Testlaufs.

Nach dem Werksreset gelten die Standard-Zugangsdaten (Hotspot `Lampe-XXXX` mit den letzten 4 Hex-Stellen der MAC bzw. der Name aus `secrets.h`, Passwort aus
`include/secrets.h` bzw. `Erdmaennchen`). Farbe, Wecker und WLAN-Daten sind zurückgesetzt.

---

## Aufwecken aus dem Deep Sleep

- **Drücken** des Drehknopfs weckt die Lampe; sie leuchtet sofort (ca. 60 ms) mit Helligkeit 1.
- **Drehen** weckt ebenfalls, sofern der Knopf beim Einschlafen in einer Rastung stand.
- Beim Aufwachen per Timer (Wecker, WLAN-Sync) bleibt die Lampe aus.

## Status-LED (blau, auf dem Board)

| Blinkmuster | Bedeutung |
|---|---|
| langsam (2 s an, 4 s aus) | WLAN aus |
| 1× kurz, Pause | nur Heimnetz |
| 2× kurz, Pause | nur Hotspot (Weboberfläche erreichbar) |
| 3× kurz, Pause | Heimnetz und Hotspot |
| aus | Deep Sleep |

Kurzes Blinken: 0,1 s an, 0,2 s Abstand, danach 2 s Pause (`statusLedTick()` in `src/led.cpp`).

---

## Automatisches Verhalten

| Bedingung | Aktion |
|---|---|
| Hotspot an, 1 min kein Gerät verbunden und keine Anfrage über das Heimnetz (nicht bei Hotspot-Laufzeit 0) | Hotspot und Heimnetz aus (ein laufender Zeitabgleich darf fertig werden) |
| Zeitabgleich übers Heim-WLAN nach 1 min ohne Erfolg | Heim-WLAN getrennt — läuft der Hotspot, neuer Versuch nach 1 min |
| Hotspot an, Laufzeit ohne Bedienung abgelaufen (Standard 10 min, 0 = nie; Bedienung über das Heimnetz zählt mit) | Hotspot und Heimnetz aus (auch mit verbundenem Gerät) |
| Sync-Intervall vergangen (Standard 5 h; nach Erfolg bzw. Fehlschlag getrennt einstellbar), egal ob der Hotspot läuft | kurz mit dem Heim-WLAN verbinden (Uhrzeit per NTP); ein laufender Hotspot bleibt an |
| Lampe aus (Sleep oder Helligkeit 0), WLAN aus, Deep Sleep aktiviert | Deep Sleep bis zum nächsten Wecker/WLAN-Sync (wacht ca. 5 min plus erwartete Uhrabweichung vorher auf) |
| Wecker in weniger als 5 min | kein Deep Sleep |
| Wecker-Zeit erreicht (bis 10 min verspätet) | Wecker startet: Farbe und Animation der Wecker-Szene, Helligkeit nach der Wecker-Kurve |
| Wecker-Dauer abgelaufen | Lampe geht aus (Sleep) |
| Gute-Nacht-Dauer abgelaufen | Lampe geht aus (Sleep) |
| Party-Tag ab 7:00 (Standard 1.1., 8.8., 2.9., 24.12.; Einstellungen → Persönlich) | Feier-Modus (Regenbogen) |
