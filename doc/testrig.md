# Test-Adapter (ESP32-C6 Super Mini)

Ein ESP32-C6 Super Mini hängt per USB am PC und ist mit den Pins der Lampe verbunden. Er kann
Taster drücken, den Drehgeber drehen, Status-LED und RDS-Strom mitlesen, das serielle Log der Lampe
aufzeichnen und sich in ihren Hotspot einwählen. Damit lassen sich Hardware-Tests automatisieren.

Firmware des Adapters und Kommandozeile `rig` liegen im eigenen, lampenunabhängigen Projekt
`~/repos/esp-testrig` (Bedienung und Protokoll siehe dort). Hier steht nur, wie es **an der Lampe**
eingesetzt wird.

![ESP32-C6 Super Mini mit Belegung für die Lampe](esp32c6supermini-testrig.svg)

> Die Zeichnung zeigt die Bauteilseite mit USB-C oben. Maßgeblich beim Verdrahten ist die
> **GPIO-Beschriftung auf der Platine**: Bei manchen Nachbauten sind die Seiten vertauscht.

## Belegung aller Pins

**Linke Stiftleiste** (von USB-C aus)

| C6-Pin | Verbunden mit Lampe (C3) | Signal in `rig.toml` | Richtung | Anmerkung |
|---|---|---|:---:|---|
| TX (GPIO16) | — | — | | frei (UART0 des C6) |
| RX (GPIO17) | — | — | | frei (UART0 des C6) |
| GPIO0 | GPIO3 | `encoder_sw` | C6 → C3 | Drehknopf-Taster, gedrückt = LOW |
| GPIO1 | GPIO4 | `encoder_clk` | C6 → C3 | Drehgeber CLK |
| GPIO2 | GPIO2 | `encoder_dt` | C6 → C3 | Drehgeber DT |
| GPIO3 | GPIO9 | `boot` | C6 → C3 | Boot-Taster; beim Reset LOW = Flash-Modus |
| GPIO4 | — | — | | frei (Reset nicht verdrahtet, siehe unten) |
| GPIO5 | GPIO8 | `status_led` | C3 → C6 | Status-LED, LOW = an (C6: Strapping-Pin, hier unkritisch) |
| GPIO6 | GPIO7 | `rds_power` | C3 → C6 | Stromversorgung RDS-Modul, HIGH = an. **Mit Lautsprecher ist G7 die I²S-Datenleitung:** deshalb nicht in `[setup]` von `rig.toml` beobachtet; `rig watch rds_power on` nur ohne Lautsprecher — sonst überfluten die Flanken den Adapter (er antwortet nicht mehr, bis der Ton endet) |
| GPIO7 | — | — | | frei |

**Rechte Stiftleiste** (von USB-C aus)

| C6-Pin | Verbunden mit Lampe (C3) | Signal in `rig.toml` | Richtung | Anmerkung |
|---|---|---|:---:|---|
| 5V | — | — | | nicht verbinden |
| GND | GND | — | | **Pflicht** |
| 3V3 | — | — | | nicht verbinden, solange beide per USB versorgt werden |
| GPIO20 | — | — | | frei |
| GPIO19 | GPIO20 (RX) | UART `lamp`, tx | C6 → C3 | optional, nur zum Senden an die Lampe |
| GPIO18 | GPIO21 (TX) | UART `lamp`, rx | C3 → C6 | serielles Log, 115200 Baud |
| GPIO15 | — | — | | **tabu**: Onboard-LED, Strapping |
| GPIO14 | — | — | | frei |
| GPIO9 | — | — | | **tabu**: BOOT-Taster des C6 |
| GPIO8 | — | — | | **tabu**: RGB-LED des C6 |

Nicht auf den Stiftleisten: GPIO12/13 (USB), GPIO21–23. ADC gibt es nur an GPIO0–6.

## Verdrahtungsregeln

- **GND verbinden ist Pflicht**, 3V3 und 5V bleiben offen (beide Boards hängen am USB).
- **Je 1 kΩ in Reihe** in jede Signalleitung schützt beide Seiten, falls einmal beide treiben.
- Der Adapter zieht Eingänge der Lampe **nur auf LOW** (Open-Drain) oder lässt sie los. Der echte
  Drehgeber kann deshalb angeschlossen bleiben.
- Leitungen zur Lampe nie dauerhaft LOW halten, wenn sie neu startet: `boot` (GPIO9) LOW beim Reset
  startet den C3 im Flash-Modus; `encoder_sw` ist Wakeup-Pin und weckt die Lampe, solange er LOW ist.

**Reset (EN) ist nicht verdrahtet:** Beim C3 Super Mini liegt EN nicht auf der Stiftleiste, nur am
RST-Taster. Neu starten lässt sich die Lampe über ihren USB-Port (wie nach `./deploy.sh`) oder per
`rig http POST /restart` über den Hotspot.

## Serielles Log: FTDI-Adapter nicht mehr nötig

Sobald **C3 GPIO21 → C6 GPIO18** und **GND** verbunden sind, liest der C6 das Log der Lampe mit und
der FTDI-Adapter kann weg.

```bash
rig up                      # UART "lamp" öffnen, Status-LED überwachen (rds_power nicht, siehe oben)
rig log -f --src uart0      # Log live mitlesen (ersetzt pio device monitor)
rig log -n 200              # die letzten 200 Einträge (Log, Ereignisse, Befehle gemischt)
```

- Mitgeschrieben wird nur, solange der Daemon läuft; `rig` startet ihn bei Bedarf selbst. Steckt man den
  C6 neu an oder startet er neu, öffnet der Daemon den UART von selbst wieder.
- Alles landet zusätzlich in `~/.local/state/testrig/logs/JJJJ-MM-TT.log`, mit Zeitstempel und
  zusammen mit den ausgelösten Aktionen (`[rig] > press encoder_sw …`) und Pegelwechseln (`[evt] …`).
- Über den USB-Port der Lampe selbst läuft weiterhin das Aufspielen (`./deploy.sh`) – der Adapter
  braucht dafür nicht abgesteckt zu werden.

## Befehlszeile der Lampe über RX

Ist zusätzlich **C6 GPIO19 → C3 GPIO20 (RX)** verbunden, lässt sich die Lampe über ihre serielle
Befehlszeile (`src/serial_console.cpp`) steuern — auch wenn Hotspot und Heimnetz nicht erreichbar sind:
Einstellungen lesen und setzen, Hotspot ein/aus, WLAN-Suche, -Test und -Optimierung starten und die
Ergebnisse holen. `scripts/lampe-cmd` schickt einen Befehl und gibt die Antwort aus:

```bash
scripts/lampe-cmd help                          # Befehlsliste
scripts/lampe-cmd get                           # Systemeinstellungen (JSON, Passwörter maskiert)
scripts/lampe-cmd set '{"deepSleepEnabled":false,"apTimeoutMin":0}'   # wie POST /set_system_config
scripts/lampe-cmd net                           # Kanal/Adresse von Hotspot und Heimnetz
scripts/lampe-cmd ap on                         # Hotspot ein (wie langer Druck)
scripts/lampe-cmd tune; scripts/lampe-cmd tune? # WLAN-Optimierung starten, Ergebnis abholen
scripts/lampe-cmd factory_reset                 # vollständiger Werksreset (ganze NVS-Partition, RTC-Daten)
scripts/lampe-cmd audio play 1                  # Lautsprecher: Sanften Ton starten (Nummern: audio_sounds.h)
scripts/lampe-cmd audio                         # {"busy","sound","underruns"} — Unterläufe seit dem Start
scripts/lampe-cmd audio stop                    # Ton beenden (100 ms Stille, dann I²S aus, Pins LOW)
scripts/lampe-cmd audio say nacht uhrzeit        # Ansage aus dem Paket (Varianten zufällig, „uhrzeit“ = jetzt)
scripts/lampe-cmd led 0                         # Helligkeit wie am Drehknopf (0 = aus, NeoPixel-Daten stoppen; led allein = Stufe)
scripts/lampe-cmd set '{"deepSleepEnabled":false}'  # Deep Sleep aus (z. B. für lange Messungen)
scripts/lampe-tsf backup [datei]                # TSF-Router (Liste, Gang, Reichweite) in Datei sichern
scripts/lampe-tsf restore [datei]               # … und wieder einspielen (Standard: tsf-backup.b64)
```

Jede Antwort ist eine Zeile `@<befehl> <JSON oder Text>` bzw. `@err <Text>`. Längere Antworten kommen in
Stücken zu 400 Zeichen (`@<befehl>~ …`, das letzte ohne `~`), weil der Adapter nur ≈ 512 Zeichen pro Zeile
puffert; `lampe-cmd` setzt sie zusammen. Eine Anmeldung gibt es hier nicht — wer am Kabel hängt, kann die
Lampe ohnehin neu flashen.

`backup` sichert die Systemeinstellungen samt Passwörtern im RAM, `restore` schreibt sie zurück (ein Neustart
dazwischen verwirft die Sicherung). **Als „Heimnetz“ für Tests** spannt der Adapter das Testnetz auf
(`rig wifi ap testnetz --channel 11`); trägt man es per `set` als externes WLAN ein, bekommt die Lampe z. B.
`192.168.4.2`, und `rig http GET http://192.168.4.2/…` spricht sie über das Heimnetz an — so machen es die
Heimnetz-Tests (`HeimnetzTest`, siehe unten).

## Einrichtung

Einmalig pro Rechner (Python ≥ 3.11 mit `pyserial`, PlatformIO):

1. **esp-testrig holen** – liegt neben diesem Repo unter `~/repos/esp-testrig`.
2. **Firmware auf den C6** (Daemon vorher stoppen, falls er läuft):
   ```bash
   cd ~/repos/esp-testrig/firmware && ~/.platformio/penv/bin/pio run -e esp32c6 -t upload
   ```
3. **`rig` in den Pfad legen:**
   ```bash
   ln -s ~/repos/esp-testrig/bin/rig ~/.local/bin/rig
   ```
4. **Rechnerspezifisches eintragen:** Vorlage kopieren und den Port der Lampe unter `exclude`
   eintragen (derselbe wie `upload_port` in `platformio_override.ini`), dann den Adapter suchen lassen:
   ```bash
   cp rig.local.example.toml rig.local.toml
   rig find-port --save        # trägt den Port des C6 in rig.local.toml ein
   ```
5. **Prüfen:** `rig status` muss „Adapter: verbunden“ und `rig.toml + rig.local.toml` zeigen,
   danach `rig test test_verkabelung`.

Der Daemon startet beim ersten `rig`-Aufruf von selbst und übernimmt `[device]` aus der `rig.local.toml`
dieses Repos. Läuft er schon mit einem anderen Projekt, weist `rig` darauf hin → `rig daemon restart`.

| Datei | eingecheckt | Inhalt |
|---|:---:|---|
| [`rig.toml`](../rig.toml) | ja | Verdrahtung, Drehgeber, UART, WLAN-Profil, Basis-URL, Setup für `rig up`, Testverzeichnis |
| `rig.local.toml` | nein | Port des Adapters, Port der Lampe als `exclude` |
| [`rig.local.example.toml`](../rig.local.example.toml) | ja | Vorlage für `rig.local.toml` |

Wird anders verdrahtet, nur die Pinnummern in `rig.toml` anpassen – Tests und Befehle verwenden
ausschließlich die Signalnamen (`encoder_sw`, `status_led` …).

## Hardware-Tests

Die Tests liegen in [`test/hw/`](../test/hw) und laufen gegen die echte Lampe (Python `unittest`,
keine weiteren Pakete):

```bash
rig test                        # alle (~3 min)
rig test test_wlan              # ein Modul
rig test -k drehen              # nur Tests, deren Name "drehen" enthält
rig test -f                     # beim ersten Fehler abbrechen
```

| Modul | Prüft | Wirkung auf die Lampe |
|---|---|---|
| `test_verkabelung` | Adapter antwortet; Taster/Drehgeber/Boot in Ruhe HIGH; Durchgang jeder Leitung (Pull-down des C6 gegen Pull-up der Lampe); Status-LED blinkt; serielles Log kommt an | keine (nur lesen) |
| `test_drehknopf` | +1 Raste → „Rotary encoder rotated by 1“ und eine Stufe heller, −1 zurück; kurzer Druck → „ShortClick Event!“ | Helligkeit kurz ±1; ein gestartetes Gute Nacht wird mit zweitem Druck beendet |
| `test_wlan` | 2 s Druck → „AP aktiv“; Hotspot im Scan; Einwahl mit Passwort aus `secrets.h`; `/ping`, `/get_status` (JSON), `/` (erscheint als „handleRoot“ im seriellen Log), `/events` sendet „hello“; **Einwahldauer** 3× neu einwählen: Anmeldung höchstens 4 s, Weboberfläche danach höchstens 2 s (`JOIN_MAX_S`, `WEB_READY_MAX_S` in `test_wlan.py`) | Hotspot an (geht nach der eingestellten Laufzeit von selbst aus) |
| `test_api_lesen` | `/ping`, unbekannte URL, Aufbau von `/get_config`, Passwörter maskiert, Uhrzeit ±5 s zum PC, `/get_system_info` (160 MHz, Adapter als „du“ in der Geräteliste, Speicher: Flash lückenlos von 0 bis Chip-Ende, laufende Firmware = `sketchSize`), Ereignisprotokoll inkl. `?since`, Zeitquellen, Dateien der Oberfläche | keine |
| `test_api_config` | Szene wechseln (Log + Push `lamp`), Szene am Drehknopf → Push `log` und Eintrag per `?since=lastSeq`, eigene Farbe (Log zeigt genau diese Farbe), 1…6 Szenen, Helligkeit nicht per API, Dauern/Geschwindigkeit (Push `config`), eigene Szene von Wecker und Schlafen (Teil-Update, `getupEnabled`, ungültige Lichtfarbe → 400), Wecker speichern, 13 ungültige Eingaben → 400 und unverändert | wird wiederhergestellt |
| `test_api_system` | Name der Lampe, Party-Tage, Hotspot-Laufzeit und Abgleich-Intervalle mit Grenzen, maskiertes Passwort startet den Hotspot nicht neu, LED-Anzahl, Status-LED per Option aus (der Adapter misst: kein Blinken) und wieder an, unbekannte Option | wird wiederhergestellt |
| `test_wecker` | Wecker für die nächste Minute per API → löst aus (Log, Push Zustand „Wecker“) → kurzer Druck stoppt ihn (~70 s); bei Lautsprecher an mit Klang (Handpan): „Audio: Kontext alarm“, „Audio: alarm einblenden“, nach dem Stoppen „Audio: stop“ | wird wiederhergestellt |
| `test_heimnetz` | Lampe im **Testnetz** des Adapters (Hotspot + Heimnetz auf einem Kanal); **NTP vom Adapter** stellt die Uhr (±2 s zum PC, Bezug `ntp`), eine um 10 min verstellte Uhr wird korrigiert (gemessene Abweichung +10 min); über die Heimnetz-Adresse: Seite offen, API 401, Login falsch/richtig, Token (auch falsch), `/get_net_info` mit `via: home`, `/events?token=`, Werkzeuge 409, 404; WLAN-Test der Lampe (richtig → ok, falsches Passwort, unbekanntes Netz); Schalter „Heimnetz mit dem Hotspot“ aus/ein; Hotspot aus → Heimnetz aus | Test-Config über die Befehlszeile, danach `restore` |
| `test_sitzung` | Langer Druck bei jedem Router-Zustand (Zeiten aus dem seriellen Log): Router da → Hotspot ≤ 5 s, Adresse ≤ 10 s, beide auf dem Kanal des Routers; Router auf anderem Kanal → Suche, Hotspot gleich auf dem neuen Kanal (nur ein `softAP`); Router aus → nur Hotspot, Einwahl klappt; falsches Passwort → aufgegeben nach ≤ 5 s Anmeldung, Einwahl klappt; Verbindung bricht ab → nur Hotspot. Danach jeweils 3 s: Kanal fest, kein neuer Versuch (≈ 1 min) | Test-Config wie `test_heimnetz` (ohne TSF-Erfassung), danach `restore` |
| `test_tsf` | Liste mit bekannter Zusammenfassung (Reichweite, nis) per `tsf add`/`tsf load` einspielen, ausgelesen = eingespielt; nach dem Neustart nennt die Startmeldung dieselben Werte aus dem Flash (ohne Netz und NTP) | spielt die ursprüngliche Liste zurück |
| `test_neustart` | Werte ändern, `POST /restart`, Hotspot neu öffnen: Werte erhalten, Neustartgrund `software`, Protokoll übersteht den Neustart, danach „Neustart: Software“ und „Start“ | Neustart; Werte werden wiederhergestellt |
| `test_ton` | `/get_speaker` hat `on`, `playing`, `sound`, `underruns`; `/speaker_test` → Log „Audio: start sound=15“, nach ≤ 5 s „Audio: stop“; `/play_sound` 6 → 400, 1 → „Audio: start sound=1“, 0 → „Audio: stop“; Lautsprecher an → RDS an gibt 409, RDS an → Lautsprecher an und Probeton geben 409; aktive Szene mit „Wellen“ → Log „Audio: Szene … Klang 1“, 12 s Dauerabfragen über den Hotspot ohne Unterläufe, Szene ohne Klang → Ton aus | Schalter `speaker`/`rdsClock` werden wiederhergestellt |

- **Am Ende des Testlaufs wird die Lampe einmal vollständig zurückgesetzt** (über die Befehlszeile
  `factory_reset`: ganze NVS-Partition gelöscht, RTC-Daten ungültig, Neustart mit den Standardwerten aus
  `secrets.h`) — auch wenn nur einzelne Tests laufen oder einer abbricht (`reset_lamp_at_exit()` in
  `lamp_rig.py`, angemeldet beim ersten Lampentest, ausgeführt per `atexit`). Dazwischen wird nicht
  zurückgesetzt, um den Flash der Lampe zu schonen; die Testklassen schreiben nur geänderte Werte zurück.
  Szenen, Wecker, Einstellungen und Messwerte der eigenen Lampe sind nach einem Testlauf weg. Ausnahme: Die
  TSF-Bezüge (gelernte Router mit Gang, Zusammenfassung) sichert `reset_lamp_at_exit()` **vor dem
  ersten Test** per `tsf` und spielt sie nach dem Reset mit `tsf add`/`tsf load` wieder ein — neu lernen dauerte
  Tage. Bewusst nicht der Stand vom Ende: Die Tests gleichen gegen den NTP-Server des Adapters ab, dessen Zeit
  nicht die echte ist; daraus gemessene Gänge waren falsch (−110 statt −5 ppm).
  Gemessen bei der ganzen Suite: 1 Löschung und ≈ 35 Schreibvorgänge (vorher mit Reset nach jeder Datei: 9 und 85).
- Schläft die Lampe, weckt die Basisklasse sie mit einem kurzen Druck (wird beim Aufwachen ignoriert).
- **API-Tests** erben von `HotspotTest` ([`lamp_rig.py`](../test/hw/lamp_rig.py)): Hotspot bei Bedarf per
  langem Druck starten, einwählen, `get_json`/`post_ok`/`post_rejected`/`wait_json`. Vorher wird die
  Konfiguration gesichert und am Ende zurückgeschrieben; scheitert das, schlägt die Testklasse laut fehl.
  Push-Nachrichten: `self.rig.sse_open("/events")`, danach als `[evt] sse <event> <data>` im Log.
- **Heimnetz-Tests** erben von `HeimnetzTest`: Die Lampe läuft mit dem normalen Image; die Basisklasse sichert
  ihre Einstellungen über die Befehlszeile (`backup`), spannt das Testnetz auf (Profil `testnetz` in
  `rig.toml`, eigener Name `Lampe-Testnetz`, damit es kein echtes Netz verdeckt; Kanal `TESTNET_CHANNEL`),
  startet seinen **NTP-Server** (`rig ntp on`, Uhrzeit dieses PCs), setzt die Test-Config (Testnetz als
  externes WLAN, NTP-Server `192.168.4.1` = Adapter, **8,5 dBm** — mit der angelöteten Antenne scheitert die
  Verbindung zum nahen Test-ESP ab 18,5 dBm, seit 11.12.2026 auch mit 15 dBm oft (Anmeldung abgelaufen, Grund 2
  bzw. 4: die nahen Boards übersteuern sich; mit 8,5 dBm sofort verbunden) —, kein Deep Sleep, Hotspot bleibt an) und schaltet den Hotspot
  ein. Am Ende: Hotspot aus, `restore`, NTP und Testnetz aus. Hilfen: `console()`, `net()`, `home()`, `login()`.
- **Uhrzeit ohne Internet:** Ist die Uhr der Lampe nicht synchron, stellt `HotspotTest` sie vor der Einwahl
  per NTP über das Testnetz (`ensure_clock_synced()`: backup → Testnetz + NTP → `sync` → restore). So laufen
  auch die Uhr- und Wecker-Tests im Testaufbau, statt übersprungen zu werden.
- Mit Heimnetz-Zugang sucht die Lampe nach dem langen Druck erst den Router (bis ≈ 2,5 s) und meldet sich dann
  höchstens 5 s an; `wait_home_attempt()` wartet das ab (`HotspotTest.connect`, `test_wlan`).
- **Zeitgrenze:** Jeder Test (setUp + Test + tearDown) bricht nach `LampTest.TEST_MAX_S` (30 s) mit
  `TestTooSlow` ab, statt minutenlang zu warten (`time_limit()` in `lamp_rig.py`). Tests sollen Sekunden dauern;
  braucht einer wirklich länger, setzt seine Klasse die Grenze ausdrücklich höher und begründet es
  (`test_wecker`: 90 s, der Wecker löst erst zur nächsten Minute aus). Beim Entwickeln nur die betroffenen Tests
  starten: `rig test test_sitzung.SitzungTest.test_04_falsches_passwort`.
- Nach einem Neustart erst `wait_boot_done()`: Ein Druck während des Starts zählt als Aufweck-Druck und
  wird ignoriert, und der Uhrzeit-Abgleich übers Heimnetz verlegt den Hotspot auf dessen Kanal.
- **Beobachtung:** Wird innerhalb von ~30 ms nach dem Trennen eines Geräts (Start der Hotspot-Animation)
  schnell gedreht (2 ms je Flanke), geht die Raste gelegentlich verloren. Von Hand nicht beobachtet;
  die Drehtests warten deshalb 1 s Ruhe ab.
- Neue Tests: von `LampTest` aus [`test/hw/lamp_rig.py`](../test/hw/lamp_rig.py) ableiten; `self.rig` ist
  die Python-API von esp-testrig (`press`, `turn`, `level`, `expect`, `wait`, `wifi_join`, `http`, `sse` …).
  Muster für „Aktion → Reaktion im Log“:
  ```python
  with self.rig.expect(r"ShortClick Event!", timeout=3, src=["uart0"]):
      self.rig.press("encoder_sw")
  ```
- **Befund (21.11.2026, behoben):** Mit **80 MHz CPU-Takt** verlor die Lampe nach jeder Einwahl in
  den Hotspot 10–20 s lang ICMP- und TCP-Pakete (DNS über UDP ging sofort) – die Weboberfläche lud
  erst danach, auch am Handy. Seit **160 MHz** (`board_build.f_cpu` in `platformio.ini`) ist sie nach
  0,1–0,5 s erreichbar (10 von 10 Einwahlen; vorher 16 von 18 verzögert). HT20 am Hotspot hatte nichts
  gebracht. `test_wlan` (`test_6_einwahl_dauer`) schlägt fehl, wenn die Einwahl wieder langsamer wird.

## Beispiele

```bash
rig press encoder_sw                  # kurzer Druck auf den Drehknopf
rig press encoder_sw 2500             # 2,5 s halten → Hotspot
rig turn +2                           # zwei Rasten drehen (Richtung ggf. mit invert in rig.toml tauschen)
rig get status_led                    # LED an oder aus?

S=$(rig mark)                         # Aktion auslösen und auf die Reaktion im Log warten
rig press encoder_sw
rig wait "Good night mode started" --after "$S" --timeout 5

rig wifi join lamp                    # Adapter in den Hotspot der Lampe (Passwort aus secrets.h)
rig http GET /get_status
rig sse /events --seconds 10          # Push-Nachrichten mitlesen
```
