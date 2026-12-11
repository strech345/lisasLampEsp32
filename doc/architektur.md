# Architektur

_Stand: November 2026_

---

## Module

| Datei | Aufgabe |
|---|---|
| `src/main.cpp` | `setup()`/`loop()` und globaler Zustand — nur Reihenfolge, keine Logik |
| `src/web_commands.cpp` | Auftragsablage Web → `loop()`: `queueWebCommand()`, `processWebCommands()` |
| `src/lamp_state.cpp` | Zustandsmaschine: aktiven Modus bestimmen, LEDs beim Zustandswechsel setzen |
| `src/led.cpp` | WS2812FX-Treiber: Farbe, Helligkeitsstufen 0–7, Animation, Blitz, Status-LED |
| `src/button.cpp` | Drehknopf und Boot-Taste: rastungsgenaues Drehen, kurzer/langer Druck |
| `src/alarm.cpp` | Wecker: Auslösung (10-min-Fenster), Helligkeitsverlauf, Zeit bis zum nächsten Wecker |
| `src/good_night.cpp` | Gute-Nacht-Modus: Helligkeit nach der Kurve über die eingestellte Dauer (höchstens die eingestellte Helligkeit) |
| `src/celebration.cpp` | Feier-Modus an den Party-Tagen aus `SystemSettings` ab 7:00 |
| `src/alerts.cpp` | Kurze Hinweise (OK/Warnung/Fehler) mit Ablaufzeit |
| `src/sleep_manager.cpp` | Deep Sleep: Bedingungen, Aufwachzeit inkl. Uhrabweichung, Wakeup-Pins |
| `src/wifi_controller.cpp` | WLAN AP/STA/APSTA, Auto-Start/-Stopp, Kanalwahl, NTP, Wiederverbinden |
| `src/captive_portal.cpp` | Webserver-/DNS-Setup, Captive-Portal-URLs, Zugriffsprüfung (Hotspot/Token), POST-Prüfung (JSON, Origin, Größe) |
| `src/serial_console.cpp` | Serielle Befehlszeile über UART0 (Debuggen, Hardware-Tests mit dem Test-Adapter): `get`, `set {json}`, `backup`/`restore`, `net`, `time`, `ap on\|off`, `factory_reset` (vollständig: ganze NVS-Partition + RTC-Daten), `sync`, `scan`, `test`, `tune`, `audio`, `led <0-7>` (Helligkeit wie am Drehknopf), `restart` — siehe [testrig.md](testrig.md#befehlszeile-der-lampe-über-rx) |
| `src/auth.cpp` | Anmeldung im Heimnetz: Token (NVS `authTok1`, neu bei geändertem Hotspot-Passwort), `requestAuthorized()`, `/login` mit Sperre nach Fehlversuchen; Logik in `lib/lamp_logic/src/auth_logic.cpp` |
| `src/route_handlers.cpp` | HTTP-API (siehe unten) |
| `src/json_utils.cpp` | JSON ↔ Strukturen inkl. Wertebereichsprüfung |
| `src/store.cpp` | NVS-Persistenz, Standardwerte (aus `secrets.h`), verzögertes Speichern |
| `src/event_log.cpp` | Ereignisprotokoll: 200 Einträge à 3 Byte (Typ + Abstand in Minuten) im RTC-Speicher, Mutex-geschützt; Rechenlogik in `lib/lamp_logic/src/event_ring.cpp`, Typen in `include/event_types.h` |
| `src/rtc_persist.cpp` | Gültigkeit aller `RTC_NOINIT`-Daten: Kennung der Firmware (Image-SHA) — nach Stromausfall oder Firmware-Wechsel ungültig |
| `src/tsf_clock.cpp` | TSF-Uhrzeit-Fallback über WLAN-Beacons, Gangkorrektur ([tsf-uhrzeit.md](tsf-uhrzeit.md)) |
| `src/rds_clock.cpp` | RDS-Uhrzeit über RDA5807M (optional) |
| `src/speech_store.cpp` | Ansage-Paket in der Partition `audio`: Prüfung beim Start, Liste, Hochladen (stückweise, Kopf zuletzt), Anhören; Format in `lib/lamp_logic/src/speech_pack.cpp` |
| `src/audio_control.cpp` | Klang je Modus: bestimmt in `loop()` (nach `updateLed()`) Kontext und Klang (Vorrang Wecker > Gute Nacht > Szene, nach dem Grundzustand) und schickt nur bei Änderung `audioPlay`/`audioStop` (Wecker: Einblenden von 30 % auf voll in 1 min, Uhrzeit-Ansage alle 15 min, Gute Nacht: Ausblenden über die Dauer, beides in dB); wartet während des Probetons |
| `src/audio.cpp` | Lautsprecher (MAX98357A an G5–G7, schließt RDS aus): Audio-Task, Befehls-Queue, I²S nur während eines Tons; Klänge rechnet `lib/lamp_logic/src/audio_synth.cpp` (Ganzzahl, Nummern in `audio_sounds.h`), Lautstärke, Grenze und Blenden `audio_gain.cpp` |
| `src/rtc_crystal.cpp` | optionaler 32-kHz-Uhrenquarz |
| `src/clock_sync.cpp` | Zeitpunkte der letzten Uhr-Abgleiche je Quelle (NTP, RDS, TSF), Bezug der Uhr und geschätzte Abweichung (Grundfehler + Gang wach/Deep Sleep) im RTC-Speicher, für den Systemmonitor |
| `src/crash_info.cpp` | Absturzdiagnose: Core-Dump beim nächsten Start zusammenfassen (Task, PC, RA, Ursache) → Protokoll, NVS (`lastCrash`), Systemmonitor |
| `src/ota.cpp` | Update über die Weboberfläche (`/update`), Hotspot nach dem Neustart wieder an |
| `src/events.cpp` | Push-Nachrichten an die Weboberfläche (Server-Sent Events `/events`): Zustand/Szene, Konfiguration, neue Protokolleinträge |
| `src/shared_state.cpp` | Schnappschüsse von `LightConfig`, `AlarmConfig`, `SystemSettings` und WLAN-/Uhr-Status für die Webhandler (siehe unten) |
| `src/system_utils.cpp`, `src/debug_utils.cpp` | `isTimeForAction()`, `serialPrint()` (feste Texte), `serialPrintf()` (Werte, printf-Format: formatiert erst bei aktivem Log, ohne Heap) |
| `lib/lamp_logic/` | Reine Rechenlogik ohne Arduino (auf dem Rechner getestet, `test/native/run.sh`): `alarm_calc` (nächste Weckzeit), `sleep_calc` (Deep-Sleep-Dauer), `date_utils` (Datumsprüfung), `config_sanitize` (Plausibilisierung von Licht und Weckzeiten), `level_curve` (Helligkeit nach Kurve), `audio_gain` (Lautstärke, Kurven in dB), `tsf_math` (TSF-Uhrzeit, Gangmessung), `auth_logic` (Vergleich in gleicher Zeit, Login-Sperre), `lamp_model.h` (`LightConfig`, `AlarmConfig`, `LevelCurve`, `LightSet`, `Alarm`, `TsfEntry`) |
| `include/types.h` | gemeinsame Strukturen (`SystemSettings`, `LampState`, …; `LightConfig` und `AlarmConfig` aus `lib/lamp_logic/src/lamp_model.h`) |
| `include/pins.h` | alle GPIOs (siehe [hardware.md](hardware.md)) |
| `include/secrets.example.h` | Vorlage für Standard-Zugangsdaten (`secrets.h` ist gitignored) |

Weitere Doku: [zustaende.md](zustaende.md), [bedienung.md](bedienung.md),
[wlan-und-zeit.md](wlan-und-zeit.md), [build-und-deploy.md](build-und-deploy.md).

---

## Tasks und Thread-Sicherheit

Diese Stellen laufen außerhalb von `loop()`:

| Kontext | Was dort passiert | Regel |
|---|---|---|
| `async_tcp`-Task (Webserver) | HTTP-Handler | nur prüfen, Auftrag ablegen, antworten |
| WiFi-Event-Task | `WiFiEvent()` | nur Nachricht in eine Queue (`postMsg`) |
| lwIP-Task | SNTP-Callback | nur Drift berechnen, Nachricht in die Queue |
| WiFi-Task (Promiscuous) | Beacon-Callback (TSF) | nur in Puffer schreiben, Speicherbarriere vor dem Zähler |
| `audio`-Task (Priorität 11 — über `async_tcp` (10), unter lwIP/WLAN; 4 KB Stack) | Klang rechnen, per I²S schreiben (`audio.cpp`) | bekommt Befehle über seine Queue (`audioPlay`/`audioStop`, aus jedem Task); liest sonst nur `volume`, `speaker4Ohm`, `speakerPower` (Bitfelder, je Block) — Aufbau: [audio.md](audio.md) |
| I²S-Interrupt | Unterlauf (`on_send_q_ovf`) | nur zählen |

**Auftragsablage (`web_commands.cpp`):** Schalter und Aktionen legt ein Handler mit
`queueWebCommand(type, data)` ab: Das kopiert die Daten unter einem Mutex in `s_pending` (pro Auftragstyp
ein Platz, der letzte gewinnt — bei Schaltern gewollt). Teil-Updates von `/set_config` und
`/set_system_config` prüft der Handler gegen den Schnappschuss (sofortige Fehlermeldung) und legt den
**JSON-Text** mit `queueJsonCommand()` in eine Queue (8 Plätze, voll → 503). `processWebCommands()` parst
jeden Auftrag in Reihenfolge erneut auf dem dann aktuellen Stand: Zwei schnelle Teil-Updates gehen beide
durch, und Änderungen am Drehknopf bleiben erhalten, wenn ein Update sie nicht enthält. Die UI schickt
deshalb nur die geänderten Felder, nacheinander, und lädt erst nach dem letzten POST neu
(`configStore.post(keys)`).
`processWebCommands()` läuft als Erstes in `loop()` und führt alles aus: Config übernehmen,
speichern, WLAN neu starten (nur wenn SSID/Passwort geändert), Neustart/Werksreset (ca. 500 ms
verzögert, damit die HTTP-Antwort noch rausgeht). LEDs, WLAN, NVS und `ESP.restart()` werden damit nur
aus `loop()` angefasst.

**Schnappschüsse statt direktem Lesen (`shared_state.cpp`):** Die Handler lesen `LightConfig`, `AlarmConfig`,
`SystemSettings` und den WLAN-/Uhr-Status nie direkt (loop() ändert sie gerade womöglich — halb kopierte
SSIDs ohne Endnull). `sharedStateLoop()` am Ende von `loop()` veröffentlicht geänderte Strukturen sofort
(`memcmp` gegen die letzte Kopie) und den Status alle 250 ms unter einem Mutex — nur bei laufendem WLAN
(ohne WLAN erreicht niemand den Webserver; beim Einschalten wird sofort nachgezogen); die Handler holen sich
Kopien über `readConfigSnapshot()`, `readSystemSettingsSnapshot()` und `readStatusSnapshot()`. Die
TSF-Bezugspunkte veröffentlicht `tsf_clock.cpp` ebenso (`publishEntries()`).

**Treiberwerte nur aus dem Zwischenspeicher:** Werte, die Treiber- oder I²C-Zugriffe brauchen, liest
`loop()` und legt sie ab; die Handler lesen nur diese Kopie. `systemInfoLoop()` (`system_info.cpp`, alle
2 s, aber nur solange `/get_system_info` in den letzten 15 s abgefragt wurde): WLAN-Signal, Hotspot-Geräte,
Temperatur, RTC-Takt. Die erste Antwort nach einer Pause trägt `fresh: false` (veraltete Werte), der
Systemmonitor verwirft sie und fragt 0,6 s später erneut. `rdsClockLoop()`: RSSI des RDS-Senders (`g_lastRssi`).
So teilen sich nie zwei Tasks den I²C-Bus, und ein hängender Zugriff blockiert nicht den Webserver.

---

## Boot (`setup()`)

1. `rtcPersistInit()` (gelten die `RTC_NOINIT`-Daten? siehe unten), `debugInit()` (Serial über UART0 und
   USB-CDC; nach dem Laden der Einstellungen gilt die gewählte Ausgabe), `eventLogBoot()` (Protokoll im
   RTC-Speicher prüfen, bei Firmware-Wechsel „Firmware geändert, Protokoll neu“, dann der Neustart-Grund —
   übersteht Deep Sleep, Neustart, Watchdog und Absturz), LittleFS, `initCrashInfo()`
   (Core-Dump zusammenfassen und löschen), `loadLightConfigOrDefault()`, `loadAlarmConfigOrDefault()`,
   `loadSystemSettingsOrDefault()` (enthält die LED-Anzahl)
2. **Aufwachgrund** (`applyWakeupReason()`): Taster → Normalbetrieb mit Helligkeit 1; Timer → Sleep
3. **LEDs sofort** setzen (Anzahl, Farbe, Helligkeit; bei Timer-Wakeup aus) — vor allem Langsamen
4. `initClock()`: Zeitzone setzen, Uhrzeit aus NVS falls leer — vor den Weckern
5. RTC-Quarz: nur wenn aktiviert prüfen und umschalten (Taktquelle nur beim Boot umschaltbar; Suche bei
   deaktiviertem Quarz nur per Knopf, `rtcCrystalLoop()`)
6. Module initialisieren (Zeiger auf den globalen Zustand), Wecker übernehmen
7. Auftragsablage, Routen, WLAN-Controller (Kanal aus RTC-Speicher oder Scan), `initAuth()` (Token, nach dem
   Scan: Zufall mit Funkrauschen), `startWifi(false)` — nur Heim-WLAN, kein Hotspot (der kommt nur per langem
   Tastendruck)
8. Drehknopf (Ruhepegel lernen)

Gemessen: Licht nach ca. 60 ms, einsatzbereit nach ca. 0,35 s (Deep-Sleep-Wakeup) bzw. 3,5 s
(Einschalten mit Kanal-Scan).

## Hauptschleife (`loop()`)

```
processWebCommands()       Aufträge vom Webserver ausführen
wifiLoop()                 Events, DNS, Auto-Start/-Stopp, NTP-Status, Wiederverbinden
tsfClockLoop()             TSF-Snapshot/-Fallback
rdsClockLoop()             RDS-Zustandsmaschine
rtcCrystalLoop()           Quarz-Suche per Knopf (nur nach Anforderung, ≤ 2 s, nicht blockierend)
statusLedTick()            Blinkmuster der Status-LED
rotary_loop()              Drehknopf und Tasten
ledUpdate()                WS2812FX rendern, Blitz beenden
checkAlarmStates()         Wecker starten/stoppen (alle 10 s)
checkAlertState()          Hinweis-Ablauf
checkGoodNightMode()       Gute-Nacht-Ablauf
checkCelebrationLogic()    Feiertag prüfen (alle 10 s)
checkLampState()           aktiven Zustand bestimmen (muss nach den Modi laufen)
updateLed()                LEDs beim Zustandswechsel setzen, Helligkeitsverläufe alle 100 ms (fein, 1/256 Stufe)
checkToSave()              verzögertes Speichern (5 s)
systemInfoLoop()           Treiberwerte für den Systemmonitor (nur bei offenem Monitor)
sharedStateLoop()          Schnappschüsse für die Webhandler (nur bei laufendem WLAN)
eventsLoop()               Änderungen per SSE pushen (alle 200 ms, nur mit verbundener Oberfläche)
checkToGoSleep()           Deep Sleep prüfen (alle 10 s)
vTaskDelayUntil()          Rest des 2-ms-Takts schlafen (LOOP_PERIOD_MS)
```

Der Takt am Ende verhindert, dass `loop()` ohne Pause kreist (vorher ~98 % CPU-Last im Systemmonitor).
`vTaskDelayUntil` schläft nur die bis zum nächsten Taktpunkt verbleibende Zeit: Ein Durchlauf, der länger
als 2 ms dauert, wird nicht zusätzlich verzögert. So bekommt der Leerlauf-Task Rechenzeit, ohne die Lampe unter
Last zu bremsen.

**Watchdog:** Am Ende von `setup()` wird `loop()` beim Task-Watchdog angemeldet (`enableLoopWDT()`, Timeout
15 s für alle überwachten Tasks). Arduino zieht ihn nach jedem Durchlauf nach; hängt `loop()` länger, startet
die Lampe neu (Reset-Grund `task_wdt` im Systemmonitor). In `loop()` daher nichts einbauen, das länger als
ein paar Sekunden blockiert.

---

## Persistenz (NVS-Namespace `lisas_lamp_cfg`)

| Schlüssel | Inhalt |
|---|---|
| `lightConfig` | `LightConfig`: bis zu 6 Szenen + aktive Szene, Helligkeit (Speichern beim Drehen 5 s verzögert) |
| `alarmConfig` | `AlarmConfig`: 16 Wecker (wöchentlich oder einmaliges Datum), sofort gespeichert |
| `systemSettings` | `SystemSettings`: Hotspot, 2 externe WLANs, Schalter, RDS-Kanal, Quarz, LED-Anzahl, Animationstempo, Töne, Dauer/Klang/Kurve von Wecker und Gute Nacht, Lampenname, Party-Tage, Debug-Schalter, Hotspot-Laufzeit und Sync-Intervalle (`apTimeoutMin`, `syncIntervalMin`, `syncRetryMin`) |
| `tsfData7` | bis zu 24 TSF-Bezugspunkte mit Zustand des Gang-Filters (je Router 32 Byte), dahinter die Zusammenfassung (8 Byte: Reichweite, Ehrlichkeit) |
| `wifiTune1` | Messwerte der WLAN-Optimierung (summiert, bis zum Löschen) |
| `lastCrash` | Zusammenfassung des letzten Absturzes (Text, nur nach einem Absturz geschrieben) |
| `lastKnownTime` | letzte gültige Uhrzeit (alle 30 min bei gültigem NTP) |

Strukturen werden binär gespeichert. Nach dem Laden werden Licht und Weckzeiten plausibilisiert (`sanitizeLightConfig()` / `sanitizeAlarmConfig()` in `lib/lamp_logic`: Szenen 1–6, aktive Szene vorhanden, Helligkeit 0–7, kaputte Wecker → leerer Platz; korrigiert → gleich gespeichert, Protokoll „Config repaired after load“), in `SystemSettings` werden alle Texte terminiert. **Ändert sich ihre Größe** (Firmware-Update), werden sie auf
Standard zurückgesetzt — siehe TODO in der [README](../README.md).

## RTC-Speicher (`RTC_NOINIT`)

Übersteht Deep Sleep, Neustart, Watchdog und Absturz, nicht aber Stromausfall. Darin liegen das
Ereignisprotokoll (`event_log.cpp`), „Wecker heute ausgelöst“ (`alarm.cpp`), „Feier heute gestartet“
(`celebration.cpp`) und die Abgleich-Zeitpunkte (`clock_sync.cpp`).

**Gültigkeit zentral (`rtc_persist`):** Beim Start vergleicht `rtcPersistInit()` die ersten 4 Byte der
Image-SHA der laufenden Firmware mit der im RTC-Speicher gemerkten. Nach dem Einschalten oder wenn eine andere
Firmware lief, sind **alle** RTC-Daten ungültig und werden zurückgesetzt — eine andere Firmware kann die
Variablen an anderen Adressen oder in anderem Format haben. Folge: Nach jedem Update sind Protokoll,
Wecker-/Feier-Merker und Abgleich-Zeitpunkte leer (ein Update in den 10 min nach einem Wecker kann ihn ein
zweites Mal auslösen).

**Ereignisprotokoll:** Ringpuffer mit 200 Einträgen à 3 Byte: Typ (`enum class Ev : uint8_t`, Nummern
stabil, nur anhängen) und Abstand zum vorigen Eintrag in ganzen Minuten. Gemessen wird mit dem **RTC-Zähler**
(`esp_rtc_get_time_us()`): Er läuft seit dem Einschalten über Neustart, Absturz und Deep Sleep weiter und
wird vom Stellen der Uhr nicht berührt — die Systemzeit braucht das Protokoll nicht. Der Kopf hält als Anker
den Zählerstand (Minuten) des neuesten Eintrags; die API liefert je Eintrag `ago` = Minuten vor jetzt
(Zähler jetzt − Anker + Summe der jüngeren Abstände). Abstände über 45 Tage → interne Zeitsprung-Einträge.
Die Oberfläche zeigt „vor X min“ und als Tooltip die absolute Zeit nach der Uhr des Browsers. Ohne Quarz
läuft der Zähler im Deep Sleep auf dem RC-Oszillator (gleiche Ungenauigkeit wie die Systemzeit).
Zahlenwerte, SSIDs, Versionen usw. stehen nur im seriellen Log (`logEventf()`).
Neue Typen: in `event_types.h` ans Blockende, Text `ev.<nr>` in `de.js` und `en.js` —
`test/native/check_event_texts.py` (in `run.sh`) prüft das.

---

## HTTP-API

Alle POSTs: `Content-Type: application/json` (sonst 415), passender `Origin` falls gesendet (sonst 403),
Body höchstens `MAX_BODY_SIZE` = 4096 Bytes (sonst 413; `static_assert` in `types.h`: eine volle `/set_config`-Anfrage muss hineinpassen). Fehler: `{"status":"error","message":"…"}`.
POSTs ohne Nutzdaten senden `{}`.

| Endpunkt | Methode | Inhalt |
|---|---|---|
| `/`, `/app.js`, `/pico.min.css`, `/meerkat.avif` | GET | Weboberfläche (gzip aus LittleFS); ohne Anmeldung |
| `/login` | POST | `{"password": …}` (Hotspot-Passwort) → `{"status":"ok","token":…}`; falsch 401, nach 5 Fehlversuchen 1 min gesperrt (429); ohne Anmeldung erreichbar |
| `/get_net_info` | GET | `{"via":"hotspot\|home","loginRequired":bool,"ap":{on,ip,ch,bw,bwDefault},"sta":{on,connected,ip,ch,bw,bwDefault,home,reason}}` — Kanal und Adresse beider Netze, `sta.home` = Heimnetz-Zugang der Bediensitzung (`off`, `searching`, `connecting`, `connected`, `not_found`, `failed`, `lost`; `reason` = Trennungsgrund bei `failed`/`lost`, z. B. 15 = Passwort falsch?), `bw` = genutzte Bandbreite 20/40 (0 = unbekannt bzw. Hotspot aus), `bwDefault` = was „Standard“ beim Treiber bedeutet, bei ausgeschaltetem Netz die zuletzt bekannten (NVS `netLast1`); `ip` leer / `ch` 0 = unbekannt |
| `/ping` | GET | `pong` (Verbindungsprüfung der UI: alle 10 s, solange die Seite sichtbar ist; beim Zurückkommen zur Seite und bei einem Abbruch sofort und — solange keine Antwort kommt — nach 1, 2 und 4 s mit 2 s Zeitlimit, dazu `/events` neu aufbauen; `App.svelte`) |
| `/get_config` | GET | Licht (`sets`, `activeSet`, `brightnessMode`) und Weckzeiten (`alarms`) als ein JSON, dazu `limits` (Grenzwerte der Firmware: `maxAlarms`, `maxSets`, `maxLeds`, `maxCelebrations`, `lampNameMax`, `durationMax`, `apTimeoutMax`, `syncMin`, `syncMax`, `rdsMin`, `rdsMax`, `ntpServerMax`, `ntpServerCount`, `staRetriesMax`, `soundCount` (Klänge 0 … soundCount − 1), `maxBody` und `defaults` mit den Standardwerten `ntpServer`, `syncIntervalMin`, `syncRetryMin`, `staRetries`, `rdsIntervalMin`, `apTimeoutMin`, `ledCount`, `durationMin` — die UI zeigt sie als „Standard: …“; auch in `/get_system_config`) — die UI liest sie statt eigener Konstanten (`limitsStore.js`) |
| `/set_config` | POST | Teil-Update von Licht und Weckzeiten (gespeichert wird nur, was sich ändert; Szene: `colorMode`, `animationMode`, `sound` 0 … soundCount − 1, `color`; `sets`, `activeSet`, `alarms`); fehlende Felder bleiben, `brightnessMode` wird ignoriert (Drehknopf ist Master), Wertebereiche geprüft |
| `/get_system_config` | GET | Hotspot/WLAN (Passwörter maskiert `******`), alle Schalter, `ledCount`, `lampName`, `celebrations` (`[{month, day}]`), Debug-Schalter (`statusLedEnabled`, `serialLogEnabled`, `eventLogEnabled`, `logToUsb`), Töne (`speakerOn`, `speaker4Ohm`, `speakerPower` 0–7, `volume` 0–7, `voiceBoost` 0–8), `animationSpeed`, Wecker/Schlafen (`alarmDuration`, `goodNightDuration`, `alarmScene`, `goodNightScene` je `{colorMode, animationMode, sound, color}` wie eine Szene, `getupEnabled`, `getupSayTime`, `getupPct`, `alarmCurve`, `goodNightCurve`, `alarmLightCurve`, `goodNightLightCurve`) |
| `/set_system_config` | POST | Hotspot/WLAN; SSID 1–32; Passwort `******` (= unverändert), leer (= entfernen) oder 8–63; `lampName` (1–20 Zeichen), `celebrations` (0–8, ersetzt die Liste), `apTimeoutMin` (0–1440, 0 = unbegrenzt), `syncIntervalMin` und `syncRetryMin` (je 5–720), `ntpServer` (1–3 durch Komma getrennt, zusammen ≤ 63 Zeichen, je Eintrag Buchstaben, Ziffern, `.`, `-`; gespeichert als `a, b, c`), `rdsIntervalMin` (60–1440), `staRetries` (0–10), `homeWithHotspot` (bool: Heimnetz mit dem Hotspot verbinden), Töne `speaker4Ohm` (bool), `speakerPower` und `volume` (je Stufe 0–7), `voiceBoost` (0–8; `speakerOn` nur über `/set_option`), `animationSpeed` (10–65535 ms, sofort wirksam), `alarmDuration` und `goodNightDuration` (1–1440 min), `alarmScene` und `goodNightScene` (wie eine Szene: `colorMode` 0–4, `animationMode` 0–2, `sound` 0 … soundCount − 1, `color` je 0–255; fehlende Felder bleiben), `getupEnabled` und `getupSayTime` (bool), `alarmCurve` und `goodNightCurve` (`{start, mid, end, midPos}` je 0–7) optional; neu gestartet wird nur der betroffene Modus (Hotspot-Daten → `restartAccessPoint()`, externe WLANs → `restartStaSync()`) |
| `/curve_preview` | POST | `{"kind": "light"\|"volume"\|"stop", "level": 0–7, "sound"}` — Vorschau beim Halten eines Punkts im Diagramm: Helligkeit der Stufe bzw. Klang (ohne: Probeton) mit der Lautstärke der Stufe; `stop` stellt den Zustand wieder her, spätestens nach 30 s ohne neue Stufe |
| `/set_led_count` | POST | `{"count": 1–16}` → Anzahl der LEDs, sofort wirksam (in `SystemSettings`) |
| `/set_option` | POST | `{"option": "warnings\|deepSleep\|tsfFallback\|rdsClock\|rtcCrystal\|statusLed\|serialLog\|eventLog\|logUsb\|speaker", "enabled": bool}`; `rdsClock` an bei Lautsprecher an bzw. `speaker` an bei RDS an → 409 (gleiche Pins G5–G7); `rtcCrystal` startet neu, Debug-Optionen wirken sofort |
| `/get_status` | GET | Uhrzeit, NTP-Status, `staConfigValid` (Heimnetz verbunden), `staActive` (Heimnetz an/im Aufbau), `lastSyncOk` (letzter Versuch), `everSynced`, `nextSyncInMs` (0 = läuft gerade, -1 = kein Heimnetz) |
| `/get_system_info` | GET | Live-Systemdaten: `uptimeMs`, `cpuLoad` (0–100, 1 Nachkommastelle, Mittel seit vorigem Aufruf, -1 = nicht messbar), `cpuMhz` (aktueller CPU-Takt), `heapTotal/heapFree/heapMinFree/heapMaxAlloc`, `fsTotal/fsUsed`, `sketchSize/sketchFree/flashSize`, `mem` (Speicher: `ram` = `iram` (Code im RAM), `static` (.data/.bss), `rtcUsed`/`rtcTotal` (RTC-RAM-Variablen) in Byte aus den Linker-Symbolen; `flash` = lückenlos von 0 bis Chip-Ende `[{n, k, off, size, used, cap?, unit?, run?}]` mit Bootloader, Partitionstabelle und jeder Partition, `k` = `boot\|ptable\|nvs\|otadata\|app\|audio\|fs\|coredump\|data`, bei NVS `used`/`cap` in Einträgen (`unit: "e"`), `run` = laufende Firmware; Bootloader- und Firmware-Größen per `esp_image_get_metadata` einmalig), `rssi` (Lampe→Router, 0 ohne STA-Verbindung), `apClients` (Geräte am Hotspot: `[{ip, rssi, you}]`, `ip` leer wenn unbekannt, `you` = IP des Anfragenden, leeres Array ohne AP/Geräte, keine MACs), `fresh` (false = Treiberwerte veraltet, weil vorher lange nicht abgefragt), `tempC`, `rtcSrc` (RTC-Takt: `xtal` = 32-kHz-Quarz, `rc` = RC-Oszillator), `rtcNomHz` (Nennfrequenz), `rtcHz` (gegen den Hauptquarz gemessen, 0 = Messung fehlgeschlagen), `resetReason` (`poweron\|software\|panic\|int_wdt\|task_wdt\|wdt\|brownout\|deepsleep\|ext\|usb\|unknown`), `wifiMsgDropped` (verworfene Nachrichten der WLAN-Queue, 32 Plätze; sollte 0 sein), `fwVersion` (Build-Version aus git, `scripts/version.py`; steht auch in `/get_system_config`, die UI vergleicht sie mit ihrer eigenen und warnt bei Abweichung), `lastCrash` (nur nach einem Absturz: `task … pc 0x… ra 0x… [cause …]`, `cause` nur bei CPU-Ausnahmen, bleibt bis zum nächsten; auflösen mit `riscv32-esp-elf-addr2line -pfiaC -e .pio/build/esp32c3/firmware.elf <pc> <ra>`); `clock` (`now`, `ref` = Bezug der Uhr `ntp\|rds\|tsf\|client\|nvs\|none`, `refAt` (Unix-Sekunden, 0 bei nvs/none), `refGen` (TSF: Stufe der Bezüge), `errMs` (geschätzte größte Abweichung, -1 = unbekannt), `ntpAt`/`rdsAt`/`tsfAt`/`clientAt` in Unix-Sekunden, 0 = noch nie; `lastSyncOk`, `staActive`, `nextSyncInMs` mit 0 = läuft gerade, -1 = kein Heimnetz; `rdsNextInS` mit -2 = RDS aus/kein Modul, -1 = ruht wegen NTP, 0 = läuft; `clock_sync.cpp`); Sketch-/Flash-Größen und Reset-Grund werden einmalig gecacht (`system_info.cpp`) |
| `/events` | GET (SSE) | Push-Nachrichten, höchstens 4 Verbindungen: `lamp` `{state, activeSet, brightness}`, `config` `{rev}` (Konfiguration ohne Szene/Helligkeit geändert), `log` `{lastSeq}` (höchstens 1/s), `ping` alle 30 s. Mit Verbindung pollt die UI weder `/get_config` (Szene) noch `/get_event_log`; ohne (Mock, alte Browser, Abbruch) wie bisher alle 10 s |
| `/get_event_log` | GET | Ereignisprotokoll, neueste zuerst, gestreamt: `{next, lastSeq, entries:[{seq, ago, ev, gap?}]}` — `ago` Minuten vor jetzt (`null` nur, falls der RTC-Zähler zurückgesprungen ist), `ev` Typnummer (`include/event_types.h`, Text in der UI unter `ev.<nr>`), `gap: true` = davor liegt eine Lücke mit unbekannter Dauer (Notfall); `?since=<seq>` liefert nur Einträge mit `seq > since` — die UI fragt mit `since=lastSeq` (nicht `next`) und lädt so nur Neues nach (`svelte-ui/src/lib/eventLogSync.js`, getestet in `run.sh`) |
| `/get_tsf_fallback`, `/get_rds_clock`, `/get_rtc_crystal` | GET | Detailstatus der Zeitquellen; TSF: `storedAps`, `lastSnapshotMs` (ms her, aus dem neuesten NTP-Bezug der Liste; 0 = keiner oder Uhr ungültig), `lastCalcResult`, `lastCalcAps`, `lastCalcDeviationMs` (Mittel), `lastCalcMaxDevMs` (Maximum), Reichweite ohne NTP `reachS` (s ab dem letzten Snapshot, Median der Router mit bekanntem Gang), `reachAps` (0 = noch keine), `nis` (Ehrlichkeit des Gang-Filters × 100, ≈ 100 = Annahmen stimmen), `storedNtpAps` (Generation 0), `storedDriftAps` (mit bekanntem Gang), `lastCalcGen`, `aps` (`[{id, rssi, gen, ch, up, drift, hist}]`, je Router eine Zeile, `id` = letzte 3 Bytes der BSSID (mehr ist nicht gespeichert), `rssi` = Signal beim Bezug, `ch` = zuletzt gehörter Kanal, `up` = Laufzeit des Routers beim Bezug in s (= TSF-Zählerstand), Gang in ppb, `sd` = seine Unsicherheit in ppb) (siehe [tsf-uhrzeit.md](tsf-uhrzeit.md)); Snapshots nur automatisch nach NTP, kein Auslöser von Hand |
| `/set_time` | POST | `{"unixMs": Date.now()}`: Uhrzeit des verbundenen Geräts übernehmen (2020–2100, sonst 400). Auftrag für `loop()`, die Wartezeit seit dem Empfang wird aufgeschlagen (`setClockFromClient()` in `clock_sync.cpp`); Quelle `client`, zählt wie NTP/RDS als gültige Zeitquelle, erzeugt aber keinen TSF-Snapshot |
| `/trigger_ntp_sync` | POST | NTP von Hand: `requestTimeSync()` verbindet bei Bedarf das Heimnetz und fragt NTP; 409 ohne gespeichertes Heimnetz; scheitert NTP, läuft wie immer der TSF-Fallback (Ergebnis über `/get_system_info` → `clock.ntpAt`/`tsfAt`) |
| `/get_speech` | GET | Ansage-Paket: `{"total","used","valid","busy","error","known":[{"id","parts"}],"ids":[{"id","parts","clips":[{"n","ms","bytes"}]}]}` — Verzeichnis stückweise aus dem Flash ([audio.md](audio.md) → Ansagen) |
| `/upload_speech_pack` | POST | ganzes Ansage-Paket als roher Body; zu groß → 413 vor dem Löschen; Kopf erst nach Längen-, CRC- und Gesamtprüfung → sonst 400 und kein gültiges Paket; Antwort wie `/get_speech` |
| `/play_speech` | POST | `{"id","n"}`: Variante anhören (Uhrzeit: „Es ist“ + jetzt); 404 ohne Variante, 409 ohne Paket oder bei RDS an |
| `/play_sound` | POST | `{"sound"}`: Klang 20 s probehören (Auftrag `STATE_CHANGE_PLAY_SOUND`, Ende in `processWebCommands()`); `{"sound":0}` beendet die Probe; 400 bei unbekannter Nummer, 409 bei RDS an |
| `/get_speaker` | GET | `{"on","playing","sound","underruns"}`: Schalter aus dem Schnappschuss, Ton-Zustand aus `audio.cpp` |
| `/speaker_test` | POST | Probeton: Auftrag `STATE_CHANGE_SPEAKER_TEST` → `audioPlay(SOUND_CHIME)`, nach 3 s `audioStop(300)` in `processWebCommands()`; geht auch bei ausgeschaltetem Lautsprecher (Verdrahtung prüfen); 409, wenn RDS an ist |
| `/trigger_rds_sync` | POST | RDS von Hand: `requestRdsSync()` startet sofort einen Suchlauf, unabhängig von Zeitplan und NTP-Stand; 409, wenn RDS aus oder kein Modul da ist (Ergebnis über `clock.rdsAt`, `rdsNextInS` = 0 solange er läuft) |
| `/search_rtc_crystal` | POST | 32-kHz-Quarz suchen (≤ 2 s in `rtcCrystalLoop()`; Ergebnis über `/get_rtc_crystal`: `searching` false = fertig, dann `available`, `freqHz`); 409, wenn der Quarz schon Taktquelle ist |
| `/trigger_wifi_scan` | POST | WLAN-Suche starten (409 wenn Suche/Test läuft oder die Anfrage übers Heimnetz kam — Suche und Test trennen kurz das Heimnetz) |
| `/get_wifi_scan` | GET | `{"status":"idle\|running\|done\|failed","networks":[{ssid,rssi,secure}]}`, stärkstes zuerst, max. 20 |
| `/test_wifi` | POST | `{"slot":1\|2,"ssid":…,"password":…}` Verbindungstest; `******` = gespeichertes Passwort des Feldes |
| `/get_wifi_test` | GET | `{"status":"idle\|running\|done","result":"ok\|wrong_password\|not_found\|timeout\|failed"}` |
| `/trigger_wifi_tune` | POST | Messlauf der WLAN-Optimierung mit dem gespeicherten externen WLAN starten (14 Sendeleistungen × HT20/HT40, je 1 Versuch); 409 = Suche/Test/Optimierung läuft. Auch über das Heimnetz: Die Lampe ist dort während des Laufs nicht erreichbar und verbindet danach wieder (Sitzung, auf dem Kanal des Hotspots); die Oberfläche fragt `/get_wifi_tune` einfach weiter ab |
| `/get_wifi_tune` | GET | `{"status":"idle\|running\|done","result":"none\|done\|no_network","step","total","runs","ch" (Router-Kanal des letzten bzw. laufenden Laufs),"combos":[{tx (dBm), bw (20\|40), ok, tries, ms (Mittel bis zur IP), rssi (Mittel), reason (letzter Fehlergrund), loss (Ping-Verlust Router %, -1 = nie gepingt), ping (ms), best (Empfehlung), HT40 mit Handy-Phasen zusätzlich apOk, apTries, apLoss, apPing, apKbps}], phone}`, summiert über alle Läufe (NVS `wifiTune1`), nur Kombinationen mit Versuchen |
| `/clear_wifi_tune` | POST | gesammelte Messwerte löschen (neuer Standort); 409 = Lauf aktiv |
| `/wifi_speedtest?n=<Byte>` | GET | Testdaten (Standard 32 KB, 1–256 KB, nie gecacht) für die Handy-Phase der Optimierung; die Lampe zählt während eines Laufs mit und pingt den Abrufer an, sonst ohne Wirkung |
| `/update` | POST (multipart) | OTA: ohne Parameter das Update-Paket (`lisas-lamp-update.bin`, Firmware + Oberfläche, MD5-geprüft); zum Debuggen einzeln `?target=firmware` (firmware.bin) oder `?target=fs` (littlefs.bin). Über den Hotspot oder angemeldet (Header `X-Lamp-Token`), Origin muss passen; danach Neustart, Hotspot bleibt an (siehe [build-und-deploy.md](build-und-deploy.md)) |
| `/restart`, `/factory_reset` | POST | Neustart bzw. Werksreset (verzögert) |

### Zugriff und Anmeldung

Solange die Bediensitzung läuft, ist die Lampe auch im Heimnetz verbunden ([wlan-und-zeit.md](wlan-und-zeit.md#heimnetz-zugang)).
Wer dort angemeldet bedient, schließt damit den Hotspot (die Sitzung läuft weiter, siehe dort).
Schutz bietet das Hotspot-Passwort (`src/auth.cpp`, Prüfung in `checkAccess()` in `src/captive_portal.cpp`):

- **Über den Hotspot** (lokale Adresse `4.3.2.1`, `requestFromHotspot()`): alles ohne Anmeldung — wer
  verbunden ist, kennt das Passwort.
- **Über das Heimnetz ohne laufenden Hotspot** (die Lampe ist dann nur kurz zum Zeitabgleich verbunden):
  nichts, auch nicht die Seite (403, `homeAccessOpen()`; `/events` 401).
- **Über das Heimnetz, Hotspot mit Passwort:** App-Routen, `/events` und `/update` nur mit gültigem Token im
  Header `X-Lamp-Token` (`/events`: Parameter `?token=`, EventSource kann keine Header setzen), sonst
  401 `{"status":"auth"}`. Das Token holt die Oberfläche einmal mit dem Hotspot-Passwort über `/login` und
  speichert es im `localStorage` (`svelte-ui/src/lib/api.js`, Seite `Login.svelte`, Passwort per Augen-Knopf
  sichtbar). Es ist unbegrenzt gültig
  (128 Bit Zufall, NVS `authTok1` mit SHA-256 des Passworts): Ändert sich das Hotspot-Passwort (auch durch
  Werksreset oder zurückgesetzte Einstellungen), entsteht ein neues und alle Geräte sind abgemeldet.
  Vergleiche laufen in gleichbleibender Zeit, nach 5 falschen Passwörtern ist `/login` 1 min gesperrt.
  **Abmelden** (Einstellungen → Persönlich, nur über das Heimnetz sichtbar): vergisst das Token nur auf diesem
  Gerät (`logout()` in `api.js`) und zeigt die Anmeldung; andere Geräte bleiben angemeldet.
  **Beim Laden** prüft die Oberfläche das gespeicherte Token zuerst mit `/ping` (`App.svelte`, `authorized`):
  Erst nach einer 200-Antwort erscheint das Portal und es werden Daten (`/get_config`, `/get_system_config` …)
  und `/events` abgefragt; bei 401 kommt direkt die Anmeldung. Bis dahin bleibt die Seite leer (nach 1 s ein
  Ladehinweis) — so blitzt das Portal ohne gültiges Token nicht mehr kurz auf. Die Seite selbst (`/`, `app.js`)
  bleibt offen, weil das Token im `localStorage` beim Seitenaufruf nicht mitgeschickt werden kann; sie enthält
  keine Daten. Wird später eine Anfrage mit 401 beantwortet, schließt die Oberfläche die Push-Verbindung.
- **Über das Heimnetz, Hotspot ohne Passwort:** wie am Hotspot, ohne Anmeldung (dann kann jeder im Heimnetz
  und in Funkreichweite alles ändern).
- Offen sind immer: Seite, Bilder, `/login` (`Route::open`) und die Captive-Portal-Weiterleitungen.

Der Browser speichert das Token je Adresse: Ändert der Router die IP der Lampe, muss man sich einmal neu
anmelden (feste IP im Router vermeidet das). Die Verbindung ist unverschlüsseltes HTTP — Passwort und
Token sind im Heimnetz mitlesbar.
