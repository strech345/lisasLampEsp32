# Lizas Lampe (ESP32-C3)

Smarte Nachttischlampe mit Wecker, Gute-Nacht-Modus und Weboberfläche über einen eigenen WLAN-Hotspot.

- **Drehknopf:** Helligkeit in 8 Stufen, gedrückt halten + drehen = Szene wechseln, kurzer Druck =
  Gute Nacht / Wecker aus, 2 s halten = Hotspot
- **Szenen:** bis zu 6 Kombinationen aus Lichtfarbe und Animation (z. B. Kerze mit Flammen-Effekt)
- **Wecker:** bis zu 16 Wecker — wöchentlich (Wochentag) oder als einmaliger Termin (Datum); Licht wird langsam heller
- **Uhrzeit:** NTP über das Heim-WLAN, ohne Internet per WLAN-Beacons (TSF) oder UKW-RDS
- **Stromsparen:** Deep Sleep, wenn die Lampe aus ist; wacht rechtzeitig vor dem Wecker auf

## Dokumentation

| Thema | Datei |
|---|---|
| Bedienung (Drehknopf, Tasten, Status-LED) | [doc/bedienung.md](doc/bedienung.md) |
| Lampenzustände und Übergänge | [doc/zustaende.md](doc/zustaende.md) |
| Hardware und GPIO-Belegung | [doc/hardware.md](doc/hardware.md) |
| Lautsprecher: Tonausgabe, Lautstärke, Ausschluss RDS | [doc/audio.md](doc/audio.md) |
| WLAN, NTP, TSF- und RDS-Uhrzeit | [doc/wlan-und-zeit.md](doc/wlan-und-zeit.md) |
| TSF-Uhrzeit ohne Internet (mit Rechenbeispiel) | [doc/tsf-uhrzeit.md](doc/tsf-uhrzeit.md) |
| Architektur, Threads, HTTP-API | [doc/architektur.md](doc/architektur.md) |
| Bauen, Aufspielen, UI-Entwicklung | [doc/build-und-deploy.md](doc/build-und-deploy.md) |
| Test-Adapter ESP32-C6 (Pinbelegung, serielles Log, Hardware-Tests) | [doc/testrig.md](doc/testrig.md) |
| Änderungen | [CHANGELOG.md](CHANGELOG.md) |

## Hotspot und Zugangsdaten

| | Standardwert |
|---|---|
| **WLAN-Name (SSID)** | `Lampe-XXXX` (XXXX = letzte 4 Hex-Stellen der MAC) bzw. der Name aus der eigenen `secrets.h` (z. B. `Lizas-Lamp`) |
| **WLAN-Passwort** | **`Erdmaennchen`** |
| Weboberfläche | http://4.3.2.1 (öffnet sich als Captive Portal meist automatisch) |

- Der Hotspot startet **nur per langem Druck auf den Drehknopf** (2 s halten, ohne zu drehen) und geht wieder aus, sobald 1 Minute kein Gerät verbunden ist **oder** 10 Minuten lang niemand die Weboberfläche bedient hat (auch wenn ein Handy noch verbunden ist). Beim Einschalten verbindet sich die Lampe nur mit dem Heim-WLAN (falls eingetragen), ohne Hotspot.
- **Ersteinrichtung:** Lampe einschalten, Drehknopf 2 s gedrückt halten, mit dem Hotspot der Lampe (`Lampe-XXXX` bzw. eigener Name) verbinden, unter **Einstellungen → WLAN** das Heim-WLAN eintragen.
- Das Passwort ist bewusst ohne Umlaut geschrieben („ae“ statt „ä“): WPA2 erlaubt nur ASCII-Zeichen, Umlaute funktionieren auf vielen Handys nicht.
- Name und Passwort lassen sich in der Weboberfläche unter **Einstellungen → WLAN** ändern (Passwort 8–63 Zeichen; Feld leeren = offener Hotspot).
- Der Standardwert gilt nach der Erstinstallation und nach einem **Werksreset**. Geräte, die schon vorher eingerichtet waren, behalten ihre gespeicherten Einstellungen (bisher: offener Hotspot ohne Passwort).
- Passwort vergessen → Werksreset: In der Weboberfläche unter **Einstellungen → System** oder per **Boot-Taste** (siehe [doc/bedienung.md](doc/bedienung.md)).

### Eigene Standard-Zugangsdaten (`include/secrets.h`)

Die oben genannten Standardwerte stammen aus [include/secrets.example.h](include/secrets.example.h).
Für eigene Werte, z. B. das Heim-WLAN, damit die Lampe es nach einem Werksreset sofort wieder kennt:

```bash
cp include/secrets.example.h include/secrets.h
```

Dann `include/secrets.h` bearbeiten. Die Datei steht in `.gitignore` und wird nie eingecheckt. Fehlt sie,
wird automatisch die Vorlage verwendet. Außer den Zugangsdaten stehen dort auch der **Name der Lampe**
(`SECRET_LAMP_NAME`) und die **Party-Tage** (`SECRET_CELEBRATIONS`, `{Monat, Tag}`, höchstens 8). Ungültige Werte (Passwort nicht leer und kürzer als 8 Zeichen,
SSID länger als 32 Zeichen) brechen den Build mit einer Fehlermeldung ab.

> Wer `SECRET_AP_PASSWORD` ändert, sollte die Tabelle oben für sich nicht mehr als gültig ansehen. Sie
> beschreibt die Werte der Vorlage.

## Bauen und Aufspielen

Einmalig die rechnerspezifischen Ports eintragen (gitignored):

```bash
cp platformio_override.example.ini platformio_override.ini   # dann upload_port/monitor_port anpassen
```

Ohne diese Datei sucht PlatformIO den Port selbst.

```bash
./build.sh all      # UI bauen + Firmware kompilieren
./deploy.sh         # UI + Firmware bauen und beides (LittleFS + Firmware) auf das Gerät laden
```

Weitere Details, Mock-Modus und UI-Entwicklung: [doc/build-und-deploy.md](doc/build-und-deploy.md).

## TODO

- **Einstellungen bei Firmware-Updates erhalten:** Ändert sich durch ein Update die Größe von
  `LightConfig`, `AlarmConfig` oder `SystemSettings` (`include/types.h`, `lamp_model.h`), werden beim nächsten Start **alle Einstellungen
  inkl. WLAN-Zugangsdaten und Hotspot-Passwort auf Standard zurückgesetzt** (`ensureStructExists` in
  `src/store.cpp`). Lösung: Versionsfeld in den gespeicherten Strukturen + Migration alter Versionen.
  Bis dahin: nach Updates, die diese Strukturen ändern, die Lampe neu einrichten.
- **Warn- und Fehleranzeige über die Lampe neu durchdenken:** Bisher färbt die Lampe bei Systemwarnungen
  das ganze Licht dauerhaft ein (`LAMP_STATE_SYS_WARNING` gelb = Zeitquelle zu alt, `LAMP_STATE_SYS_ERROR`
  rot = Uhr nie gestellt; `src/lamp_state.cpp`). Probleme: Das „Gelb“ `0x00FFFF00` wirkt auf dem
  GRBW-Streifen grün, und die Lampe ist als Licht dann nicht mehr nutzbar — z. B. nach einem Werksreset
  ohne erreichbares Heimnetz schon 30 min nach dem Start. Offen: welche Zustände überhaupt angezeigt werden
  sollen, wie (Farbe, kurzes Aufblitzen, nur Status-LED, nur in der Weboberfläche), wie Warnung und Fehler
  zu unterscheiden sind und wie man sie quittiert.

### Mögliche TODOs

Auffällig, aber kein klarer Fall — erst angehen, wenn es einen Anlass gibt:

- **Uhrzeit alle 30 min in den NVS** (`updateTelemetryWiFiStatus()` in `src/wifi_controller.cpp`): Bei wacher,
  per NTP gestellter Lampe wird die Zeit alle 30 min gesichert. Nach einem Neustart hilft der Wert nur begrenzt
  (die Zeit, die die Lampe aus war, fehlt ohnehin), er schont aber die Uhr nach Abstürzen. Weniger
  Flash-Schreibzugriffe wären möglich, wenn man nur vor Neustart/Deep Sleep sichert.
- **Quarz fällt während des Betriebs aus** (kalte Lötstelle): Die Firmware prüft ihn nur beim Start. Bleibt er
  im Deep Sleep stehen, läuft der Weck-Timer nicht weiter — die Lampe wacht dann nur noch per Taster auf (kein
  Wecker). Der ESP32-C3 hat einen XTAL32K-Watchdog, der automatisch auf den RC-Oszillator umschalten kann
  (`RTC_CNTL_XTAL32K_AUTO_BACKUP`); bisher nicht genutzt.

## Entwicklung

- Serielles Log: standardmäßig über UART0/TX = GPIO21, 115200 Baud, mitgelesen vom Test-Adapter:
  `rig up && rig log -f --src uart0` (siehe [doc/testrig.md](doc/testrig.md)). Umstellbar auf USB unter
  Einstellungen → System, dann `pio device monitor` über den USB-Port der Lampe.
  Bei Problemen mit dem Wiederverbinden hilft die VS-Code-Erweiterung
  [Serial Monitor](https://marketplace.visualstudio.com/items?itemName=ms-vscode.vscode-serial-monitor).
- Kommentare und Doku sind auf Deutsch. Pins nur in `include/pins.h`, Zugangsdaten nur in
  `include/secrets.h`. Web-Handler führen nichts selbst aus, sondern legen Aufträge für `loop()` ab
  (siehe [doc/architektur.md](doc/architektur.md)).
