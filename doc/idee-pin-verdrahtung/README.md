# Idee: Pins frei zuweisen (Pin-Verdrahtung)

_Stand: Dezember 2026 · Status: Entwurf, nichts davon ist in Firmware oder Weboberfläche umgesetzt_

In der Weboberfläche soll man selbst festlegen, an welchem GPIO des ESP32-C3 welcher Anschluss eines Moduls
hängt. Die Firmware übernimmt diese Belegung beim nächsten Start statt der festen Werte aus
[`include/pins.h`](../../include/pins.h). Die Werte aus `pins.h` bleiben die **Standardbelegung**.

Dieser Ordner enthält alles, damit eine andere KI (oder ein Mensch) die Idee später umsetzen kann. Alle
Festlegungen stammen aus einer längeren Abstimmung mit der Nutzerin.

## Dateien

| Datei | Inhalt |
|---|---|
| [`prototyp.html`](prototyp.html) | Lauffähiger, klickbarer Entwurf. Im Browser öffnen, kein Server und kein Build nötig. Nur HTML, CSS und JavaScript, keine Bibliothek (nur Schriften von Google Fonts, ohne Netz fallen sie auf Systemschriften zurück). |
| `README.md` | Diese Datei: Bedienkonzept, Regeln, Module, Darstellung, Entscheidungen |
| [`umsetzungsplan.md`](umsetzungsplan.md) | Plan für Firmware, API und Svelte-Oberfläche mit Codestellen und Reihenfolge |

Der Entwurf ist auch als Artifact veröffentlicht (privat, nur für die Besitzerin sichtbar):
<https://claude.ai/artifact/Mw4sTDkvCeQxNJD2pg1hWn> (Version 16 entspricht `prototyp.html`).

## Bedienkonzept (ohne Menüs)

Alles passiert direkt in einer Grafik. Es gibt **keine** Seitenleiste, kein Bottom-Sheet und keine Auswahllisten.
Das war ein bewusster Schritt weg von einer früheren Fassung mit Inspektor.

| Aktion | Wirkung |
|---|---|
| **Farbbalken** links im Modulkopf antippen | Modul aktivieren bzw. deaktivieren. Aktiv = Balken gefüllt in Modulfarbe, inaktiv = nur grauer Umriss. |
| **Modulname** antippen | Modul nur auf- bzw. zuklappen (▾/▸). Ändert nichts am Aktiv-Zustand. |
| Von Punkt zu Punkt **ziehen** | Verbindet einen Modulanschluss mit einem Pin der Platine (beide Richtungen möglich). |
| Zwei Punkte nacheinander **antippen** | Gleiche Wirkung wie Ziehen; zuverlässiger am Handy. Der erste Punkt bleibt markiert, bis der zweite getippt wird. Erneutes Antippen des ersten Punkts hebt die Auswahl auf. |
| **Linie** antippen | Löscht die Leitung. Im Toast erscheint 4,5 s lang „Rückgängig“. |
| Esc oder Tipp ins Leere | Hebt eine begonnene Auswahl auf. |
| „Draufsicht“ / „Unterseite“ | Blickrichtung auf die Platine; die Stiftleisten werden gespiegelt. |
| Gelber Chip „n Hinweise“ | Antippen zeigt die Hinweise nacheinander als Toast. |
| ↺ Zurücksetzen / Speichern (oben rechts) | Standardbelegung laden (mit Rückgängig) bzw. speichern. Speichern zeigt die Zahl der Änderungen. |

Während eine Auswahl läuft, werden gültige Gegenstellen **grün umrandet**, ungültige blass. Nach dem Loslassen
bleibt **nichts** hervorgehoben (ausdrücklicher Wunsch).

### Aktiv und gesperrt

- **Aktives Modul = gesperrt.** Seine Leitungen lassen sich weder löschen noch umstecken; ein Versuch zeigt
  „… ist aktiv – zum Ändern erst über den Farbbalken deaktivieren“. Zum Ändern also erst deaktivieren.
- **Aktivieren** geht nur, wenn **alle** Anschlüsse des Moduls verbunden sind und jede Verbindung gültig ist.
  Sonst klappt das Modul auf und ein Toast nennt die offenen bzw. falschen Anschlüsse.
- Inaktive Module darf man verdrahten. Ihre Leitungen sind blasser (Deckkraft 0,4), Hinweise zu ihnen erscheinen nicht.
- Leitungen inaktiver Module **belegen ihren GPIO trotzdem** (kein Pin wird je doppelt belegt).
- Zugeklappte Module zeigen nur die Kopfzeile; ihre Leitungen laufen gebündelt aus der Kopfzeile heraus.

## Regeln

### Harte Sperren (nur diese)

1. **GND ist fest** an GND verdrahtet und lässt sich weder ziehen, löschen noch antippen. Auch das GND-Pad ist nicht wählbar.
2. **Quarz** nur an seinen festen Pin: XP → G0, XN → G1.
3. **Datenleitungen** nur an GPIOs, nicht an 5V/3V3/GND.
   _Eigene Entscheidung im Entwurf; die Nutzerin hatte „Daten wie VCC an jeden Punkt“ geschrieben. Bei Bedarf freigeben._
4. **VCC** darf an 5V, 3V3 oder einen freien GPIO (z. B. RDA5807M-VCC an G7, per GPIO geschaltet).
5. **Ein GPIO trägt höchstens eine Leitung** – egal welches Modul, auch nicht RDS und Lautsprecher gemeinsam.
   5V und 3V3 dürfen mehrere VCC-Leitungen tragen.
6. Aktives Modul ist gesperrt (siehe oben).

### Hinweise (erlaubt, aber angezeigt)

| Fall | Hinweistext |
|---|---|
| CLK oder SW nicht an G0–G5 | „… weckt nur an G0–G5 aus dem Tiefschlaf“ |
| G8 | „Die blaue Status-LED hängt an G8 mit dran“ |
| G9 | „Der Boot-Taster hängt an G9 mit dran“ |
| G2 | „G2 beim Einschalten nicht auf LOW ziehen“ (Strapping-Pin) |
| G18/G19 | „USB-Log und Aufspielen per USB fallen weg“ |
| UART-TX nicht an G21 | „Startmeldungen des Chips kommen weiter auf G21“ |
| 3,3-V-Modul (KY-040, RDA5807M) an 5V | „… an 5 V legt mehr als 3,3 V an die GPIOs“ |
| 5-V-Modul (WS2812B, MAX98357A) an 3V3 | „… läuft an 3,3 V schlechter“ |

Hinweise erscheinen im Chip oben und als Toast direkt nach dem Verbinden. Es gibt **keine** gelben Ringe an den
Leitungsenden mehr (wurden als „hängende Hervorhebung“ empfunden und entfernt).

## Module, Anschlüsse und Standardbelegung

Anschlüsse vom Typ VCC heißen immer **VCC** (nicht „+“, „5V“ oder „VIN“). Bauteile erscheinen klein und grau
links in der Zeile des Anschlusses (Tooltip mit Erklärung); die Module werden dadurch nicht größer.

| Modul | Kurzbeschreibung (mobil) | Anschluss | Standard | Typ | Zusatzbauteil |
|---|---|---|---|---|---|
| RDA5807M (aktiv) | UKW-Radio, RDS-Uhr | SDA | G5 | Daten | `R 4,7k ↑3V3` (Pullup) |
| | | SCL | G6 | Daten | `R 4,7k ↑3V3` (Pullup) |
| | | VCC | G7 | VCC (per GPIO geschaltet) | – |
| | | GND | GND | fest | – |
| MAX98357A (inaktiv, zugeklappt) | Verstärker für Töne | BCLK | offen | Daten | `R 100k ↓GND` |
| | | LRC | offen | Daten | – |
| | | DIN | offen | Daten | `R 100k ↓GND` |
| | | VCC | 5V | VCC | `C 1000µ ↓GND` (Elko 470–1000 µF am Modul) |
| | | GND | GND | fest | – |
| WS2812B (aktiv) | Licht der Lampe | DIN | G10 | Daten | `R 330 Ω` (300–500 Ω in Reihe, am GPIO) |
| | | VCC | 5V | VCC | – |
| | | GND | GND | fest | – |
| Serielle Schnittstelle / „UART0“ (aktiv) | Log, Test-Adapter | TX | G21 | Daten | – |
| | | RX | G20 | Daten | – |
| KY-040 (aktiv) | Drehknopf + Taster | CLK | G4 | Daten, weckt | – (Pullups auf dem Modul) |
| | | SW | G3 | Daten, weckt | – |
| | | DT | G2 | Daten | – |
| | | VCC | 3V3 | VCC | – |
| | | GND | GND | fest | – |
| 32-kHz-Quarz (aktiv) | Uhr im Tiefschlaf | XN | G1 (fest) | Quarz | `C1 ↓GND` (Wert laut Datenblatt des Quarzes) |
| | | XP | G0 (fest) | Quarz | `C2 ↓GND` |
| | | GND | GND | fest | – |

Der MAX98357A startet mit offenen Datenleitungen, weil G5–G7 dem RDA5807M gehören und kein GPIO doppelt belegt
sein darf. Quelle der Bauteile: [`doc/hardware.md`](../hardware.md); Quarz: Espressif-Checkliste
<https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c3/schematic-checklist.html>
(Lastkondensatoren laut Quarz, ESR ≤ 70 kΩ, Parallelwiderstand 5–10 MΩ „in der Regel nicht nötig“).

Status-LED (G8) und Boot-Taster (G9) sind fest auf der Platine verdrahtet und erscheinen nicht als Modul,
nur als Kennzeichnung „LED“/„BOOT“ an den Pins. Der Boot-Taster bleibt immer an G9 und ist das
**Sicherheitsnetz**: 10 s halten setzt alle Einstellungen und damit auch die Pinbelegung zurück.

## Darstellung der Platine (ESP32-C3 Super Mini)

- Stiftleisten von oben nach unten, USB-Buchse oben (wie in `doc/hardware.md`):
  - linke Leiste (Draufsicht): G5, G6, G7, G8, G9, G10, G20, G21
  - rechte Leiste (Draufsicht): 5V, GND, 3V3, G4, G3, G2, G1, G0
  - USB-Pads G18 (D−) und G19 (D+) als eigene Gruppe oben. **Unbekannt:** auf welcher Seite D− und D+ physisch
    liegen; im Entwurf G18 links angenommen.
- **Unterseite** spiegelt links und rechts (auch die Reihenfolge der USB-Pads). Am Desktop wechseln dann auch die
  Module die Seite, damit die Leitungen kurz bleiben.
- **USB-Buchse:** in der Draufsicht eine schlichte graue Fläche **auf** der Platine, die oben ein Stück übersteht
  (kein schwarzer Schlitz). In der Unterseite liegt sie **hinter** der Platine und schaut oben heraus.
- Pin-Kennzeichnungen (RTC, LED, BOOT, D−, D+, RX, TX) alle im **selben Grau**. RTC markiert G0–G5
  (können aus dem Tiefschlaf wecken).
- GPIO-Pads gold und rund, Versorgungspads (5V, GND, 3V3) grau und eckig.

### Desktop (ab 760 px Breite der Fläche)

- Platine in der Mitte, Module links (RDA5807M, MAX98357A, WS2812B, UART0) und rechts (KY-040, Quarz).
- Leitungen auf derselben Seite als weiche S-Kurve; zur anderen Seite der Platine laufen sie mit runden Ecken
  oben oder unten um die Platine herum (eigene „Spuren“ mit 6 px Abstand).
- Platine so hoch wie die höchste Modulspalte; der Pin-Abstand streckt sich mit (mindestens 22 px).
- Modulkarten 170 px breit; Zeilen zeigen links Bauteil oder Kurzbeschreibung des Anschlusses.
- Der ganze Plan passt immer auf den Bildschirm (`max-height: calc(100dvh - 150px)`).

### Handy (unter 760 px)

- Platine als schmale Pin-Leiste rechts, gruppiert in **USB-Pads**, **Links**, **Rechts** – jede Gruppe mit
  kleinem Quadrat-Symbol, dessen obere, linke bzw. rechte Hälfte gefüllt ist (als SVG gezeichnet, keine
  Unicode-Zeichen, weil die Ersatzschriften uneinheitlich sind).
- Module links gestapelt, höchstens 140 px breit, sortiert nach der Lage ihrer Standard-Pins (weniger Kreuzungen).
- Unter dem Modulnamen eine **Kurzbeschreibung des Moduls**; in den Zeilen links **keine** GPIO-Namen (wären doppelt),
  nur Bauteile.
- Pin-Leiste so hoch wie der Modulstapel, Abstand streckt sich mit (mindestens 20 px).
- Ausgangszustand passt bei 375 × 812 genau ohne Scrollen auf den Bildschirm.
- Der Plan selbst hat `touch-action: none`, damit Scrollen keine Ziehbewegung abbricht; `pointercancel` räumt auf.

## Entscheidungen der Nutzerin (Reihenfolge der Abstimmung)

Damit spätere Änderungen nichts davon versehentlich zurückdrehen:

1. Grafik mit allen Modulen und Pins, Leitungen hübsch als Kanten, frei wählbar, muss am Handy funktionieren.
2. USB-Pins G18/G19 nutzbar; mobil Pins rechts mit Trennung linke/rechte Seite; Umschalter Draufsicht/Unterseite;
   5V/GND aufnehmen; RX und TX.
3. Pin-Abstände so gering wie möglich, alles in einer Ansicht, keine Übersicht unten, Speichern/Zurücksetzen oben.
4. Mobil links Kurzbeschreibung statt GPIO-Namen; Platine nutzt die volle Höhe der Module, Pin-Abstände passen sich an.
5. USB in der Draufsicht oben überstehend andeuten; in der Unterseite wie zuvor; kein schwarzer Balken in der Buchse.
6. Module schmaler.
7. **Keine Menüs:** Name klappt, Linie antippen löscht, Ziehen verbindet; alle Stromanschlüsse heißen VCC;
   keine gestrichelten Trennlinien in Modulen; alles erlauben bis auf wenige Ausnahmen; Daten nie doppelt.
8. GND fest; Quarz bekommt GND; Bauteile bei allen Modulen in der Zeile, aufgeräumt, Modulgröße unverändert
   (eine Schaltungsskizze im Quarz wurde wieder entfernt).
9. Öffnen (Name) und Aktivieren (Farbbalken) trennen; Aktivieren nur wenn alle Pins verbunden.
10. Nach dem Loslassen nichts hervorgehoben; RTC im gleichen Grau; Symbol auch vor „USB-Pads“.
11. Vor dem Ändern von Kabeln muss das Modul deaktiviert werden; Aktivieren nur bei gültiger Verdrahtung.

## Offene Punkte

- **Hardware-Prüfung beim Aktivieren** („Kabel richtig angeschlossen“): Der Entwurf prüft nur die Belegung.
  Die Firmware könnte teilweise prüfen: RDA5807M per I²C-Anfrage, Quarz per Frequenzmessung („Quarz suchen“),
  KY-040 eingeschränkt über Ruhepegel. WS2812B und MAX98357A sind nicht erkennbar. Noch nicht entschieden.
- Seite von D− und D+ auf der Platine (siehe oben).
- Datenleitungen an 5V/3V3 sind gesperrt (eigene Entscheidung, siehe Regel 3).
- UART: Der ESP32-C3 kann UART0 über die GPIO-Matrix frei legen; fest sind nur die ROM-Startmeldungen und der
  Download-Modus auf G20/G21. Deshalb erlaubt, aber mit Hinweis.
- Echtes Ziehen mit dem Finger wurde nur per Skript simuliert, nicht auf einem Gerät getestet.

## Größe

Der Prototyp ist unminifiziert 38 KB groß (gzip 13 KB, davon JavaScript ≈ 10 KB). Als Svelte-Komponente in der
bestehenden Oberfläche geschätzt +6–9 KB gzip (heute `data/app.js.gzip` ≈ 72 KB). Bibliotheken wie jsPlumb,
Svelte Flow oder D3 sind nicht nötig.
