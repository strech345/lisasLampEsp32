# Plan: Gang der Router genauer, mit Änderungs- und Gültigkeitsprüfung (TSF-Fallback)

Ziel: Den Gang jedes Routers so genau wie möglich kennen, damit die TSF-Uhr ohne NTP möglichst lange stimmt.
Änderungen des Gangs (Temperatur, Jahreszeit, Alterung) müssen erkannt, falsche Zeiten (Ausrutscher, falsche
Zeitquelle, Zählersprünge) verworfen werden, und das stabil über Wochen. Der Speicher bleibt bei 32 Byte je Router.
Stand: 26.11.2026, entschieden nach Simulation (`test/sim/tsf_gang_sim.py`) und umgesetzt (`tsfKalmanStep()` in
`lib/lamp_logic/src/tsf_math.cpp`, Host-Tests `tsf_kf_*` in `test/native`, Doku in [tsf-uhrzeit.md](tsf-uhrzeit.md)).

## Entscheidung

**Kalman-Filter mit zwei Zuständen je Router** (Phase = Zählerstand − Uhrzeit, Gang), kleinem Prozessrauschen
(langes Gedächtnis) und drei Prüfungen (Ausrutscher, Gangänderung, Zählersprung). Er ersetzt die heutige
Messung in 2-h-Abschnitten mit (alt + neu) / 2.

Verworfen: fester **Anker** mit Änderungserkennung über die kurze Strecke (bei stabilem Gang fast so gut, erkennt
aber Änderungen unter ~1,5 ppm nicht und ist dann schlechter als heute) und eine **gelernte NTP-Unschärfe**
(Ausrutscher treiben den gelernten Wert hoch; mit 3 % Ausrutschern lag die Uhr nach 30 Tagen 85 s daneben).

## Ergebnis der Simulation

Je Szenario 15 Läufe über 42 Tage (eines über 120 Tage). Nach jedem Abgleich wird angenommen, dass NTP ab dann
ausfällt, und gemessen, wie weit die Uhr nach 1, 7 und 30 Tagen danebenliegt (95 % der Fälle).
„ideal“ kennt Phase und den mittleren Gang der letzten 24 h exakt; Änderungen nach dem Ausfall kann auch es nicht
vorhersehen.

| Szenario (95 % der Fälle) | ideal 1 / 7 / 30 Tage | **neu** 1 / 7 / 30 Tage | heute 1 / 7 / 30 Tage |
|---|---|---|---|
| stabil, NTP ±3 ms | 0 / 0 / 0 | **4 ms / 11 ms / 41 ms** | 22 ms / 127 ms / 526 ms |
| NTP ±10 ms | 0 / 0 / 0 | **21 ms / 104 ms / 386 ms** | 71 ms / 402 ms / 1,7 s |
| NTP ±20 ms | 0 / 0 / 0 | **77 ms / 431 ms / 1,8 s** | 140 ms / 802 ms / 3,4 s |
| NTP ±40 ms | 0 / 0 / 0 | **206 ms / 1,1 s / 4,6 s** | 281 ms / 1,6 s / 6,8 s |
| Tag/Nacht ±0,2 ppm | 0 / 0 / 0 | **5 ms / 12 ms / 42 ms** | 24 ms / 140 ms / 582 ms |
| Sprung +0,5 ppm (Heizung an) | 2 ms / 242 ms / 1,1 s | **20 ms / 263 ms / 1,1 s** | 24 ms / 244 ms / 1,4 s |
| Jahreszeit +1 ppm in 20 Tagen | 4 ms / 121 ms / 1,8 s | **15 ms / 163 ms / 1,8 s** | 22 ms / 201 ms / 2,0 s |
| Zufallsweg 0,1 ppm/√Tag | 13 ms / 174 ms / 859 ms | **24 ms / 204 ms / 925 ms** | 24 ms / 212 ms / 988 ms |
| 3 % Ausrutscher (50 ms–2 s) | 0 / 0 / 0 | **4 ms / 11 ms / 42 ms** | 1,0 s / 7,0 s / 44 s |
| Zeitquelle 2 Tage 0,9 s falsch (Testsitzung) | 0 / 0 / 0 | **896 ms / 893 ms / 41 ms** | 919 ms / 1,9 s / 526 ms |
| Zählersprung +50 ms | 50 / 50 / 50 ms | **46 ms / 66 ms / 86 ms** | 28 ms / 148 ms / 519 ms |
| Router-Neustart | 0 / 0 / – | **4 ms / 12 ms / –** | 22 ms / 125 ms / – |
| 6 Tage kein Internet | 0 / 0 / 0 | **4 ms / 12 ms / 41 ms** | 22 ms / 123 ms / 515 ms |
| Abgleich nur alle 12 h | 0 / 0 / 0 | **5 ms / 14 ms / 51 ms** | 12 ms / 55 ms / 219 ms |
| 120 Tage, alles gemischt | 4 ms / 54 ms / 461 ms | **10 ms / 64 ms / 490 ms** | 66 ms / 451 ms / 1,4 s |

Einordnung:
- **Stabiler Gang:** etwa 13-mal genauer als heute (30 Tage: 41 ms statt 526 ms).
- **Ausrutscher:** heute verdirbt ein einziger falscher NTP-Wert den Gang (44 s nach 30 Tagen), neu bleibt es bei 42 ms.
- **Gangänderungen:** gleich schnell oder schneller als heute, nahe an „ideal“.
- **Falsche Zeitquelle über Tage:** Solange die Lampe nur die falsche Zeit bekommt, ist auch ihre Uhr falsch (das kann
  kein Verfahren erkennen); danach ist der Gang sofort wieder richtig (41 ms nach 30 Tagen). Heute bleibt der Schaden
  im Gang hängen. Das ist genau der Fehler vom 26.11. (Test-NTP: −110 statt −5 ppm).
- Kein Szenario ist nennenswert schlechter als heute (größte Lücke: Sprung nach 7 Tagen 263 statt 244 ms).

## Ablauf je Router bei einem NTP-Snapshot

Messung: `z = Zählerstand − NTP-Zeit` (beides beim Empfang des Beacons). Zustand: Phase `φ`, Gang `d`,
Kovarianz `P` (2 × 2). Konstanten (aus der Simulation):

| Konstante | Wert | Bedeutung |
|---|---|---|
| `σ` (NTP) | 10 ms, fest | angenommene NTP-Unschärfe — großzügig: 3 ms angenommen bei echten 10 ms kippt der Filter, 10 ms angenommen kostet bei echten 1–3 ms fast nichts |
| `q` | 0,04 ppm/√Tag | wie schnell sich ein Gang von selbst ändern darf (Prozessrauschen) |
| `k` | 6 | Ausrutscher: Abweichung > 6 · √S |
| `κ`, `h` | 0,25, 3 | CUSUM für Gangänderungen |
| Öffnen bei Änderung | 0,5 ppm | so weit wird die Gang-Unsicherheit bei einem Alarm aufgeweitet |
| `G` | 3 | so viele Verwerfungen in Folge, dann wird neu aufgesetzt |
| plausibel | 200 ppm + 50 ms | was mehr Gang bedeuten würde, ist nie echt |

1. **Neustart:** Zähler kleiner als beim letzten Bezug → Phase neu, Gang und seine Unsicherheit bleiben (gleicher Quarz).
2. **Vorhersage:** `φ += d · Δt`, `P` wächst um das Prozessrauschen (Gang-Zufallsweg).
3. **Ausrutscher-Prüfung:** Innovation `ν = z − φ`, `S = P₀₀ + σ²`. Ist `|ν| > k·√S` oder unplausibel →
   verwerfen (Zustand bleibt). Die erste verworfene Abweichung wird gemerkt (Zeit, `ν`).
4. **Drei Verwerfungen in Folge** — was ist falsch?
   - Abweichung gleich geblieben (Zählersprung, dauerhaft falsche Zeitquelle) → nur die Phase neu, Gang bleibt.
   - Abweichung mit der Zeit gewachsen → der **Gang** ist falsch (z. B. aus einem Ausrutscher ganz am Anfang):
     neu aus dem Anstieg, Unsicherheit wieder offen. Ohne diese Unterscheidung blieb in der Simulation ein falscher
     Start-Gang (−54 statt −12 ppm) für immer hängen.
5. **Gangänderung (CUSUM):** Die normierten Innovationen `ν/√S` werden in beide Richtungen aufsummiert (abzüglich `κ`).
   Weichen sie dauerhaft in eine Richtung ab (Summe > `h`), hat sich der Gang geändert → Unsicherheit um 0,5 ppm
   öffnen, der Filter zieht in wenigen Abgleichen nach.
6. **Einrechnen:** übliches Kalman-Update. Der Bezug (Zählerstand + Uhrzeit) wird mit der **gefilterten** Phase
   gespeichert, nicht mit dem einzelnen NTP-Wert: Auch der Startpunkt des Fallbacks wird dadurch genauer.

Fallback (ohne NTP) bleibt im Kern gleich: Uhrzeit = Bezug + Zählerlauf mit Gang, Median über die Router. Neu
basierte Router (Generation > 0) bekommen nur eine neue Phase mit der Unsicherheit des Medians; Gang und dessen
Unsicherheit bleiben, es wird nichts „gemessen“.

## Gültigkeit und Genauigkeitstest

- **Ohne NTP noch gültig:** direkt aus dem Filter. Die vorhergesagte Unsicherheit eines Routers nach der Zeit `T` ist
  `√(P₀₀ + 2T·P₀₁ + T²·P₁₁ + q·T³/3)`; die Reichweite ist das `T`, bei dem das Doppelte (95 %) für den mittleren
  Router 15 s erreicht. Firmware liefert die Reichweite fertig (`reachS`), die Oberfläche zieht wie heute die Zeit
  seit dem letzten Snapshot ab.
- **Ehrlichkeitsprüfung:** Ob die Annahmen stimmen, zeigen die normierten Innovationen: Ihr Mittel von `ν²/S` über alle
  Router und Abgleiche sollte bei etwa 1 liegen. Liegt es deutlich darüber, rechnet das Modell zu optimistisch →
  Reichweite entsprechend kürzen. Wird im Anhang (`TsfCheck`) mit gespeichert.
- Der bisherige Genauigkeitstest (Vorhersage mit dem alten Gang) entfällt: Genau das ist die Innovation, und die
  wird jetzt bei jedem Abgleich geprüft.

## Speicher: 32 Byte je Router (unverändert)

Die ersten 16 Byte bleiben (Zählerstand 48 Bit, Kanal, Generation, Signal, Uhrzeit 40 Bit, Kennung 24 Bit) — sie
halten jetzt den gefilterten Bezug. Die zweiten 16 Byte neu:

| Feld | Größe | Inhalt |
|---|---|---|
| `drift_cppb` | 4 Byte | Gang in 0,01 ppb (±20 000 ppm) |
| `sd_phase`, `sd_drift` | je 2 Byte | Wurzel der Unsicherheit von Phase und Gang, logarithmisch kodiert (Schritt 0,03 %) |
| `rho` | 1 Byte | Korrelation Phase/Gang (× 127) |
| `cusum_p`, `cusum_n` | je 1 Byte | CUSUM-Summen (0,1er-Schritte) |
| `rej_t`, `rej_nu` | 2 + 2 Byte | erste verworfene Abweichung: Minuten seit Bezug, Abweichung in ms |
| `rej_n` | 1 Byte | verworfene in Folge |

Wegfall: Messpunkt (`rate_span`, `rate_dev_us`) und Gangverlauf (`drift_hist`). Die Oberfläche zeigt statt
„Messungen“ die Unsicherheit des Gangs (aus `p11`) — aussagekräftiger als drei Einzelwerte.

Formatwechsel → neuer NVS-Schlüssel `tsfData7`, die gelernte Liste beginnt neu (keine Migration in der Firmware).
Optional einmalig umrechnen: `scripts/lampe-tsf backup`, Python-Skript (Gang übernehmen, Unsicherheit 0,5 ppm),
`restore`.

Rechenaufwand: wenige Dutzend Gleitkomma-Operationen je Router und Abgleich; der ESP32-C3 hat keine FPU, `double`
in Software reicht trotzdem locker (unter 1 ms für 24 Router).

## Schritte

1. `lib/lamp_logic/tsf_math`: Kalman-Schritt als reine Funktion (Vorhersage, Prüfungen, Update, Kodierung der
   Felder), Reichweite aus `P`. Host-Tests (`test/native`) für die Szenarien der Simulation: stabil, Ausrutscher am
   Anfang, Zählersprung, Gangsprung, Neustart, falsche Zeitquelle über mehrere Abgleiche.
2. `lamp_model.h`: `TsfEntry` neu (`static_assert` 32 Byte), `TsfCheck` mit Reichweite und Ehrlichkeitswert;
   `store.cpp`: `tsfData7`.
3. `tsf_clock.cpp`: Snapshot ruft den Kalman-Schritt; Gruppen- und Doppel-Logik bleibt; Fallback setzt nur die Phase.
   Protokollzeilen: Ausrutscher verworfen, Phase neu, Gang neu, Gangänderung erkannt.
4. Oberfläche: „Ohne NTP noch gültig“ aus `reachS`; Spalten Gang (ppm, ms/Tag) und Unsicherheit statt „Messungen“.
   Doku (`tsf-uhrzeit.md` mit neuem Rechenbeispiel), CHANGELOG.
5. Simulation und Firmware abgleichen: dieselben Szenarien als Host-Test durch die C++-Funktion schicken und mit
   `test/sim/tsf_gang_sim.py` vergleichen.
6. Auf der Lampe mehrere Tage beobachten: Ehrlichkeitswert ≈ 1, keine Dauer-Alarme, Reichweite plausibel.

## Offene Punkte

- `q` = 0,04 ppm/√Tag ist eine Annahme. Die Ehrlichkeitsprüfung zeigt im Betrieb, ob sie zu den echten Routern passt;
  danach ggf. anpassen (eine Konstante).
- Falsche Zeitquelle über längere Zeit (z. B. Testsitzung mit dem NTP des Adapters) wird als Zählersprung behandelt
  und nach der Rückkehr wieder korrigiert. Die Hardware-Tests sichern die Liste ohnehin vor dem ersten Test
  (`reset_lamp_at_exit`), damit nichts davon hängen bleibt.
