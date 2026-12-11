# TSF-Uhrzeit: Uhr stellen ohne Internet

_Stand: Dezember 2026_ · Code: `src/tsf_clock.cpp`, Auslöser in `src/wifi_controller.cpp`

**TSF** steht für *Timing Synchronization Function*: Jeder WLAN-Router zählt die Mikrosekunden seit
seinem Start und sendet diesen Zählerstand in jedem Beacon (ca. 10-mal pro Sekunde) mit.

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
| **Bezugspunkt** | pro Router gespeichert: Zählerstand + Uhrzeit zum selben Moment, Kanal, Gang samt Unsicherheit (`TsfEntry`, 32 Byte, bis 24 Router, im Flash). „AP“ meint in dieser Datei immer einen Router |
| **Snapshot** | Beacon-Erfassung direkt nach einem **erfolgreichen** NTP-Abgleich → neue Bezugspunkte aus echter Zeit |
| **Fallback** | Beacon-Erfassung nach einem **gescheiterten** NTP-Versuch → Uhrzeit aus den Bezugspunkten berechnen |
| **Generation** | Herkunft eines Bezugspunkts: **0** = Uhrzeit aus NTP; **n** = aus einer TSF-Berechnung (neu basiert), höchstens eine Stufe über den dabei verwendeten Bezügen. Nur zur Information |
| **Gang (Drift)** | wie viel schneller (+) oder langsamer (−) der Zähler eines APs gegenüber echter Zeit läuft, in ppm (Millionstel). Quarze von APs liegen typisch bei ±5…±25 ppm |
| **Gang-Filter** | Kalman-Filter je Router: schätzt aus allen NTP-Snapshots Phase (Zählerstand − Uhrzeit) und Gang samt Unsicherheit, verwirft Ausrutscher, erkennt Zählersprünge und Gangänderungen (4.1, [plan-gangmessung.md](plan-gangmessung.md)) |
| **Gangkorrektur** | bekannte Gangabweichung aus der Zählerdifferenz herausrechnen |
| **Neu basieren** | einem AP einen neuen Bezugspunkt geben, wenn der alte unbrauchbar ist (Neustart, Ausreißer) |

---

## 3. Wann passiert was?

Bei **jedem** Versuch, die Uhr per NTP zu stellen (automatisch nach dem Sync-Intervall, beim Start, per
„Uhr jetzt synchronisieren“), hängt sich eine Beacon-Erfassung an:

```
NTP-Versuch über das Heimnetz
 ├─ Erfolg ──► Snapshot:  1. je bekanntem Router ein Schritt des Gang-Filters
 │                           (Prüfungen, gefilterter Bezug, Generation 0)
 │                        2. neue Router aufnehmen, Reichweite zusammenfassen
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
       ├─ Snapshot: jeder gehörte AP → Bezug Gen. 0, Gang unbekannt (±100 ppm)
       └─ Heimnetz aus → Deep Sleep bis 18:00

08:00–18:00  Schlaf
       ├─ Systemzeit läuft über den RC-Takt (≈ 1,5 %) → bis ≈ 9 min daneben
       │  (mit 32-kHz-Quarz ≈ 100 ppm → ≈ 3,6 s)
       └─ Bezüge liegen unverändert im Flash

18:00  Aufwachen → setup(): Bezüge laden, Heimnetz verbinden, NTP fragen
       │
       ├─ NTP ok
       │    ├─ Uhr stimmt wieder (Protokoll „NTP sync: drift …“ zeigt die Schlaf-Drift)
       │    ├─ Snapshot: Gang-Filter je AP: Gang jetzt auf ≈ ±0,4 ppm bekannt → ab jetzt mit Gangkorrektur
       │    │            Bezüge neu (gefiltert), Gen. 0
       │    └─ Heimnetz aus → Deep Sleep (nächster Abgleich nach syncIntervalMin)
       │
       └─ NTP scheitert (1 min ohne Antwort oder Router nicht erreichbar)
            ├─ Fallback: 2 s Beacons, je AP Schätzung = Bezugszeit + Zählerdifferenz
            │    (noch ohne Gangkorrektur → je AP ≈ 0,2–0,9 s daneben)
            ├─ ≥ 3 brauchbare APs → Median wird die Uhrzeit: < 1 s statt ≈ 9 min daneben
            │    neu gestartete APs / Ausreißer → Bezug Gen. 1 (Gang bleibt bzw. bei Ausreißern vergessen)
            │    alle anderen: Bezug bleibt → der Filter lernt beim nächsten NTP-Erfolg weiter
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

1. **Gang-Filter** (`tsfKalmanStep()`, Verfahren und Begründung in [plan-gangmessung.md](plan-gangmessung.md),
   Simulation `test/sim/tsf_gang_sim.py`). Messung: `z = Zählerstand − NTP-Zeit` beim Empfang des Beacons.
   Zustand je Router: Phase φ (steckt im Bezug), Gang d und ihre Unsicherheiten (Kovarianz P).
   ```
   Vorhersage   φ ← φ + d·Δt,  P wächst um das Prozessrauschen (Gang darf sich um 0,04 ppm/√Tag ändern)
   Innovation   ν = z − φ,     S = P₀₀ + σ²   (σ = 10 ms angenommene NTP-Unschärfe)
   Update       φ ← φ + K₀·ν,  d ← d + K₁·ν,  K = P·[1,0]ᵀ / S
   ```
   Je länger die Lampe NTP hat, desto kleiner die Unsicherheit des Gangs — der Filter merkt sich alle
   Snapshots, nicht nur die letzten zwei. Prüfungen in dieser Reihenfolge:
   - **Neustart:** Zähler kleiner als im Bezug → Phase neu, Gang bleibt (gleicher Quarz).
   - **Ausrutscher:** `|ν| > 6·√S` oder mehr als 200 ppm (+ 50 ms) → Messung verworfen, Zustand bleibt. Ein
     einzelner falscher NTP-Wert verdirbt den Gang also nicht mehr.
   - **Dreimal in Folge verworfen:** Ist die Abweichung gleich geblieben (Zählersprung, dauerhaft falsche
     Zeitquelle), wird nur die Phase neu gesetzt; ist sie mit der Zeit gewachsen, war der **Gang** falsch (z. B.
     aus einem Ausrutscher ganz am Anfang) → neu aus dem Anstieg, Unsicherheit wieder offen.
   - **Gangänderung (CUSUM):** Weichen die Innovationen dauerhaft in eine Richtung ab (Summe von `ν/√S − 0,25`
     über 3), hat sich der Gang geändert (Heizung, Jahreszeit) → Unsicherheit um 0,5 ppm öffnen, der Filter
     zieht in wenigen Abgleichen nach.
   Der Bezug wird mit der **gefilterten** Phase gespeichert (nicht mit dem einzelnen NTP-Wert). Schnelle
   Abgleiche hintereinander („Uhr jetzt synchronisieren“) schaden nicht: Sie bringen wenig neue Information
   und werden entsprechend schwach gewichtet. Ein Gang gilt als **bekannt**, sobald seine Unsicherheit unter
   5 ppm liegt — nach dem zweiten Snapshot (bei 5 h Abstand ≈ ±0,8 ppm, danach mit jedem Snapshot weniger).
2. **Zusammenfassung** (`summarizeSnapshot()`): Ehrlichkeit des Modells = geglättetes Mittel von `ν²/S` (≈ 1:
   die Annahmen stimmen; darüber wird die Unsicherheit entsprechend hochskaliert) und **Reichweite** = Median
   über die Router mit bekanntem Gang, wann deren vorhergesagte Unsicherheit (2 σ, mit Prozessrauschen) 15 s
   erreicht (`tsfReachS()`). Mindestens 3 Router, sonst bleibt die vorige Zusammenfassung.
3. **Unplausible Router löschen** — Liegt der Gang eines Eintrags über **±200 ppm** (≈ 17 s/Tag; gesehen
   z. B. +649 ppm ≈ 56 s/Tag), ist sein Zähler keine brauchbare Uhr (kein Quarz läuft so falsch, das Gerät
   stellt den Zähler vermutlich nach). Der Eintrag wird gelöscht (`tsfDriftImplausible()`, auch beim Start
   für schon gespeicherte), damit ein anderer Router den Platz bekommt. Im selben Snapshot wird er nicht
   gleich wieder aufgenommen; später kann er als neuer Router zurückkommen und fliegt wieder raus, sobald
   sein Gang erneut über die Grenze läuft.
4. **Neue Router aufnehmen** — Zählerstand + NTP-Zeit, Generation 0, Gang unbekannt. Ist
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
5. **Neu basieren** mit der gerade berechneten Uhrzeit (`tsfRebase()`, Unsicherheit der Phase = größte
   Abweichung der verwendeten Schätzungen):
   - neu gestartete APs: Generation = höchste verwendete + 1, **Gang bleibt** (gleicher Quarz);
   - Ausreißer: ebenso, aber **Gang verworfen** (womöglich ein anderes Gerät, z. B. Router getauscht).
   Alle anderen Bezüge bleiben unverändert. Ohne NTP lernt der Filter nichts — es gibt keine echte Zeit.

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

Die Liste ist leer. Alle fünf APs bekommen einen Bezugspunkt (Generation 0), Gang noch **unbekannt**
(Unsicherheit ±100 ppm).

| AP | Generation | Gang |
|---|---|---|
| A–E | 0 | unbekannt |

### Schritt 2 — Mo 13:00, NTP erfolgreich → Snapshot, erster Filterschritt

Ohne Gangkorrektur läge die TSF-Zeit nach 5 h so daneben: A +216 ms, B −144, C +54, D +360, E −270 ms.

**Gang-Filter:** Bei unbekanntem Gang ist die vorhergesagte Phase sehr unsicher, die Messung zählt also voll.
Beispiel A: Zähler lief 5 h + 216 ms, also 216 ms / 18 000 s = **+12 ppm**; Unsicherheit aus zweimal 10 ms
NTP-Unschärfe über 5 h ≈ **±0,8 ppm**. Ebenso B −8, C +3, D +20, E −15. Keine Prüfung schlägt an (bei
unbekanntem Gang ist alles bis 200 ppm plausibel). Bezüge neu: gefiltert, Generation 0, Zeit 13:00.

| AP | Generation | Gang |
|---|---|---|
| A | 0 | +12 ± 0,8 ppm |
| B | 0 | −8 ± 0,8 ppm |
| C | 0 | +3 ± 0,8 ppm |
| D | 0 | +20 ± 0,8 ppm |
| E | 0 | −15 ± 0,8 ppm |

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

| AP | Generation | Gang | Grund |
|---|---|---|---|
| A, B, D | 0 (unverändert) | wie bisher | verwendet, Bezug bleibt |
| C | **1** | +3 ppm (bleibt) | Neustart, gleicher Quarz |
| E | **1** | **unbekannt** | Ausreißer, evtl. anderes Gerät |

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

Gang-Filter je AP (Vorhersage ab dem jeweiligen Bezug, dann Update):

- **A, B, D** (Bezug Mo 13:00, 23 h): Die Vorhersage mit dem bisherigen Gang liegt A +33 ms, B −25 ms,
  D −41 ms daneben — gut innerhalb von 6·√S, also eingerechnet. Der Gang rückt Richtung der Wahrheit
  (A → ≈ +12,4, B → ≈ −8,3, D → ≈ +19,5 ppm), die Unsicherheit sinkt auf ≈ ±0,2 ppm (zwei Abschnitte,
  insgesamt 28 h).
- **C** (neu basiert Mo 18:00, Gen. 1): Phase aus dem Fallback mit dessen Unsicherheit, Gang +3 ppm bleibt
  Startwert; die Messung über 18 h korrigiert beides.
- **E** (Gang unbekannt): wie in Schritt 2 — erste Gangmessung über 18 h, ≈ −0,4 ± 0,2 ppm.
- **Zusammenfassung:** Ehrlichkeit des Modells und Reichweite neu (Median der Router mit bekanntem Gang).

| AP | Generation | Gang |
|---|---|---|
| A | 0 | ≈ +12,4 ± 0,2 ppm |
| B | 0 | ≈ −8,3 ± 0,2 ppm |
| C | 0 | ≈ +3,2 ± 0,2 ppm |
| D | 0 | ≈ +19,5 ± 0,2 ppm |
| E | 0 | ≈ −0,4 ± 0,2 ppm |

Damit ist alles wieder auf NTP verankert; der Filter hat aus der Ausfallphase sogar gelernt (längere
Strecke = genauerer Gang). Hätte einer der Router in der Zwischenzeit einen Zählersprung gehabt, wären
seine Messungen verworfen und nach drei Snapshots nur die Phase neu gesetzt worden.

---

## 6. Fehlerbetrachtung

| Fehlerquelle | Größe | Wird sie größer, je öfter TSF rechnet? |
|---|---|---|
| Gang der AP-Quarze (ohne Korrektur) | 5–25 ppm → 0,4–2 s pro Tag | nein, wächst nur mit der Zeit seit dem Bezug |
| Restabweichung nach Gangkorrektur (NTP-Rauschen, Temperatur) | mit dem Gang-Filter nach Tagen < 0,05 ppm → < 5 ms pro Tag; Gangänderungen bis zur Erkennung mehr | nein, ebenso |
| einzelner falscher NTP-Wert | bis Sekunden | — wird vom Gang-Filter verworfen |
| Neu basierte Bezüge | Rechenfehler der Berechnung, die sie erzeugt hat | nein: jede Berechnung rechnet absolut, der Median dämpft |
| Snapshot mit ungenauer Uhrzeit | beliebig | — ausgeschlossen (Snapshot nur direkt nach NTP) |

### 6.1 Rolle der eigenen Uhr der Lampe

Für die Gangkorrektur spielt es **keine Rolle**, wie schnell oder langsam die eigene Uhr läuft:

- **Gang-Filter:** Jede Messung ist eine NTP-Zeit (jeder Snapshot folgt direkt auf einen NTP-Abgleich).
  Was die eigene Uhr dazwischen tut — auch 1,5 % RC-Drift im Deep Sleep — geht nicht ein. Gelernt wird
  deshalb auch über Deep Sleep und Stromausfall hinweg (der Filterzustand liegt im Flash); ein
  32-kHz-Quarz ändert daran nichts. Eine Messung **ohne** NTP gegen die eigene Uhr brächte nichts: Der
  Quarz der Lampe (±20 ppm und mehr, temperaturabhängig) ist nicht genauer als die der Router — gemessen
  würde nur der Unterschied beider Quarze.
- **Erfassung und Fallback:** Die eigene Uhr überbrückt nur die Zeit vom Empfang eines Beacons bis
  „jetzt“ (höchstens 2 s). Wach läuft sie über den Hauptquarz (40 MHz, ≈ ±20 ppm) → < 0,1 ms.
- **Deshalb gibt es Snapshots nur direkt nach NTP:** Ein Snapshot zu einem anderen Zeitpunkt würde die
  inzwischen gedriftete eigene Uhr als „echte“ Zeit speichern (wach ≈ 20 ppm, nach Deep Sleep Sekunden
  bis Minuten daneben).

### 6.2 Simulation

`test/sim/tsf_gang_sim.py` vergleicht das frühere Verfahren (Gang in 2-h-Abschnitten, (alt + neu) / 2) mit dem
Gang-Filter über 15 Szenarien (stabil, schlechtes NTP, Tag/Nacht, Gangsprung, Jahreszeit, Ausrutscher, falsche
Zeitquelle, Zählersprung, Neustart, Internet-Ausfall, 120 Tage gemischt). Ergebnis (95 % der Fälle, 30 Tage
ohne NTP): stabil 41 ms statt 526 ms, mit 3 % NTP-Ausrutschern 42 ms statt 44 s, 120 Tage gemischt 490 ms statt
1,4 s; bei Gangänderungen gleich gut oder besser. Tabelle und Abwägungen: [plan-gangmessung.md](plan-gangmessung.md).
Die Host-Tests (`test/native`) schicken dieselben Szenarien durch die C++-Funktion `tsfKalmanStep()`.

---

## 7. Grenzen

- **Kanalwechsel nur ohne Gerät am Hotspot:** Ist ein Gerät verbunden, hört die Lampe nur den aktuellen
  Kanal. Hört sie weniger als 3 gespeicherte Router, setzt sie keine Uhrzeit.
- **Kanäle 12/13** nur, wenn die Ländereinstellung des WLAN-Treibers sie erlaubt (Standard „01“: 1–11;
  nach einer Verbindung mit einem Router mit Länderangabe passt der Treiber sie an).
- **Router-Zusammenfassung** über den Zähler: Starten zwei verschiedene Router auf 0,1 s genau gleichzeitig
  (z. B. nach einem Stromausfall), zählen sie als einer — dann fehlt nur ein Router in der Liste.
- **Gang erst nach zwei Snapshots** bekannt (Unsicherheit < 5 ppm); vorher rechnet sie ohne Korrektur. Danach
  wird er mit jedem Snapshot genauer.
- **Uhrzeit-Auflösung:** NTP selbst schwankt um einige ms; genauer als das kann auch TSF nicht werden.
- **Liste im Flash** (NVS-Schlüssel `tsfData7`, 24 × 32 Byte): übersteht Neustarts, Deep Sleep und
  Stromausfall. Bei Formatänderungen der Firmware beginnt sie neu (keine Migration; die alten Schlüssel
  werden gelöscht). Kompakt gespeichert: Gang in 0,01 ppb (`int32`), Unsicherheiten von Phase und Gang
  logarithmisch in je 16 Bit, Korrelation 8 Bit, CUSUM-Summen, erste verworfene Abweichung (Minuten, ms),
  Kanal und Generation (0–15) je 4 Bit, Zählerstand in 48 Bit
  (≈ 8,9 Jahre Router-Laufzeit; Router mit größerem Zähler nimmt die Erfassung nicht an), Uhrzeit in ms ab
  2020 in 40 Bit (bis 2054) — beim Speichern wird der Zählerstand um denselben Rundungsrest (< 1 ms)
  mitverschoben, das Paar bleibt also µs-genau —, vom Router nur die letzten 3 Bytes der BSSID (die ersten 3
  nennen den Hersteller; zwei Router mit gleichen letzten 3 Bytes in Reichweite sind sehr unwahrscheinlich,
  ein Fehlgriff fiele als Ausreißer > 30 s heraus). Mehrere WLANs **eines** Routers haben dagegen oft dieselben
  letzten 3 Bytes (Gastnetz `2E:91:AB:BC:10:70` neben `2C:91:AB:BC:10:70`): Sie treffen beim Snapshot denselben
  Eintrag, der nur einmal bezogen und nicht als Doppel gelöscht wird (bis 11/2026 flog er jedes Mal raus und
  bekam so nie einen Gang). Meist teilen sich solche WLANs den Zähler (eine Uhr im Funkchip). Laufen sie doch
  getrennt (z. B. Repeater mit ähnlichem Adressschema), nehmen Snapshot und Fallback den
  Beacon, dessen Zähler zum gespeicherten Bezug passt (Bezug + vergangene Zeit, `tsfCounterMismatchUs`) —
  sonst spränge der Eintrag je nach Empfangsreihenfolge zwischen zwei Uhren und bekäme nie einen Gang. Hinter den Einträgen steht im selben Wert die
  Zusammenfassung des letzten Snapshots (8 Byte: Reichweite, Ehrlichkeit des Modells, Anzahl Router; erkannt an
  der Länge), damit die Restgültigkeit auch nach Deep Sleep oder Stromausfall bekannt bleibt. Die Zeit des letzten Snapshots wird
  nicht gespeichert, sondern abgeleitet: der neueste NTP-Bezug (Generation 0) der Liste. Sichern und
  Einspielen über die serielle Befehlszeile: `tsf` gibt den Wert als Base64 aus, `tsf add`/`tsf load` spielt
  ihn ein (`scripts/lampe-tsf backup|restore`, auch beim Werksreset nach den Hardware-Tests).
- **Ohne NTP noch gültig** (Einstellungen, in der Zusammenfassung oben, eine Angabe für alle Router): die
  Reichweite des letzten Snapshots (`reachS`, aus der Unsicherheit des Gang-Filters je Router, Median, 2 σ bis
  15 s) abzüglich der Zeit seit dem letzten Snapshot (`lastSnapshotMs`), also die Restzeit ab jetzt. Beispiel:
  2 Monate Reichweite, seit 3 Monaten kein NTP → „abgelaufen seit ~4 Wochen“. Mit NTP erneuert jeder Snapshot
  die Bezüge, die Anzeige bleibt dann nahe der vollen Reichweite. „Noch offen“ steht, bis mindestens 3 Router
  einen bekannten Gang haben (zweiter Snapshot). Rechnet das Modell zu optimistisch (Ehrlichkeitswert `nis`
  über 100), wird die Reichweite entsprechend gekürzt. Router-Neustarts begrenzen sie nicht direkt (sie werden
  neu bezogen, solange genug andere weiterlaufen).
- **Springende Router-Zähler:** Normalerweise läuft der TSF-Zähler eines Routers frei (nur seine
  Systemuhr gleicht er per NTP ab). Mesh-Repeater oder Treiber können ihn aber verstellen. Sprünge über das
  NTP-Rauschen hinaus (≳ 60 ms) verwirft der Gang-Filter und setzt nach drei Snapshots die Phase neu; kleinere
  gleicht er sanft aus. Sichtbar unter Einstellungen → Synchronisation → TSF → „Gespeicherte Router“ (eine Zeile
  je Router: Kanal, Bezug NTP oder Stufe n, Laufzeit des Routers beim Bezug, Gang in ppm und pro Tag, seine
  Unsicherheit) und im seriellen Log (7.1).

## 7.1 Gang-Filter beobachten

Nach jedem Snapshot steht eine Zusammenfassung im seriellen Log (im Ereignisprotokoll ohne Werte als „TSF: Gang
der Zugangspunkte aktualisiert“), Besonderheiten je Router zusätzlich als eigene Zeile:

```
TSF: kf 18 ok, 1 verworfen, 0 Sprung, 0 Gang neu, 0 Neustart, 0 Aenderung; nis 0.92, Reichweite 240 d (12 APs)
TSF: kf 3a:4f:c1 verworfen (1.)        Ausrutscher: Messung nicht eingerechnet
TSF: kf 3a:4f:c1 Zaehlersprung         dreimal verworfen, Abweichung gleich → Phase neu, Gang bleibt
TSF: kf 3a:4f:c1 Gang neu -12.18ppm    dreimal verworfen, Abweichung gewachsen → Gang war falsch
TSF: kf 3a:4f:c1 Neustart              Zähler kleiner → Phase neu, Gang bleibt
TSF: kf 3a:4f:c1 Gangaenderung +0.31ppm  CUSUM: Gang hat sich geändert, Filter zieht nach
```

`nis` um 1 heißt: Die Annahmen (NTP ±10 ms, Gang ändert sich um 0,04 ppm/√Tag) passen zu den echten Routern.
Liegt er dauerhaft deutlich darüber, sollten die Konstanten in `tsf_math.h` angepasst werden.

---

## 8. Wo im Code

| Aufgabe | Funktion |
|---|---|
| Erfassung starten/stoppen | `startCapture()`, `stopCapture()`, `beaconRxCallback()` |
| Kanalplan, Kanalwechsel | `buildPlan()`, `tuneToPlan()`, `channelSwitchAllowed()`; Reihenfolge im Fallback `tsfFallbackChannels()` |
| Router zusammenfassen | `groupByRouter()` → `tsfSameRouter()`; Kanal aus dem Beacon `tsfBeaconChannel()` |
| Snapshot verarbeiten | `processSnapshot()` → `kalmanStep()` → `tsfKalmanStep()` (Gang-Filter), `summarizeSnapshot()` → `tsfReachS()` |
| Fallback rechnen | `processFallback()`, neu basieren mit `tsfRebase()` |
| TSF-Zeit eines Bezugs mit Gangkorrektur | `tsfEstimateUnixUs()` (`lib/lamp_logic/tsf_math.cpp`, Host-Tests) |
| Auslöser nach NTP-Erfolg / -Fehlschlag | `onNtpSynced()` / `requestTsfFallback()` (aus `wifi_controller.cpp`) |
| Status für die Weboberfläche | `getTsfStatusJson()` → `/get_tsf_fallback` |

Protokoll-Meldungen: „TSF: Gang der Zugangspunkte aktualisiert“ (Zusammenfassung des Gang-Filters), „TSF:
Messung eines Zugangspunkts verworfen oder Gang neu gesetzt“, „TSF: Snapshot …“ (neue Bezüge), „TSF: Zeit gesetzt,
N APs (NTP-Bezug | abgeleitet, Stufe n) max. ±X ms“ (Fallback), „TSF: zu wenige APs“. Werte nur seriell (7.1);
außerdem:
„TSF: N Beacons, M Router auf K Kanaelen, D Doppel entfernt“ (Snapshot), „TSF: K Kanaele abgehoert“ (Fallback).
