# TSF-Uhrzeit: Uhr stellen ohne Internet

_Stand: November 2026_ · Code: `src/tsf_clock.cpp`, Auslöser in `src/wifi_controller.cpp`

Fällt das Internet aus, kann die Lampe die Uhrzeit nicht per NTP holen. Die eigene Uhr (RTC) läuft
weiter, driftet aber — ohne Quarz etwa 1,5 % (≈ 11 min in 12 h). Der **TSF-Fallback** stellt die Uhr
dann aus den Funksignalen der WLANs in der Nähe, ganz ohne Verbindung zu ihnen. Diese Datei erklärt die
Logik Schritt für Schritt und rechnet ein Beispiel über mehrere Tage durch.

---

## 1. Grundidee in einem Satz

Jeder WLAN-Access-Point (AP) sendet etwa zehnmal pro Sekunde ein **Beacon** mit seinem **TSF-Zähler**
(Timing Synchronization Function): einer Uhr in Mikrosekunden, die seit dem Einschalten des APs stur
hochzählt. Kennt die Lampe zu **einem** Zeitpunkt die echte Uhrzeit **und** den Zählerstand eines APs,
kann sie später aus dem neuen Zählerstand die Uhrzeit zurückrechnen:

```
Uhrzeit jetzt = Uhrzeit damals + (Zähler jetzt − Zähler damals)
```

---

## 2. Begriffe

| Begriff | Bedeutung |
|---|---|
| **Beacon-Erfassung** | Beacons mitschneiden (Promiscuous-Modus), je BSSID ein Zählerstand — nacheinander auf mehreren Kanälen, wenn die Lampe den Kanal wechseln darf (siehe 3.2) |
| **Router** | ein Gerät mit einem TSF-Zähler. Sendet es mehrere WLANs (z. B. Gastnetz), laufen ihre Zähler mit demselben Quarz und zählen **einmal** (`tsfSameRouter()`: Zähler- und Empfangsabstand gleich bis auf 100 ms — die Zähler der WLANs eines Routers sind oft um einige ms versetzt, gemessen 3, 34 und 51 ms). Doppel in der gespeicherten Liste entfernt `tsfRemoveDuplicates()` schon beim Laden |
| **Bezugspunkt** | pro Router gespeichert: Zählerstand + Uhrzeit zum selben Moment, Kanal, Gang (`TsfEntry`, 32 Byte, bis 24 Router, im Flash). „AP“ meint in dieser Datei immer einen Router |
| **Snapshot** | Beacon-Erfassung direkt nach einem **erfolgreichen** NTP-Abgleich → neue Bezugspunkte aus echter Zeit |
| **Fallback** | Beacon-Erfassung nach einem **gescheiterten** NTP-Versuch → Uhrzeit aus den Bezugspunkten berechnen |
| **Generation** | Herkunft eines Bezugspunkts: **0** = Uhrzeit aus NTP; **n** = aus einer TSF-Berechnung (neu basiert), höchstens eine Stufe über den dabei verwendeten Bezügen. Nur zur Information |
| **Gang (Drift)** | wie viel schneller (+) oder langsamer (−) der Zähler eines APs gegenüber echter Zeit läuft, in ppm (Millionstel). Quarze von APs liegen typisch bei ±5…±25 ppm |
| **Messpunkt** | ein NTP-genauer Bezugspunkt, ab dem der Gang des APs gemessen wird |
| **Gangkorrektur** | bekannte Gangabweichung aus der Zählerdifferenz herausrechnen |
| **Neu basieren** | einem AP einen neuen Bezugspunkt geben, wenn der alte unbrauchbar ist (Neustart, Ausreißer) |

---

## 3. Wann passiert was?

Bei **jedem** Versuch, die Uhr per NTP zu stellen (automatisch nach dem Sync-Intervall, beim Start, per
„Uhr jetzt synchronisieren“), hängt sich eine Beacon-Erfassung an:

```
NTP-Versuch über das Heimnetz
 ├─ Erfolg ──► Snapshot:  1. Genauigkeitstest (TSF gegen NTP)
 │                        2. Gang messen (falls Messpunkt ≥ 2 h alt)
 │                        3. Bezugspunkte erneuern (Generation 0)
 │                        → danach Heimnetz aus
 └─ Fehlschlag ──► Fallback: Uhrzeit aus den Bezugspunkten berechnen,
   (Router nicht           neu gestartete APs / Ausreißer neu basieren
    erreichbar oder        → danach Heimnetz aus
    1 min ohne NTP)
```

Das Funkteil bleibt dafür nach dem Fehlschlag noch an, bis die Erfassung fertig ist (`syncFailed()` →
`requestTsfFallback()` → `dropStaAfterFail()`). Nach einem NTP-Erfolg trennt die Lampe das Heimnetz sofort
(`WiFi.disconnect`, Funkteil bleibt an), damit der Snapshot den Kanal wechseln darf; ganz aus geht es erst
nach dem Snapshot (`dropStaAfterSync()`).

### 3.2 Welche Kanäle werden abgehört?

Ein Router sendet auf genau einem Kanal; die Lampe hört nur den, auf dem ihr Funkteil gerade steht. Ohne
Heimnetz steht es auf dem Kanal des Hotspots — und den wählt die Lampe gerade so, dass dort möglichst
**wenig** fremde WLANs sind. Deshalb sucht die Erfassung die Router auf mehreren Kanälen:

| Lage | Kanäle | Dauer |
|---|---|---|
| Gerät am Hotspot verbunden (oder Heimnetz noch verbunden) | nur der aktuelle — ein Kanalwechsel würde das Gerät trennen | 2 s |
| Snapshot | aktueller Kanal, danach alle übrigen des erlaubten Bereichs (Ländereinstellung des Treibers) | 300 ms je Kanal, ≈ 3,5–4 s |
| Fallback | zuerst die Kanäle der gespeicherten Router (die mit den meisten zuerst), danach die übrigen | 300 ms je Kanal, meist < 1 s |

- 300 ms reichen: Beacons kommen etwa alle 102 ms, jeder Router wird 2–3-mal gehört.
- Der Fallback hört auf, sobald **5** gespeicherte Router gehört sind, oder nach den bekannten Kanälen,
  wenn es für eine Uhrzeit reicht (≥ 3). Sonst sucht er die übrigen Kanäle ab — falls Router inzwischen
  auf einem anderen Kanal senden.
- Der gespeicherte Kanal ist nur ein **Hinweis**, wo zuerst gesucht wird: Ist er falsch, kostet das Zeit,
  nie Genauigkeit. Er wird bei jeder Erfassung erneuert (auch im Fallback). Gelesen wird er aus dem Beacon
  selbst (Element „DS Parameter Set“): Ein Router auf Kanal 2 ist auch auf Kanal 1 zu hören.
- Verbindet sich während der Erfassung ein Gerät mit dem Hotspot, bleibt sie auf dem aktuellen Kanal stehen.
  Danach stellt die Lampe den vorigen Kanal (Hotspot) wieder ein.
- Funkzeit: ≈ 4 s Empfang alle 5 h — für den Strom unerheblich.

Einen **Snapshot von Hand** gibt es nicht (mehr): Ein Snapshot speichert die Systemzeit als „echten“
Generation-0-Bezug und ist nur direkt nach NTP sinnvoll — das passiert ohnehin automatisch. Wer neue
Bezüge will, drückt **„Uhr jetzt synchronisieren“**: NTP-Abgleich, danach automatisch der Snapshot.

### 3.1 Ablauf mit Deep Sleep

Jedes Aufwachen aus dem Deep Sleep ist ein Neustart: `setup()` lädt die Bezugspunkte aus dem Flash und
verbindet sofort das Heimnetz (`startWifi(false)`), d. h. **bei jedem Aufwachen gibt es einen NTP-Versuch
und bei Fehlschlag den TSF-Fallback**. Die Lampe schläft höchstens bis zum nächsten geplanten Abgleich
(`nextSyncIntervalMs()`), vor einem Wecker um 5 min Vorlauf plus RC-Drift früher.

Beispiel mit Sync-Intervall 10 h (Standard: 5 h, höchstens 12 h):

```
08:00  wach, NTP ok
       ├─ Uhr stimmt
       ├─ Snapshot: jeder gehörte AP → Bezug Gen. 0, Gang unbekannt, Messpunkt 08:00
       └─ Heimnetz aus → Deep Sleep bis 18:00

08:00–18:00  Schlaf
       ├─ Systemzeit läuft über den RC-Takt (≈ 1,5 %) → bis ≈ 9 min daneben
       │  (mit 32-kHz-Quarz ≈ 100 ppm → ≈ 3,6 s)
       └─ Bezüge liegen unverändert im Flash

18:00  Aufwachen → setup(): Bezüge laden, Heimnetz verbinden, NTP fragen
       │
       ├─ NTP ok
       │    ├─ Uhr stimmt wieder (Protokoll „NTP sync: drift …“ zeigt die Schlaf-Drift)
       │    ├─ Snapshot: Genauigkeitstest (ohne Gang nach 10 h ≈ ±0,2–0,9 s)
       │    │            Gang messen (Messpunkt 08:00, 10 h ≥ 2 h) → ab jetzt mit Gangkorrektur
       │    │            Bezüge neu: Gen. 0, Messpunkt 18:00
       │    └─ Heimnetz aus → Deep Sleep (nächster Abgleich nach syncIntervalMin)
       │
       └─ NTP scheitert (1 min ohne Antwort oder Router nicht erreichbar)
            ├─ Fallback: 2 s Beacons, je AP Schätzung = Bezugszeit + Zählerdifferenz
            │    (noch ohne Gangkorrektur → je AP ≈ 0,2–0,9 s daneben)
            ├─ ≥ 3 brauchbare APs → Median wird die Uhrzeit: < 1 s statt ≈ 9 min daneben
            │    neu gestartete APs / Ausreißer → Bezug Gen. 1, Messpunkt ungültig
            │    alle anderen: Bezug und Messpunkt (08:00) bleiben → Gang beim nächsten NTP-Erfolg
            ├─ < 3 APs → Uhr bleibt wie sie ist (RC-Drift bleibt drin)
            └─ Heimnetz aus → Deep Sleep (nächster Versuch nach syncRetryMin)
```

Wichtig dabei:
- Die Drift aus dem Schlaf wird **bei jedem Aufwachen sofort** korrigiert, auch beim Aufwachen vor einem
  Wecker. Ein zusätzlicher TSF-Lauf ist nicht nötig.
- Die gedriftete Systemzeit verfälscht den Fallback nicht: Er rechnet nur aus den gespeicherten Bezügen;
  die eigene Uhr überbrückt nur die ≤ 2 s der Beacon-Erfassung (wach → Hauptquarz).
- Wie oft das passiert: nach Erfolg alle `syncIntervalMin`, nach Fehlschlag alle `syncRetryMin` (beide
  Standard 5 h); nach dem Einschalten ohne Abgleich gestaffelt 1, 2, 5, 10, 30 min.

---

## 4. Die Rechenwege

### 4.1 Snapshot (nach NTP-Erfolg)

Zuerst werden die gehörten BSSIDs zu **Routern** zusammengefasst (gleicher Zähler). Von einem bekannten
Router bleibt der gespeicherte Eintrag (dessen BSSID); weitere gespeicherte Einträge desselben Routers werden
entfernt. Für jeden gehörten Router, in dieser Reihenfolge:

1. **Genauigkeitstest** — nur für schon gespeicherte APs mit Generation 0 und ohne Neustart:
   `Abweichung = berechnete TSF-Zeit − NTP-Zeit`. Ausgewertet wie im Fallback: Ausreißer (> 30 s vom
   Median) fallen weg, Ergebnis ist der **Median** der übrigen — so weit hätte die TSF-Uhrzeit
   danebengelegen —, dazu das mittlere Alter der Bezüge und die Zahl der APs (mindestens 3, sonst bleibt der
   vorige Test stehen). Ein einzelner Router mit springendem Zähler verdirbt den Wert so nicht
   (`tsfCheckError()`).
2. **Gang messen** — liegt der Messpunkt (der NTP-Snapshot, ab dem gemessen wird) mindestens 2 h echte
   Zeit zurück und hat der Router seitdem nicht neu gestartet. Deep Sleep oder Stromausfall dazwischen
   stören nicht: Beide Endpunkte sind NTP-Zeiten, der Messpunkt liegt im Flash.
   ```
   Gang = (Zählerlauf seit Messpunkt − echte Zeit seit Messpunkt) / echte Zeit seit Messpunkt
   neuer Gang = Mittel aus bisherigem und gemessenem Gang (beim ersten Mal: der gemessene)
   ```
   Werte über ±200 ppm sind unplausibel und werden verworfen. Unter 2 h wird nicht gemessen, weil
   NTP selbst um einige ms schwankt (5 ms auf 30 min wären schon ±3 ppm Messfehler).

   **Messpunkt** = der NTP-Snapshot, ab dem gemessen wird (`rate_tsf_us`/`rate_unix_us`):
   - Snapshot **< 2 h** nach dem Messpunkt → keine Messung, der **alte Messpunkt bleibt stehen**. Häufige
     Snapshots (z. B. „Uhr jetzt synchronisieren“) schaden also nicht; gemessen wird beim ersten Snapshot
     ≥ 2 h danach.
   - Snapshot **≥ 2 h** danach → Messung, dieser Snapshot wird der neue Messpunkt.
   - Fallbacks verschieben den Messpunkt nicht (Messungen über einen Internet-Ausfall hinweg gehen also).
   - Neu von vorn: Nach Neu-Basieren im Fallback (Zeit nur aus TSF) ist der Messpunkt ungültig, der
     nächste Snapshot setzt einen neuen. Hat der AP neu gestartet oder war der Wert unplausibel, wird der
     aktuelle Snapshot zum neuen Messpunkt. Gemessen wird jeweils frühestens 2 h später.
3. **Bezugspunkt erneuern** — Zählerstand + NTP-Zeit, Generation 0. Unbekannte APs kommen dazu; ist
   die Liste voll (24), verdrängen sie den schwächsten Eintrag (Signalstärke + Laufzeit des Routers, ein
   bekannter Gang zählt mehr als jede Laufzeit). Verdrängt werden nur Einträge, die diesmal **nicht gehört**
   wurden, obwohl auf ihrem Kanal gelauscht wurde: gerade bezogene Router und Router auf nicht abgehörten
   Kanälen (Snapshot nur auf einem Kanal) bleiben. Sonst verdrängten lang laufende fremde Router frisch
   vermessene Einträge, und ihr Gang ginge verloren. 24 Einträge reichen: Der Fallback braucht 3, der Median
   ist ab etwa 10 stabil; mehr kostete nur RAM und Flash. Neue
   Router nur ab **−85 dBm** (vom Router das stärkste WLAN): Ein schwaches Signal macht den Zählerstand
   nicht ungenau, aber der Router wird unzuverlässig gehört und belegte einen Platz umsonst. Schon
   gespeicherte Router werden auch schwächer weiter aktualisiert.

### 4.2 Fallback (nach NTP-Fehlschlag)

1. Für jeden gehörten, gespeicherten AP:
   - **Zähler kleiner als im Bezug** → der AP wurde neu gestartet → später neu basieren.
   - sonst **Schätzung** mit Gangkorrektur:
     ```
     Zählerdifferenz   d = Zähler jetzt − Zähler im Bezug
     echte Zeitspanne  = d · (1 − Gang)          (Gang unbekannt → d)
     Schätzung         = Uhrzeit im Bezug + echte Zeitspanne
     ```
2. Weniger als 3 Schätzungen → **keine** Uhrzeit setzen (RTC läuft weiter), nichts neu basieren.
3. **Ausreißer** aussortieren: Schätzungen, die mehr als 30 s vom Median **aller** Schätzungen abliegen.
4. Bleiben mindestens 3 übrig, wird ihr **Median** die neue Uhrzeit. Angezeigt wird die größte
   Abweichung einer verwendeten Schätzung von diesem Median.
5. **Neu basieren** mit der gerade berechneten Uhrzeit:
   - neu gestartete APs: Generation = höchste verwendete + 1, **Gang bleibt** (gleicher Quarz),
     Messpunkt ungültig;
   - Ausreißer: ebenso, aber **Gang verworfen** (womöglich ein anderes Gerät, z. B. Router getauscht).
   Alle anderen Bezüge bleiben unverändert.

---

## 5. Durchgerechnetes Beispiel

Fünf APs A–E sind zu hören. Ihre Zähler laufen unterschiedlich falsch (das weiß die Lampe anfangs nicht):

| AP | wahrer Gang |
|---|---|
| A | +12 ppm |
| B | −8 ppm |
| C | +3 ppm |
| D | +20 ppm |
| E | −15 ppm |

Zur Einordnung: **1 ppm über 1 h = 3,6 ms**. +12 ppm über 5 h ergibt also 12 · 5 · 3,6 = **216 ms**.

### Schritt 1 — Mo 08:00, NTP erfolgreich → erster Snapshot

Die Liste ist leer. Alle fünf APs bekommen einen Bezugspunkt (Generation 0), Messpunkt = jetzt,
Gang noch **unbekannt**. Kein Genauigkeitstest (nichts zum Vergleichen).

| AP | Generation | Gang | Messpunkt |
|---|---|---|---|
| A–E | 0 | unbekannt | Mo 08:00 |

### Schritt 2 — Mo 13:00, NTP erfolgreich → Snapshot mit Gangmessung

**1. Genauigkeitstest** (Bezüge 5 h alt, ohne Gangkorrektur, weil der Gang noch unbekannt ist):

| AP | TSF-Zeit liegt daneben |
|---|---|
| A | +216 ms |
| B | −144 ms |
| C | +54 ms |
| D | +360 ms |
| E | −270 ms |

→ Median der fünf: **+54 ms nach 5 h** (5 APs) — so weit hätte der Fallback danebengelegen.

**2. Gang messen:** Die Messpunkte sind 5 h alt (≥ 2 h). Beispiel A: Zähler lief 5 h + 216 ms, also
216 ms / 18 000 s = **+12 ppm**. Ebenso B −8, C +3, D +20, E −15.

**3. Bezüge erneuern:** alle Generation 0 mit Zeit 13:00, Messpunkt 13:00.

| AP | Generation | Gang | Messpunkt |
|---|---|---|---|
| A | 0 | +12 ppm | Mo 13:00 |
| B | 0 | −8 ppm | Mo 13:00 |
| C | 0 | +3 ppm | Mo 13:00 |
| D | 0 | +20 ppm | Mo 13:00 |
| E | 0 | −15 ppm | Mo 13:00 |

### Schritt 3 — Mo 18:00, Internet weg → NTP scheitert → erster Fallback

Inzwischen ist einiges passiert:
- **C** wurde neu gestartet (Stromausfall beim Nachbarn) → sein Zähler ist kleiner als im Bezug.
- **E** wurde durch einen neuen Router mit gleicher Kennung ersetzt → sein Zähler passt zu nichts.
- Die Quarze von A und D sind wärmer geworden und laufen leicht anders als gemessen
  (A real +12,4 statt +12 ppm, D +19,5 statt +20). Diese **Restabweichung** kann keine Korrektur kennen.

Schätzungen (5 h seit dem Bezug, Gangkorrektur angewendet), angegeben als Fehler gegenüber der wahren Zeit:

| AP | Rechnung | Ergebnis |
|---|---|---|
| A | Rest +0,4 ppm · 5 h | +7 ms |
| B | Rest 0 ppm | 0 ms |
| C | Zähler < Bezug | **Neustart** → neu basieren |
| D | Rest −0,5 ppm · 5 h | −9 ms |
| E | passt zu nichts | +3 h |

- Median aller vier Schätzungen (−9, 0, +7 ms, +3 h) = +7 ms → **E** liegt 3 h davon weg (> 30 s) →
  **Ausreißer**.
- Übrig: D −9, B 0, A +7 → 3 Schätzungen, Median **0 ms** → **Uhr gestellt**, Fehler 0 ms.
  Anzeige: „Letzte Berechnung: ✓ 3 APs mit NTP-Bezug, max. Abweichung ±9 ms“.
- **Neu basieren** mit dieser Uhrzeit (18:00):

| AP | Generation | Gang | Messpunkt | Grund |
|---|---|---|---|---|
| A, B, D | 0 (unverändert) | wie bisher | Mo 13:00 | verwendet, Bezug bleibt |
| C | **1** | +3 ppm (bleibt) | ungültig | Neustart, gleicher Quarz |
| E | **1** | **unbekannt** | ungültig | Ausreißer, evtl. anderes Gerät |

Ohne Gangkorrektur hätte A hier +216 ms, D +360 ms geliefert — der Median läge bei +216 ms daneben.

### Schritt 4 — Di 07:00, Internet immer noch weg → zweiter Fallback

Bezüge von A, B, D sind jetzt **18 h** alt (seit Mo 13:00), von C und E **13 h** (seit Mo 18:00).
Restabweichungen: A +0,4, B −0,3, D −0,5, C +0,2 ppm; E (neuer Router) läuft −0,4 ppm, Gang ist aber
unbekannt — sein Zähler wird also nicht korrigiert, hier zufällig nahe an richtig.

| AP | Generation | Rechnung | Fehler |
|---|---|---|---|
| A | 0 | +0,4 ppm · 18 h | +26 ms |
| B | 0 | −0,3 ppm · 18 h | −19 ms |
| C | 1 | 0 ms (Fehler aus Schritt 3) + 0,2 ppm · 13 h | +9 ms |
| D | 0 | −0,5 ppm · 18 h | −32 ms |
| E | 1 | 0 ms (aus Schritt 3) − 0,4 ppm · 13 h | −19 ms |

- Keine Ausreißer. Sortiert: −32, −19, −19, +9, +26 → Median **−19 ms** → Uhr gestellt, 19 ms zu früh.
- Größte Abweichung vom Median: A, +26 − (−19) = **±45 ms**.
  Anzeige: „✓ 5 APs mit abgeleitetem Bezug (Stufe 1), max. Abweichung ±45 ms“.
- Nichts neu zu basieren.

**Warum sich hier nichts aufaddiert:** C und E tragen den Fehler aus Schritt 3 (0 ms) weiter — aber nur
diesen einen, nicht etwa den aus Schritt 4. Die Rechnung startet jedes Mal neu von den gespeicherten
Bezügen, nie von der zuletzt per TSF gesetzten Uhrzeit. Und der Median sorgt dafür, dass ein einzelner
abgeleiteter Bezug das Ergebnis nicht verschiebt. Was wächst, ist nur die Restabweichung mal Zeit seit
dem Bezug.

Zum Vergleich **ohne Gangkorrektur**: A +778, B −518, C +140, D +1 296, E −702 ms → Median +140 ms,
größte Abweichung ±1 156 ms.

### Schritt 5 — Di 12:00, Internet wieder da → Snapshot

1. **Genauigkeitstest** (nur Generation 0: A, B, D; Bezüge 23 h alt, mit Gangkorrektur):
   A +33 ms, B −25 ms, D −41 ms → Median **−25 ms nach 23 h** (3 APs)
2. **Gang nachmessen** (Messpunkt Mo 13:00, 23 h ≥ 2 h): A misst +12,4 → neu (12 + 12,4)/2 = **+12,2**;
   B −8,3 → **−8,15**; D +19,5 → **+19,75**. C und E haben keinen gültigen Messpunkt → Gang bleibt
   (C +3, E unbekannt), Messpunkt startet jetzt.
3. **Bezüge erneuern:** alle fünf wieder Generation 0, Zeit 12:00.

| AP | Generation | Gang | Messpunkt |
|---|---|---|---|
| A | 0 | +12,2 ppm | Di 12:00 |
| B | 0 | −8,15 ppm | Di 12:00 |
| C | 0 | +3 ppm | Di 12:00 |
| D | 0 | +19,75 ppm | Di 12:00 |
| E | 0 | unbekannt | Di 12:00 — wird beim nächsten Snapshot (≥ 2 h) gemessen |

Damit ist alles wieder auf NTP verankert; eine neue Ausfallphase beginnt mit frischen Bezügen.

---

## 6. Fehlerbetrachtung

| Fehlerquelle | Größe | Wird sie größer, je öfter TSF rechnet? |
|---|---|---|
| Gang der AP-Quarze (ohne Korrektur) | 5–25 ppm → 0,4–2 s pro Tag | nein, wächst nur mit der Zeit seit dem Bezug |
| Restabweichung nach Gangkorrektur (Temperatur) | typisch < 1 ppm → < 90 ms pro Tag | nein, ebenso |
| Neu basierte Bezüge | Rechenfehler der Berechnung, die sie erzeugt hat | nein: jede Berechnung rechnet absolut, der Median dämpft |
| Snapshot mit ungenauer Uhrzeit | beliebig | — ausgeschlossen (Snapshot nur direkt nach NTP) |

### 6.1 Rolle der eigenen Uhr der Lampe

Für die Gangkorrektur spielt es **keine Rolle**, wie schnell oder langsam die eigene Uhr läuft:

- **Gangmessung:** Beide Endpunkte sind NTP-Zeiten (jeder Snapshot folgt direkt auf einen
  NTP-Abgleich). Was die eigene Uhr dazwischen tut — auch 1,5 % RC-Drift im Deep Sleep — geht nicht ein.
  Gemessen wird deshalb auch über Deep Sleep und Stromausfall hinweg (Messpunkt liegt im Flash); ein
  32-kHz-Quarz ändert daran nichts. Eine Messung **ohne** NTP gegen die eigene Uhr brächte nichts: Der
  Quarz der Lampe (±20 ppm und mehr, temperaturabhängig) ist nicht genauer als die der Router — gemessen
  würde nur der Unterschied beider Quarze.
- **Erfassung und Fallback:** Die eigene Uhr überbrückt nur die Zeit vom Empfang eines Beacons bis
  „jetzt“ (höchstens 2 s). Wach läuft sie über den Hauptquarz (40 MHz, ≈ ±20 ppm) → < 0,1 ms.
- **Deshalb gibt es Snapshots nur direkt nach NTP:** Ein Snapshot zu einem anderen Zeitpunkt würde die
  inzwischen gedriftete eigene Uhr als „echte“ Zeit speichern (wach ≈ 20 ppm, nach Deep Sleep Sekunden
  bis Minuten daneben).

### 6.2 Simulation

Eine Simulation (8 APs, 7 Tage ohne NTP, alle 5 h eine Berechnung, zufällige Neustarts) ergab ohne
Gangkorrektur ≈ 2,6 s Fehler nach 7 Tagen, mit Gangkorrektur ≈ 1,1 s. Der Fehler wächst mit der Zeit
seit dem letzten NTP, nicht mit der Zahl der Berechnungen. Die Rechenfunktionen `estimateUnixUs()` und
`updateDrift()` wurden zusätzlich auf dem PC mit dem Original-Code getestet: ein AP mit +12 ppm wird nach
5 h exakt als 12 000 ppb erkannt; 24 h später liegt die TSF-Zeit ohne Korrektur 1 036 ms, mit 0 ms daneben.

---

## 7. Grenzen

- **Kanalwechsel nur ohne Gerät am Hotspot:** Ist ein Gerät verbunden, hört die Lampe nur den aktuellen
  Kanal. Hört sie weniger als 3 gespeicherte Router, setzt sie keine Uhrzeit.
- **Kanäle 12/13** nur, wenn die Ländereinstellung des WLAN-Treibers sie erlaubt (Standard „01“: 1–11;
  nach einer Verbindung mit einem Router mit Länderangabe passt der Treiber sie an).
- **Router-Zusammenfassung** über den Zähler: Starten zwei verschiedene Router auf 0,1 s genau gleichzeitig
  (z. B. nach einem Stromausfall), zählen sie als einer — dann fehlt nur ein Router in der Liste.
- **Gang erst nach zwei Snapshots** mit mindestens 2 h Abstand bekannt; vorher rechnet sie ohne Korrektur.
- **Uhrzeit-Auflösung:** NTP selbst schwankt um einige ms; genauer als das kann auch TSF nicht werden.
- **Liste im Flash** (NVS-Schlüssel `tsfData6`, 24 × 32 Byte): übersteht Neustarts, Deep Sleep und
  Stromausfall. Bei Formatänderungen der Firmware beginnt sie neu (keine Migration; der alte Schlüssel
  wird gelöscht). Kompakt gespeichert: Gang in 10 ppb (`int16`), Messpunkt als Abstand zum Bezug
  (2-µs-Schritte + Zählerabweichung), Kanal und Generation (0–15) je 4 Bit, Zählerstand in 48 Bit
  (≈ 8,9 Jahre Router-Laufzeit; Router mit größerem Zähler nimmt die Erfassung nicht an), Uhrzeit in ms ab
  2020 in 40 Bit (bis 2054) — beim Speichern wird der Zählerstand um denselben Rundungsrest (< 1 ms)
  mitverschoben, das Paar bleibt also µs-genau —, vom Router nur die letzten 3 Bytes der BSSID (die ersten 3
  nennen den Hersteller; zwei Router mit gleichen letzten 3 Bytes in Reichweite sind sehr unwahrscheinlich,
  ein Fehlgriff fiele als Ausreißer > 30 s heraus). Hinter den Einträgen steht im selben Wert das Ergebnis
  des letzten Genauigkeitstests (12 Byte: Fehler, mittleres Alter, Anzahl Router; erkannt an der Länge), damit
  die Eignung auch nach Deep Sleep oder Stromausfall bekannt bleibt. Die Zeit des letzten Snapshots wird
  nicht gespeichert, sondern abgeleitet: der neueste NTP-Bezug (Generation 0) der Liste.
- **Eignung ohne NTP** (Einstellungen, in der Zusammenfassung oben, eine Angabe für alle Router, dahinter der Genauigkeitstest umgerechnet pro Tag, z. B. „±181 ms/Tag“): hochgerechnet aus dem
  Genauigkeitstest beim letzten Snapshot (`checkErrMs` = Median wie im Fallback, nach `checkSpanS` = mittleres
  Alter der Bezüge), wie lange es dauert, bis die Uhr um 15 s danebenliegen kann. Erst ab 1 h mittlerem
  Alter hochgerechnet, vorher steht „noch offen“ (bei kurzem NTP-Intervall bleibt es also offen). Grob und eher vorsichtig:
  Die feste NTP-Unschärfe wird mit hochgerechnet. Router-Neustarts
  begrenzen das nicht direkt (sie werden neu bezogen, solange genug andere weiterlaufen).
- **Springende Router-Zähler:** Normalerweise läuft der TSF-Zähler eines Routers frei (nur seine
  Systemuhr gleicht er per NTP ab). Mesh-Repeater oder Treiber können ihn aber verstellen; dann wird der
  Gang mal zu hoch, mal zu niedrig gemessen. Mittelwert und Median dämpfen das nur. Zur Beobachtung
  speichert jeder Bezugspunkt seine **letzten 3 Gangmessungen** (`drift_hist`, im Flash) — sichtbar unter
  Einstellungen → Synchronisation → TSF → „Gespeicherte Router“ (eine Zeile je Router: Kanal, Bezug NTP
  oder Stufe n, Laufzeit des Routers beim Bezug, verwendeter Gang in ppm und pro Tag, die letzten drei Messungen). Springen die Werte eines APs,
  wäre der nächste Schritt: Gang nur verwenden, wenn die letzten zwei Messungen bis auf ±2 ppm übereinstimmen.

## 7.1 Gangmessungen beobachten

Jede Gangmessung landet (a) im Bezugspunkt im Flash, (b) als Eintrag „TSF: Gang gemessen“ (ohne Werte) im
Ereignisprotokoll und (c) mit allen Werten als Zeile im seriellen Log:

```
TSF: drift 3a:4f:c1 +12.40ppm 5h avg +12.20
           └ BSSID   └ gemessen └ Dauer └ gemittelt (verwendet)
```

Neustart eines APs: Verlauf bleibt (gleicher Quarz). Ausreißer: Verlauf wird geleert (womöglich anderes Gerät).

---

## 8. Wo im Code

| Aufgabe | Funktion |
|---|---|
| Erfassung starten/stoppen | `startCapture()`, `stopCapture()`, `beaconRxCallback()` |
| Kanalplan, Kanalwechsel | `buildPlan()`, `tuneToPlan()`, `channelSwitchAllowed()`; Reihenfolge im Fallback `tsfFallbackChannels()` |
| Router zusammenfassen | `groupByRouter()` → `tsfSameRouter()`; Kanal aus dem Beacon `tsfBeaconChannel()` |
| Snapshot verarbeiten | `processSnapshot()` → `checkAgainstSystemTime()`, `updateDrift()` |
| Fallback rechnen | `processFallback()` |
| TSF-Zeit eines Bezugs mit Gangkorrektur | `tsfEstimateUnixUs()` (`lib/lamp_logic/tsf_math.cpp`, Host-Tests) |
| Auslöser nach NTP-Erfolg / -Fehlschlag | `onNtpSynced()` / `requestTsfFallback()` (aus `wifi_controller.cpp`) |
| Status für die Weboberfläche | `getTsfStatusJson()` → `/get_tsf_fallback` |

Protokoll-Meldungen: „TSF: Genauigkeit N APs, max. ±X ms“ (Test), „TSF: Snapshot …“ (neue Bezüge),
„TSF: Zeit gesetzt, N APs (NTP-Bezug | abgeleitet, Stufe n) max. ±X ms“ (Fallback), „TSF: zu wenige APs“,
„TSF: Gang AP …xx:xx:xx gemessen … ppm über … h, verwendet … ppm“ (Gangmessung). Nur seriell:
„TSF: N Beacons, M Router auf K Kanaelen, D Doppel entfernt“ (Snapshot), „TSF: K Kanaele abgehoert“ (Fallback).
