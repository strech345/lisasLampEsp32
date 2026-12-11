# Lampenzustände

_Stand: November 2026 · Code: `src/lamp_state.cpp`, Enum `LampState` in `include/types.h`_

---

## Zustände

| Zustand | Wert | Bedeutung | LEDs beim Eintritt |
|---|---|---|---|
| `LAMP_STATE_DEFAULT` | 0 | Normalbetrieb | Nutzerfarbe, -animation und -helligkeit (0 = aus) |
| `LAMP_STATE_ALARM` | 1 | Wecker läuft | Nutzerfarbe; Helligkeit nach `alarmLightCurve` über die Weckdauer (level_curve.cpp) |
| `LAMP_STATE_GOOD_NIGHT` | 2 | Einschlafen | Nutzerfarbe; Helligkeit nach `goodNightLightCurve` über die Dauer, höchstens die Nutzer-Helligkeit |
| `LAMP_STATE_ERROR` | 3 | kurzer Hinweis: Fehler | rot |
| `LAMP_STATE_SUCCESS` | 4 | kurzer Hinweis: OK | grün |
| `LAMP_STATE_WARNING` | 5 | kurzer Hinweis: Warnung | gelb |
| `LAMP_STATE_SLEEP` | 6 | Lampe aus, bis zur Bedienung | aus |
| `LAMP_STATE_CELEBRATION` | 7 | Feier-Modus | Regenbogen, Helligkeit 7 |
| `LAMP_STATE_SYS_ERROR` | 8 | Systemfehler: keine gültige Uhrzeit | ganze Lampe rot, Nutzer-Helligkeit |
| `LAMP_STATE_SYS_WARNING` | 9 | Systemwarnung: Zeit veraltet | ganze Lampe gelb, Nutzer-Helligkeit |
| `LAMP_STATE_AP_WAITING` | 10 | Hotspot per langem Druck an (oder Lampe sucht danach noch den Router), in dieser Sitzung noch nie ein Gerät verbunden | blauer Komet (läuft von vorn nach hinten, Schweif wird dunkler), Stufe 5 |

**Klang** (Lautsprecher an, `src/audio_control.cpp`), nach dem **Grundzustand** (bei Hinweis oder Hotspot-Animation der
Zustand davor, `getBaseLampState()` — Überlagerungen unterbrechen den Klang nicht), Vorrang von oben nach unten:

| Grundzustand | Klang |
|---|---|
| Wecker | `alarmScene.sound`: 2 s ein, Lautstärke nach `alarmCurve` über die Weckdauer; gestoppt → 1,5 s aus; keine Ansage zu Beginn, mit `getupEnabled` bei 25 %, 50 %, 75 % der Weckdauer `aufstehen`, `aufstehen2`, `aufstehen3` (je + Uhrzeit), alle 15 min die Uhrzeit; Ansagen folgen der Kurve, um `voiceBoost` verschoben |
| Gute Nacht | `goodNightScene.sound`: 2 s ein, Lautstärke nach `goodNightCurve` über die Gute-Nacht-Dauer (Ende 0 = bis zur Stille); zu Beginn Ansage `nacht` als Rückmeldung mit der Lautstärke der Szenen (`volume`, um `voiceBoost` verschoben), unabhängig von Kurve und Einblenden |
| Normalbetrieb, Systemwarnung, Systemfehler (Helligkeit > 0) | Klang der aktiven Szene mit `volume`, 2 s ein; Licht aus → 1,5 s aus |
| Feier-Modus, Sleep | keiner |

Kurze Hinweise nutzen die Nutzer-Helligkeit, bei ausgeschalteter Lampe Stufe 7 (damit sie sichtbar sind),
und werden wie Systemwarnungen immer statisch angezeigt (ohne „Atmen“).
Wecker- und Gute-Nacht-Helligkeit werden alle 100 ms in 1/256-Stufen nachgeführt (`curveFineAt`, `levelFineToPwm` in `level_curve.cpp`; ganze Stufen wie bisher, dazwischen geometrisch, die Boost-Farbe von Stufe 7 wird ab Stufe 6 eingemischt) — ohne sichtbare Sprünge. Helligkeit und Farbe setzen eine laufende Animation nicht zurück; dieselbe Animation erneut anzuwenden lässt sie weiterlaufen.

---

## Priorität (`checkLampState()`)

```
1. Kurzer Hinweis      — merkt sich den Zustand davor und stellt ihn danach wieder her
2. Hotspot wartet      — ebenso; Vorrang vor dem Wecker (per Bedienung ausgelöst), der im
                         Hintergrund weiterläuft
3. Wecker              — endet der Wecker → Sleep
4. Gute Nacht          — endet die Dauer → Sleep
5. Feier-Modus
6. Sleep               — bleibt, bis die Lampe bedient wird
7. Systemwarnung       — nur wenn „Warnungen“ an UND Helligkeit > 0
8. Normalbetrieb
```

Eine ausgeschaltete Lampe (Sleep oder Helligkeit 0) wird nie durch eine Systemwarnung eingeschaltet.
Ein Hinweis (z. B. beim Speichern oder langen Tastendruck) unterbricht einen Zustand nur kurz: Aus Sleep
wird danach wieder Sleep.

---

## Übergänge

| Ereignis | Neuer Zustand | Ort |
|---|---|---|
| Aufwecken per Taster/Drehen (der Weck-Druck selbst löst keinen Klick aus) | Normalbetrieb, Helligkeit 1 | `main.cpp`, `button.cpp` |
| Aufwecken per Timer | Sleep | `main.cpp` |
| Wecker-Zeit erreicht (Wochentag bzw. Datum passt, bis 10 min verspätet, gültige Uhrzeit; Weckzeit in der übersprungenen Stunde der Sommerzeit-Umstellung → um 3:00) | Wecker | `alarm.cpp` |
| Wecker-Dauer abgelaufen | Sleep | `lamp_state.cpp` |
| Kurzer Druck im Normalbetrieb | Gute Nacht | `lamp_state.cpp` (`onShortPress`) |
| Gute-Nacht-Dauer abgelaufen | Sleep | `good_night.cpp` |
| Feiertag ab 7:00 | Feier-Modus | `celebration.cpp` |
| `startAlert(…)` | Hinweis | `alerts.cpp` |
| Hinweis abgelaufen oder kurzer Druck | Zustand vor dem Hinweis | `lamp_state.cpp` |
| Warnungen an, Lampe an, Uhrzeit vor 2020 | Systemfehler | `lamp_state.cpp` |
| Warnungen an, Lampe an, letzte Zeitquelle > 24 h (bzw. 30 min nach dem Einschalten keine; Zeitpunkte im RTC-Speicher) | Systemwarnung | `lamp_state.cpp` |

Eine Konfigurationsänderung über die Weboberfläche beendet einen laufenden Wecker nur, wenn genau dieser
Wecker deaktiviert oder zeitlich geändert wurde.

Jeder Wecker feuert pro Tag nur einmal. Der Auslösetag liegt im RTC-Speicher und übersteht Deep Sleep,
Neustart und Absturz (nicht aber einen Stromausfall): Ein gestoppter Wecker startet also nicht erneut, wenn
die Lampe innerhalb des 10-min-Nachlauffensters aufgeweckt wird. Ebenso merkt sich der Feier-Modus den
Starttag im RTC-Speicher: Wurde er für heute beendet, startet ihn auch ein späteres Aufwachen (z. B. der
Timer-Wakeup für den Zeitabgleich) nicht erneut.

---

## Bedienung je Zustand

| Zustand | Kurzer Druck | Drehen |
|---|---|---|
| Normalbetrieb | → Gute Nacht (grüner Blitz) | Helligkeit ändern |
| Sleep | → Normalbetrieb (kein Blitz) | → Normalbetrieb mit neuer Helligkeit |
| Wecker | Wecker stoppen → Normalbetrieb (roter Blitz) | Helligkeit (wird vom Weckverlauf überschrieben) |
| Gute Nacht | beenden → Normalbetrieb (roter Blitz) | beenden → Normalbetrieb mit neuer Helligkeit |
| Feier-Modus | für heute beenden → Normalbetrieb (roter Blitz) | Helligkeit ändern |
| Hinweis | Hinweis beenden → vorheriger Zustand | Helligkeit ändern |
| Hotspot wartet | Hotspot abbrechen → vorheriger Zustand (sonst keine Aktion) | Hotspot abbrechen + Helligkeit ändern |
| Systemwarnung/-fehler | → Gute Nacht | → Normalbetrieb mit neuer Helligkeit |

Ein Blitz (200 ms, mindestens Stufe 6) hält die laufende Animation nur an; danach läuft sie an derselben Stelle
mit der Helligkeit der aktuellen Stufe weiter. Die Helligkeit steht allein als Stufe in `led.cpp` und wird nie
aus der LED-Bibliothek zurückgelesen (deren `getBrightness()` liefert 1 zu wenig).

Gedrückt halten + drehen wechselt in jedem Zustand das Szene (siehe [bedienung.md](bedienung.md)).
Langer Druck (2 s, ohne Drehen) schaltet in jedem Zustand das WLAN mit Hotspot ein (ohne Blitz gleich der
blaue Komet bis sich zum ersten Mal ein Gerät verbindet, am Hotspot oder über das Heimnetz; geht es wieder, bleibt
der Hotspot noch 1 min an, aber ohne Komet. Andere Hotspot-Starts — Update-Neustart, Befehlszeile — zeigen keinen). Läuft das WLAN schon, zeigt ein langer Druck den Kometen 2,4 s als Bestätigung (`isWifiConfirmActive()`; Drücken/Drehen beendet nur ihn, nicht das WLAN) und setzt die Hotspot-Laufzeit zurück. „Hotspot abbrechen“ schaltet auch den
Heimnetz-Zugang aus; nur ein Zeitabgleich, der schon vor dem langen Druck lief, darf noch fertig werden.
