# Bauen, Aufspielen und UI-Entwicklung

_Stand: November 2026_

Das Projekt besteht aus der **Firmware** (PlatformIO, Arduino-ESP32, `src/`, `include/`) und der
**Weboberfläche** (Svelte 5 + Vite, `svelte-ui/`). Die UI wird gebaut, gzip-komprimiert nach `data/`
gelegt und als LittleFS-Dateisystem auf die Lampe geladen.

---

## Einmalige Einrichtung

```bash
cp platformio_override.example.ini platformio_override.ini   # upload_port / monitor_port eintragen
cp include/secrets.example.h include/secrets.h               # optional: eigene Standard-Zugangsdaten
```

Beide Dateien sind gitignored. Ohne `platformio_override.ini` sucht PlatformIO den Port selbst, ohne
`secrets.h` gilt die Vorlage. Ports am besten über `/dev/serial/by-id/…` angeben.

Voraussetzungen: PlatformIO (Standardpfad `~/.platformio/penv/bin/pio` oder `pio` im `PATH`),
Node.js ≥ 20.11 mit npm.

---

## Skripte

| Befehl | Wirkung |
|---|---|
| `./deploy.sh` | UI bauen, Firmware bauen, **Dateisystem und Firmware** aufspielen (Normalfall) |
| `./build.sh all` | UI, Firmware und Update-Paket `lisas-lamp-update.bin` bauen (ohne Aufspielen) |
| `./build.sh ui` | nur UI bauen → `data/app.js.gzip`, `data/index.html.gzip` |
| `./build.sh firmware` | nur Firmware bauen |
| `./build.sh upload` | nur Firmware aufspielen (UI/Dateisystem unverändert) |
| `./build.sh dev` | UI bauen und Vite-Dev-Server starten |
| `./build.sh clean` | Build-Artefakte löschen (`dist`, `node_modules`, erzeugte `.gzip`, PlatformIO) |

Ändert sich die API zwischen UI und Firmware, immer `./deploy.sh` verwenden (beides zusammen).

### PlatformIO direkt

```bash
pio run                              # Firmware bauen
pio run -t upload                    # Firmware aufspielen
pio run -t uploadfs                  # Dateisystem (data/) aufspielen
pio run -t upload -t monitor         # aufspielen und seriellen Monitor öffnen
pio device monitor                   # serieller Monitor (115200 Baud, über monitor_port; nur bei USB-Log)
```

Die Lampe muss für das Aufspielen **wach** sein: Im Deep Sleep ist ihr USB-Anschluss abgeschaltet.
Kurz auf den Drehknopf drücken, dann erscheint der Port.

Das serielle Log läuft standardmäßig über UART0 (TX = GPIO21, 115200 Baud). Mitgelesen wird es über
den Test-Adapter (`rig log -f --src uart0`, siehe [testrig.md](testrig.md)); ein eigener USB-UART-Adapter
ist nicht nötig. Unter **Einstellungen → System** lässt sich das Log auf USB umstellen (dann
`pio device monitor` über den USB-Port der Lampe) oder ganz abschalten.

---

## Tests und CI

- `./test/native/run.sh` — Host-Tests der Rechenlogik aus `lib/lamp_logic` (Weckzeit, Schlafdauer, TSF),
  gebaut mit dem `g++` des Rechners. Details: `test/README`. Danach die Logik-Tests der Weboberfläche
  (`svelte-ui/src/lib/*.test.js`, z. B. Abgleich des Ereignisprotokolls) mit `node --test`; einzeln:
  `npm test` in `svelte-ui/`.
- `rig test` — Hardware-Tests in `test/hw/` gegen die echte Lampe über den Test-Adapter, siehe
  [testrig.md](testrig.md#hardware-tests). Nicht Teil der CI.
- `.github/workflows/ci.yml` — bei jedem Push: Host-Tests, Weboberfläche (`npm ci`, `npm run build:esp32`)
  und Firmware (`pio run -e esp32c3`, ohne `secrets.h` mit der Vorlage).

## Hardware-Tests mit esp-testrig

Ein ESP32-C6 Super Mini dient als Test-Adapter (Taster, Drehgeber, Status-LED, serielles Log, WLAN).
Verdrahtung, Pinbelegung und Bedienung: [doc/testrig.md](testrig.md).

## Update ohne Kabel (OTA)

Unter **Einstellungen → System → Update** werden Firmware und Oberfläche **immer zusammen** über den
Hotspot der Lampe eingespielt (`src/ota.cpp`, `POST /update`, multipart-Upload):

1. Bauen: `./build.sh all` — erzeugt neben Firmware und Dateisystem-Image das Update-Paket
   `.pio/build/esp32c3/lisas-lamp-update.bin` (`scripts/make_update.py`).
2. Mit dem Hotspot der Lampe verbinden, Weboberfläche öffnen.
3. Das Paket hochladen. Die Oberfläche prüft vorher den Paketkopf und zeigt die Version an. Die Lampe
   schreibt erst die Firmware, dann die Oberfläche, startet einmal neu, und der Hotspot geht danach von
   selbst wieder an (Merker im NVS).

**Paketaufbau:** 96 Byte Kopf (`LLU1`, Größe und MD5 beider Teile, Build-Version), dahinter `firmware.bin`
und `littlefs.bin` aus demselben Build. Beide Teile werden per MD5 geprüft. Scheitert die Oberfläche, bleibt
die alte Firmware gewählt.

**Zum Debuggen** gehen einzelne Teile weiter, aber nur per curl, nicht über die Oberfläche:

```bash
curl -H "Origin: http://4.3.2.1" -F "file=@.pio/build/esp32c3/firmware.bin" "http://4.3.2.1/update?target=firmware"
curl -H "Origin: http://4.3.2.1" -F "file=@.pio/build/esp32c3/littlefs.bin" "http://4.3.2.1/update?target=fs"
```

Danach meldet die Oberfläche in der Regel „verschiedene Builds“. Empfohlen bleibt das Paket bzw. per
Kabel `./deploy.sh`.

Sicherheit: nur über den Hotspot (lokale Adresse 4.3.2.1) und nur von der eigenen Seite (Origin = Host).
Die Firmware landet in der jeweils anderen App-Partition (`partitions.csv`: zwei OTA-Plätze à 1,75 MB, Aufteilung in [hardware.md](hardware.md#flash-aufteilung)); ist der Upload
unvollständig oder kaputt, bleibt die alte Firmware aktiv. Eine neue Firmware läuft zuerst im Probelauf
und wird nach 60 s bestätigt; stürzt sie vorher ab, startet wieder die alte („OTA: zurückgerollt“). Ein
einzelnes Dateisystem-Image, das mit `0xE9` beginnt (= Firmware), wird abgelehnt.

**Version:** Firmware und Oberfläche tragen die Build-Version aus git (`git describe --dirty`,
`scripts/version.py`, `vite.config.js`). Sie ändert sich mit jedem Commit. Wird nur eines von beiden neu
gebaut und eingespielt (z. B. `pio run -t upload` nach einem Commit), zeigt die UI beim Verbinden die Warnung
„verschiedene Builds“, auch wenn sich an der API nichts geändert hat. Beide Versionen stehen im
Systemmonitor. Abhilfe: Paket oder `./deploy.sh`.

## Dateien in `data/`

| Datei | Herkunft | Im Git |
|---|---|---|
| `index.html.gzip` | `svelte-ui/index.prod.html` | nein (wird gebaut) |
| `app.js.gzip` | Vite-Build `svelte-ui/dist/app.js` | nein (wird gebaut) |
| `pico.min.css.gzip` | `svelte-ui/vendor/pico.min.css`, zugeschnitten | ja (wird gebaut) |
| `meerkat.avif` | Bild | ja |

`svelte-ui/build-esp32.js` komprimiert die Dateien mit Zopfli (gzip-kompatibel, ~4 % kleiner als gzip -9)
und entfernt veraltete. Die Firmware liefert sie mit `Content-Encoding: gzip` aus.

### Platz sparen (LittleFS hat nur 128 KB)

- **Pico zuschneiden** (`svelte-ui/purge-css.js`): Aus dem Original in `vendor/` bleiben nur Regeln, deren
  Klassen, Attribute (samt Wert) und Elemente im Quelltext vorkommen, und nur gelesene `--pico-…`-Variablen
  (11,7 → 6,4 KB). Nutzt eine Komponente ein neues Pico-Element oder eine neue Pico-Klasse, kommt die Regel
  beim nächsten Build automatisch mit. Nur wenn sie per Skript zusammengesetzt wird (nicht als Text im
  Quelltext), fehlt sie – dann den Namen irgendwo ausschreiben.
- **Übersetzungsschlüssel kürzen** (`svelte-ui/vite-i18n-keys.js`, nur im Build): `"set.wifi.hint"` → `"_a7"`
  im Bundle. Zusammengesetzte Schlüssel (`"ev." + nr`, `` `status.${x}` ``) erkennt das Plugin und lässt sie
  stehen. Bleibt ein kürzbarer Schlüssel übrig, bricht der Build ab.
- **Mock-Daten** stecken nur im Dev-Server (`import.meta.env.DEV`).
- **Texte kurz halten:** Hinweise in `de.js`/`en.js` sind Stichworte, keine Anleitungen. `index.prod.html` ist die Captive-Portal-taugliche
Vorlage (kein `type="module"`, kein CDN) und enthält ein `window.onerror`-Banner, das JS-Fehler direkt
auf der Seite anzeigt — bewusst drin lassen.

---

## UI-Entwicklung

```bash
cd svelte-ui
npm install
npm run dev            # http://localhost:5173
```

- **Mit Lampe:** Rechner mit dem Hotspot `Lizas-Lamp` verbinden. Der Dev-Server leitet API-Aufrufe
  (`/get_*`, `/set_*`, `/trigger_*`, `/ping`, `/restart`, `/factory_reset`) an `http://4.3.2.1` weiter.
- **Ohne Lampe (Mock-Modus):** `http://localhost:5173/?mock=true`. Alle API-Aufrufe liefern
  Testdaten aus `svelte-ui/src/lib/mockData.js`; Speichern „gelingt“ immer. Nur im Dev-Server –
  im Produktions-Build (auf der Lampe) fehlen die Mock-Daten. Gut für Layout und
  Formularprüfung, nicht für echtes Verhalten.

Alle Requests laufen über `svelte-ui/src/lib/api.js` (`getJson`, `postJson`): POSTs senden immer
`Content-Type: application/json` (die Firmware lehnt anderes mit 415 ab), Fehlermeldungen der Firmware
(`{"status":"error","message":"…"}`) werden als Text angezeigt.

### Aufbau

```
svelte-ui/src/
├── App.svelte              Seitenwechsel Hauptseite ↔ Einstellungen
├── Main.svelte             Farbe, Dauern, Wecker
├── Settings.svelte         Persönlich, WLAN, Synchronisation, LEDs, System, Systemmonitor, Ereignisprotokoll
├── components/             AlarmTable, CheckButton, ColorPicker, EventLog, SystemMonitor, MessageAlert, Snowfall, Balloons
├── stores/                 configStore (Lampe), systemStore (WLAN), systemInfoStore (Monitor-Verlauf), messageStore (Meldungen)
└── lib/                    api.js (Fetch-Helfer), mockData.js (Mock-Modus), i18n.js + i18n/de.js, en.js
                            (Sprachen, auch Texte der Ereignistypen `ev.<nr>`)
```
