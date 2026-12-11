# WLAN und Uhrzeit

_Stand: November 2026_

Die Lampe braucht die Uhrzeit für Wecker und Feier-Modus. Sie kommt bevorzugt per **NTP** über ein
externes WLAN; ohne WLAN helfen **gespeicherte Zeit**, **TSF-Fallback** (WLAN-Beacons) und optional
**RDS** (UKW-Radio). Code: `src/wifi_controller.cpp`, `src/captive_portal.cpp`, `src/tsf_clock.cpp`,
`src/rds_clock.cpp`.

---

## WLAN-Modi

| Modus | Wann | Hotspot sichtbar |
|---|---|---|
| **STA** | Heimnetz nur für den NTP-Abgleich: Einschalten/Aufwachen und automatisch (Standard alle 5 h, einstellbar; nur mit eingetragenem Heim-WLAN) | nein |
| **AP** | Hotspot: langer Tastendruck (2 s), ohne Heim-WLAN oder mit ausgeschaltetem „Heimnetz mit dem Hotspot verbinden“ | ja |
| **APSTA** | Hotspot mit eingetragenem Heim-WLAN und eingeschaltetem `homeWithHotspot` (**Heimnetz-Zugang**, siehe unten), oder Hotspot und Abgleich gleichzeitig | ja |

`startWifi(true)` schaltet den Hotspot ein und verbindet — mit eingetragenem Heim-WLAN und eingeschaltetem
`homeWithHotspot` — gleich auch das Heimnetz (APSTA); `startWifi(false)` nur das Heimnetz für einen Abgleich. Der Hotspot startet **nur** per
langem Tastendruck (oder nach einem Update über die Weboberfläche). Ohne Heim-WLAN bleibt das WLAN nach dem
Start aus.

### Heimnetz-Zugang

Einstellbar unter **WLAN → Hotspot → Heimnetz mit dem Hotspot verbinden** (`homeWithHotspot`, **Standard an**; ausgeschaltet verhält sich alles wie vor dem Heimnetz-Zugang: Hotspot
allein, Oberfläche im Heimnetz gesperrt (403), ein laufender Abgleich trennt wie geplant;
darunter der Hinweis auf den gemeinsamen Kanal). Ausschalten trennt ein bestehendes Heimnetz neben dem Hotspot
sofort (`homeWithHotspotChanged()`, ein laufender Abgleich darf fertig werden); Einschalten verbindet bei
laufendem Hotspot sofort — nur auf dessen Kanal (`homeReconnectOnApChannel()`, Probe), sonst ab dem nächsten
langen Druck.
Ist es an, bleibt die Lampe mit dem Heimnetz verbunden, solange der Hotspot läuft. Die Weboberfläche ist dann auch unter
ihrer Heimnetz-Adresse erreichbar (Einstellungen → WLAN zeigt sie unter dem SSID-Feld als Link). Geht der
Hotspot aus (Laufzeit, „kein Gerät“, Drehknopf), geht das Heimnetz mit aus (`apOff()` →
`dropStaAfterSync()`); nur ein Abgleich, der schon vor dem langen Druck lief, darf noch fertig werden — der
NTP-Versuch der Sitzung selbst endet mit ihr (`s_syncOfSession`).

**Bediensitzung** (`s_session`, `homeLoop()`): Der lange Druck startet eine Sitzung, sie endet mit dem Hotspot.
Alles, was früher am Hotspot hing (Heimnetz-Zugang, Anmeldung über das Heimnetz, Abschaltregeln, Komet), hängt
an ihr; der Hotspot ist nur ein Teil davon (`s_sessionAp`). Er geht zu, sobald er überflüssig ist (siehe
**Hotspot zu bei Bedienung über das Heimnetz**).
Ablauf mit Heimnetz-Zugang — der Hotspot startet erst, wenn der Kanal feststeht, und wechselt ihn danach nicht:

1. **Probe** (`HOME_PROBE`): aktive Suche nur auf dem zuletzt bekannten Router-Kanal (`NetLast.staCh`, 150 ms).
   Gefunden wird Heimnetz oder Ersatz-WLAN (stärkstes Signal).
2. **Suche** (`HOME_SCAN`): nicht gefunden oder Kanal unbekannt → einmal alle Kanäle (120 ms je Kanal, ≈ 2,3 s).
   Lässt sich die Suche nicht starten (Treiber noch „im Verbindungsaufbau“), wird sie bis 1 s lang neu versucht.
3. **Hotspot** auf dem Kanal des gefundenen Routers, sonst auf dem beim Start gewählten Kanal (`s_wifiChannel`).
4. **Anmeldung** (`HOME_CONNECT`) mit Kanal und Router-Adresse (BSSID), ohne Suche und ohne die Wiederholungen der
   Arduino-Bibliothek (`setAutoReconnect(false)`), höchstens 5 s (`HOME_CONNECT_MS`). Lehnt der Router ab, wird
   innerhalb dieser Zeit auf demselben Kanal neu versucht (schwaches Signal lehnt oft einmal ab), außer bei
   Grund 201 (Router weg — dann suchte der Treiber auf allen Kanälen).
5. Verbunden (`HOME_UP`): NTP über diese Verbindung (Zeitlimit `STA_SYNC_TIMEOUT_MS`).

Scheitert ein Schritt oder geht die Verbindung später verloren, wird die Heimnetz-Schnittstelle abgeschaltet
(`homeStop()`, Ereignisse „Heimnetz nicht gefunden / Anmeldung gescheitert / Heimnetz verloren, nur Hotspot“)
und bis zum nächsten langen Druck **nicht** neu versucht — jeder Versuch hieße Suche, die den Hotspot-Kanal
verlässt. Läuft beim langen Druck gerade ein Abgleich, übernimmt die Sitzung dessen Verbindung (verbunden) bzw.
bricht seinen Verbindungsaufbau ab und sucht selbst. Während der Sitzung warten der automatische Zeitabgleich
(`checkWifiStart()`, danach gleich nachgeholt, falls fällig) und die TSF-Erfassung (`wifiSessionActive()`,
`tsfCancelCapture()` verwirft beim Start eine laufende) bis zu ihrem Ende; ein Abgleich von Hand ohne Heimnetz-
Verbindung wird dann nicht ausgeführt. Gemessen (Test-ESP, `test/hw/test_sitzung.py`): Router da → Hotspot 0,4 s,
Adresse 1,6 s; anderer Kanal → 2,6 s / 3,7 s; Router aus → Hotspot 2,6 s; falsches Passwort → aufgegeben nach 5,3 s.

- **Abgleich nebenbei:** Jede Verbindung mit dem Heimnetz fragt NTP (`GOT_IP`). Beim Heimnetz-Zugang bleibt
  die Verbindung danach bestehen; der TSF-Snapshot (bzw. nach gescheitertem NTP der TSF-Fallback) wartet bis
  zum Ende der Sitzung und darf dann den Kanal wechseln (das Heimnetz wird dafür nur getrennt, danach
  abgeschaltet). Antwortet NTP nicht, zählt der Abgleich als gescheitert, die Verbindung bleibt trotzdem.
- **Verbindung weg oder Aufbau gescheitert:** Die Heimnetz-Schnittstelle wird ganz abgeschaltet (APSTA → AP),
  der Hotspot läuft allein weiter. Eingeschaltet, aber unverbunden störte sie die Anmeldung am Hotspot
  (gemessen 24.11.2026 mit unerreichbarem Heimnetz: 5 von 8 Einwahlen, ohne Schnittstelle 12 von 12).
  Neu versucht wird erst mit dem nächsten langen Druck (früher gestaffelt alle 1–10 min mit Suche auf allen
  Kanälen — der Hotspot war dabei jedes Mal einige Sekunden kaum erreichbar). Ein Verlust zählt nicht als
  gescheiterter Abgleich.
- **Bedienung über das Heimnetz** zählt wie am Hotspot: echte Anfragen verlängern die Hotspot-Laufzeit
  (`noteWebActivity()`), jede Anfrage (auch Polling) gilt für die 1-min-Regel als Gerät (`noteHomeRequest()`)
  und beendet die Warte-Animation der Lampe.
- **Hotspot zu bei Bedienung über das Heimnetz:** Kommt in der Sitzung eine angemeldete Anfrage über das Heimnetz
  (gültiges Token bzw. Hotspot ohne Passwort; Seite, Bilder und `/login` zählen nicht — `noteHomeAuthorizedUse()`
  in `checkAccess()`), hängt kein Gerät am Hotspot und ist das Heimnetz verbunden, schließt `homeApLoop()` den
  Hotspot (APSTA → STA, Ereignis „Hotspot aus: Bedienung über das Heimnetz“). Die Sitzung läuft weiter: Heimnetz-
  Zugang, Laufzeit und „1 min ohne Gerät“ (Anfragen übers Heimnetz) gelten wie vorher. Hängt jemand am Hotspot,
  bleibt er offen. **Wieder auf** geht er (`sessionApReopen()` bzw. `homeStop()`, Ereignis „Hotspot wieder an“)
  auf seinem bisherigen Kanal, wenn das Heimnetz wegfällt, „Heimnetz mit dem Hotspot“ ausgeschaltet wird oder
  jemand ihn ausdrücklich startet (langer Druck, `ap on`). Danach bleibt er bis zum Ende der Sitzung offen
  (`s_apKeep`). Suche und Test der WLANs gehen nur über den Hotspot — dafür einmal lang drücken.
- **WLAN-Optimierung über das Heimnetz** geht: Die Lampe ist dort während des Laufs (3–5 min) nicht erreichbar,
  danach verbindet die Sitzung sie wieder auf dem Kanal des Hotspots (`endTool()` → `homeReconnectOnApChannel()`);
  das Ende des Laufs zählt als Bedienung (Hotspot-Laufzeit). Die Oberfläche fragt weiter ab, unterdrückt so lange
  die Meldung „Verbindung verloren“ (`expectedOffline`) und zeigt danach die Tabelle. Behält der Router die
  Adresse nicht bei, kommt die Seite nicht zurück (dann über den Hotspot öffnen).
- **WLAN-Suche und -Test** trennen kurz das Heimnetz und gehen deshalb nur über den Hotspot
  (im Heimnetz 409, die Oberfläche sperrt die Knöpfe und sagt warum).
- **Nur mit Hotspot:** Ist die Lampe ohne Hotspot im Heimnetz (automatischer Zeitabgleich), beantwortet sie
  dort keine Anfragen (403).
- **Anmeldung:** siehe [architektur.md](architektur.md#zugriff-und-anmeldung).

**Ein gemeinsamer Funkkanal:** Der ESP32-C3 hat nur ein Funkteil. Im APSTA-Modus laufen Hotspot und
Heimnetz deshalb zwangsläufig auf **demselben Kanal** – den bestimmt der Router. Damit der Hotspot nicht
umziehen muss (Geräte am Hotspot verlören dabei kurz die Verbindung), sucht die Sitzung den Router, bevor der
Hotspot startet, und startet ihn gleich auf dessen Kanal (siehe Bediensitzung). Liegt der Router auf einem
stark belegten Kanal, ist auch der Hotspot schlechter zu finden — die Oberfläche weist unter
**WLAN → Hotspot** darauf hin. Für Hardware-Tests heißt das: nach einem Neustart erst den
Abgleich abwarten ([testrig.md](testrig.md), `wait_boot_done()`).

Kanal und Adresse beider Netze liefert `/get_net_info` (aktuell, oder die zuletzt bekannten, wenn ein Netz
aus ist); die Oberfläche zeigt sie unter Hotspot-Name bzw. Heimnetz-SSID.

**Ein gemeinsamer Funkkanal:** Der ESP32-C3 hat nur ein Funkteil. Im APSTA-Modus laufen Hotspot und
Heimnetz deshalb zwangsläufig auf **demselben Kanal** – den bestimmt der Router. Während einer Sitzung
startet deshalb kein Zeitabgleich, der den Router erst suchen müsste (er wartet bis zum Ende der Sitzung).

Nach dem Speichern der WLAN-Einstellungen startet nur der betroffene Modus neu (`web_commands.cpp`):
geänderter Hotspot-Name/-Passwort → `restartAccessPoint()` (nur wenn er läuft); geänderte externe WLANs →
`restartStaSync()` (neuer Abgleich mit den neuen Daten; während einer Sitzung nur auf dem Kanal ihres Hotspots,
bzw. eine neue Suche, wenn der Hotspot noch nicht läuft).

| Einstellung | Wert |
|---|---|
| Hotspot-IP | `4.3.2.1` (öffentlicher Bereich, Samsung-Geräte akzeptieren sonst das Captive Portal nicht) |
| Max. Geräte im Hotspot | 4 |
| Sendeleistung / Bandbreite | **Eine** Sendeleistung für Hotspot und Heimnetz (`txPower` in den Einstellungen, Standard 8,5 dBm — das Funkteil sendet ohnehin nur mit einer Leistung), gesetzt beim Hotspot-Start (`startAccessPoint()`), vor jedem Verbinden (`applyStaRadio()`), danach wieder (`restoreApTxPower()`; die Optimierung probiert vorübergehend andere) und sofort beim Speichern in den Einstellungen (`applyRadioSettings()`; eine geänderte Bandbreite startet den laufenden Hotspot bzw. das laufende Heimnetz kurz neu, weil sie beim Start bzw. Anmelden gilt — kein Neustart der Lampe). Bandbreite je Schnittstelle, Werte 0 = Treiber-Standard / 20 / 40: Hotspot `apBandwidth` (Strecke Handy ↔ Lampe, Standard HT40, gesetzt in `startAccessPoint()`), Heimnetz `staBandwidth` (Strecke Lampe ↔ Router, Standard = Treiber-Voreinstellung, gesetzt in `applyStaRadio()`). Genutzt wird HT40 nur, wenn das Funkteil auch einen zweiten Kanal hat (Anzeige „genutzt: …“ je Feld, `/get_net_info` `ap.bw`/`sta.bw`). Vom Benutzer gewählt, Messhilfe **WLAN-Optimierung** (siehe unten). WLAN-Schlafmodus aus (aus Messungen ermittelt). Mit der Standardleistung scheitert die Anmeldung am Router mit Grund 2 (Anmeldung abgelaufen). CPU-Takt fest 160 MHz: mit 80 MHz war die Weboberfläche nach jeder Einwahl in den Hotspot erst nach 10–20 s erreichbar (Paketverlust; Begründung und Entscheidung in [hardware.md](hardware.md#cpu-takt-fest-160-mhz)) |
| Kanal | Hotspot allein: beim Einschalten der beste aus 1/6/11 per Scan, im RTC-Speicher gemerkt → nach Deep Sleep kein Scan. Mit Heimnetz: der Kanal des Routers (zuletzt bekannter aus NVS `netLast1`) |
| Standard-Zugangsdaten | aus `include/secrets.h` (siehe [README](../README.md)) |

### Automatischer Start und Stopp

Die drei Zeiten stehen in `SystemSettings` und sind in der Weboberfläche einstellbar: Hotspot-Laufzeit
unter **WLAN → Hotspot**, NTP-Server und die beiden NTP-Intervalle unter **Synchronisation → NTP**, das RDS-Intervall unter
**Synchronisation → RDS**. Sie wirken ab der
nächsten Prüfung, ohne WLAN-Neustart. Den Stand (Bezug der Uhrzeit mit geschätzter Abweichung, letzte und
nächste NTP-/RDS-Abgleiche) zeigt der **Systemmonitor** in der Gruppe *Uhr*. Von Hand unter **Synchronisation → Jetzt synchronisieren** je Quelle ein Knopf: **von NTP**, **von RDS**
(sofortiger Suchlauf; automatisch springt RDS dagegen erst an, wenn der letzte NTP-Erfolg über 24 h her ist
oder es nie einen gab) und **vom Gerät**: stellt die Uhr auf die Uhrzeit des Handys
(`POST /set_time`); das erzeugt keinen TSF-Snapshot, weil die Handyzeit nicht NTP-genau sein muss.

| Einstellung (`SystemSettings`) | Standard | Bereich | Wirkung |
|---|---|---|---|
| `apTimeoutMin` | 10 min | 0–1440 | Hotspot-Laufzeit ohne Bedienung; 0 = unbegrenzt |
| `syncIntervalMin` | 300 min (5 h) | 5–720 | nächster Zeitabgleich, wenn der letzte geklappt hat |
| `syncRetryMin` | 300 min (5 h) | 5–720 | nächster Versuch, wenn der letzte fehlgeschlagen ist |
| `ntpServer` | `pool.ntp.org` | 1–3 durch Komma getrennt, zusammen ≤ 63 Zeichen (je Eintrag Buchstaben, Ziffern, `.`, `-`); gespeichert als `a, b, c` | NTP-Server-Liste, der erste erreichbare wird genutzt; kein fester Rückfall (SNTP kann höchstens 3). Änderung stellt SNTP sofort um (`applyNtpServer()`) |
| `rdsIntervalMin` | 1440 min (24 h) | 60–1440 | RDS: neuer Abgleich nach einem Erfolg (nach „kein Sender“ fest 1 h) |
| `staRetries` | 3 | 0–10 | Wiederholungen je WLAN innerhalb eines Abgleichs (Heimnetz, dann Ersatz-WLAN); insgesamt gilt das 1-min-Zeitlimit, danach zählt der Abgleich als fehlgeschlagen |

`checkWifiStop()` prüft beide Modi getrennt:

- **Hotspot ohne Gerät:** 1 min kein Gerät im Hotspot und keine Anfrage über das Heimnetz → Hotspot aus
  (`STOP_WIFI_AFTER_MS`), das Heimnetz mit; ein laufender Abgleich übers Heimnetz darf fertig werden. War schon ein
  Gerät da (`s_sessionHadClient`), läuft diese Minute ohne blauen Kometen (`isApWaitingForClient()`); den gibt es
  ohnehin nur in einer Sitzung, die per Knopf gestartet wurde (`startWifi(true, true)`). Ein langer Druck in
  einer laufenden Sitzung zeigt ihn 2,4 s als Bestätigung (`isWifiConfirmActive()`) und startet diese Minute und
  die Hotspot-Laufzeit neu.
- **Heimnetz-Zeitlimit:** Ein Abgleich, der nach 1 min (`STA_SYNC_TIMEOUT_MS`, gezählt ab `beginSta()`) weder
  geklappt noch aufgegeben hat, gilt als gescheitert (`syncFailed()`, siehe unten). Gilt nur, solange ein
  Abgleich läuft (`s_syncInProgress`), nicht während WLAN-Suche/-Test und nicht, solange nach Erfolg noch der
  TSF-Snapshot läuft.
- **TSF bei jedem Sync-Versuch:** Erfolg → TSF-Snapshot (neue Bezugspunkte), danach `dropStaAfterSync()`.
  Fehlschlag (Fehlversuche oder Zeitlimit) → `syncFailed()`: Verbindungsversuch beenden, Funkteil im
  STA-Modus lassen, `requestTsfFallback()` (Uhrzeit aus den Bezugspunkten, neu gestartete APs neu
  basieren), erst danach schaltet `dropStaAfterFail()` das Heimnetz ab. Ist TSF aus oder die Liste leer,
  geht das Heimnetz sofort aus. Läuft der Hotspot (Heimnetz-Zugang), bleibt es an und wird später neu
  verbunden.
- **Hotspot-Laufzeit:** `apTimeoutMin` ohne Bedienung → Hotspot aus, auch wenn ein Gerät verbunden bleibt.
  Handys bleiben oft im Hintergrund verbunden; ohne dieses Limit liefe der Hotspot ewig und verhinderte
  den Deep Sleep. Jede echte Anfrage an die Weboberfläche startet die Laufzeit neu (`noteWebActivity()`
  in `captive_portal.cpp`); automatisches Nachfragen der geöffneten Seite (Polling: Verbindungsprüfung,
  aktive Szene, Systemmonitor, Ereignisprotokoll, RDS — von der UI mit dem Header `X-Background`
  gekennzeichnet, siehe `getJson(url, { background: true })` in `svelte-ui/src/lib/api.js`) und
  Captive-Portal-Prüfungen zählen nicht. Bei **0** gelten weder die Laufzeit noch
  die 1-min-Regel für den Hotspot: er bleibt an, bis er per Drehknopf ausgeschaltet wird — solange gibt
  es keinen Deep Sleep.
- **Zeitabgleich (unabhängig vom Hotspot):** `checkWifiStart()` ist der einzige Zeitgeber fürs Heimnetz.
  `nextSyncIntervalMs()` nach dem Ende der letzten Heimnetz-Phase (STA aus) startet einen neuen Versuch:
  WLAN aus → nur STA; Hotspot läuft → STA wird dazugeschaltet (APSTA), der Hotspot bleibt. Während WLAN-Suche/-Test ruht er. Ob der letzte Versuch geklappt hat, merkt sich `s_lastSyncOk`: `beginSta()` setzt
  es auf „fehlgeschlagen“, erst die NTP-Antwort auf „erfolgreich“. Danach gilt `syncIntervalMin` bzw.
  `syncRetryMin`; ohne eingetragenes Heim-WLAN immer `syncIntervalMin`.
- **Nach dem Einschalten (Stromausfall):** Solange seit dem Einschalten noch keine Quelle (NTP, TSF, RDS)
  die Uhr gestellt hat, stammt sie nur aus dem NVS und kann um die Dauer des Ausfalls falsch sein. Weil
  meist auch der Router neu startet, scheitert der erste Versuch oft. Dann folgen die Versuche gestaffelt
  nach 1, 2, 5, 10 und danach alle 30 min (höchstens `syncRetryMin`), statt erst nach `syncRetryMin`.
  Der Zähler `s_failsSincePowerOn` liegt im RTC-Speicher und zählt über den Deep Sleep weiter
  (`clockSyncedSincePowerOn()` in `clock_sync.cpp`).
- **Deep Sleep:** `checkToGoSleep()` schläft höchstens `nextSyncIntervalMs()`; nach dem Timer-Wakeup
  startet `setup()` den STA-Abgleich. Der RTC-Drift-Vorlauf (5 min + Drift über die Schlafdauer) gilt nur
  für Wecker und Party-Tage. Ein langes Intervall bedeutet mehr Drift zwischen zwei Abgleichen (interner
  RC-Takt ca. 1,5 %: 12 h ≈ 11 min); das Maximum von 720 min hält außerdem die NTP-Zeit unter der
  24-h-Grenze, ab der sie als veraltet gilt.
- **Ohne Hotspot nur für NTP:** Nach erfolgreichem NTP-Abgleich (und dem anschließenden TSF-Snapshot) trennt
  `dropStaAfterSync()` die Heimnetz-Verbindung, wenn kein Hotspot läuft (WLAN aus). Läuft er, bleibt sie
  (Heimnetz-Zugang). Ohne Hotspot ist die Weboberfläche nicht erreichbar.
- Der Webserver wird nur einmal gestartet und läuft weiter; nur das WLAN wird an- und abgeschaltet.

### Wiederverbinden

```
Verbindung zum externen WLAN verloren
  ├─ bis zu 3 Wiederholungen (der WLAN-Stack verbindet selbst neu)
  ├─ danach: Fallback-WLAN, falls eingetragen
  ├─ sonst: syncFailed() → TSF-Fallback rechnet → Heimnetz aus
  └─ nächster Versuch nach syncRetryMin (checkWifiStart)
  (Der Treiber beginnt jede Suche auf dem zuletzt bekannten Router-Kanal und findet ihn dort meist sofort.)

Bediensitzung (Hotspot nach langem Druck)
  └─ Heimnetz-Schnittstelle aus, bis zum nächsten langen Druck nur Hotspot — kein Neuverbinden, kein
     gescheiterter Abgleich
```

Jede Trennung steht im Ereignisprotokoll („Verbindung zum Heimnetz verloren“); den Grund des WLAN-Treibers
zeigt nur das serielle Log (`STA disconnected: reason N`, z. B. 2 = Anmeldung abgelaufen, 8 = selbst
getrennt, 15/204 = Passwort falsch?, 201 = Netz nicht gefunden).

### Captive Portal

Der DNS-Server beantwortet jede Anfrage mit `4.3.2.1`. Die Erkennungs-URLs der Betriebssysteme werden in
`captive_portal.cpp` abgefangen (Android `/generate_204`, Apple `/hotspot-detect.html`, Windows
`/connecttest.txt` und `/ncsi.txt`, Firefox `/canonical.html`, Windows 10 `/wpad.dat` → 404).
Unbekannte URLs leiten auf die Startseite um — nur am Hotspot; über das Heimnetz gibt es dafür 404.

---

## Uhrzeit-Quellen

| Quelle | Wann | Genauigkeit |
|---|---|---|
| **NTP** (einstellbar, Standard `pool.ntp.org`) | sobald das externe WLAN eine IP vergibt | Millisekunden |
| **Gespeicherte Zeit** (NVS) | beim Start, wenn die Uhr noch leer ist | Stand des letzten Speicherns (bei jedem Abgleich und vor jedem Deep Sleep) |
| **TSF-Fallback** | WLAN läuft, aber kein NTP | wenige Sekunden |
| **RDS** (optional) | kein WLAN, Schalter aktiv, Modul bestückt | Minutenauflösung |

Zeitzone: `CET-1CEST,M3.5.0,M10.5.0/3` (MEZ/MESZ mit automatischer Umstellung).
Im Deep Sleep läuft die Uhr über den RTC-Takt weiter (siehe [hardware.md](hardware.md)).

### NTP

1. IP erhalten → `syncTimeWithNTP()` merkt die aktuelle Uhrzeit und startet SNTP neu.
2. Sync fertig → Abweichung wird geloggt (`NTP sync: Abweichung +125ms`), Status „synchronisiert“,
   Zeit in NVS gesichert (`noteClockSync()`, ebenso nach RDS- und TSF-Abgleich), TSF-Snapshot ausgelöst.
3. Während der Sync gültig ist, wird die Zeit alle 30 min in NVS gesichert, außerdem direkt vor jedem
   Deep Sleep (`enterDeepSleep()`).
4. Liegt der letzte NTP-Sync über 24 h zurück, gilt er als veraltet (`NTP veraltet`).

Hinweis: `sntp_get_sync_status()` meldet „fertig“ nur einmal und setzt sich danach zurück. Der Status
wird deshalb im Sync-Callback gesetzt, nicht gepollt.

### Systemwarnungen

Ist **LEDs → LED-Warnungen aktiv** eingeschaltet und die Lampe an (Helligkeit > 0), zeigt sie:
- **rot**: keine gültige Uhrzeit (vor 2020),
- **gelb**: letzte erfolgreiche Zeitquelle (NTP, TSF oder RDS) über 24 h her bzw. seit dem Einschalten
  nach 30 min noch keine. Gerechnet wird mit den Abgleich-Zeitpunkten im RTC_NOINIT-Speicher (`clock_sync.cpp`, übersteht auch Neustart und Absturz, nicht aber ein Firmware-Update),
  damit die Warnung auch im Deep-Sleep-Betrieb erscheint (`millis()` beginnt nach jedem Aufwachen bei 0).

Eine ausgeschaltete Lampe wird durch Warnungen nie eingeschaltet.

---

## Funkwerte und WLAN-Optimierung (Einstellungen → WLAN)

Nach einem Standortwechsel kann die Verbindung zum Heimnetz mit den bisherigen Funkwerten scheitern (z. B.
Grund 2 „Anmeldung abgelaufen“ oder 34 „Router hört die Lampe schlecht“ bei schwachem Signal).

- **Funkwerte wählen:** Sendeleistung (alle Stufen des Treibers, 2–21 dBm, `TX_LEVELS` in `types.h`) und je
  eine Bandbreite für Hotspot und Heimnetz (Standard des Treibers, HT20, HT40) als Auswahlfelder; gespeichert
  über `/set_system_config` (`txPower` in 0,25 dBm, `apBandwidth` und `staBandwidth` je 0/20/40) in den
  Systemeinstellungen. Unter jedem Bandbreiten-Feld steht die Strecke (Handy ↔ Lampe bzw. Lampe ↔ Router) und
  die tatsächlich genutzte Bandbreite. Sie gelten sofort (siehe oben, `applyRadioSettings()`).
- **Kanal des Laufs:** Unter „Messlauf starten“ steht, auf welchem Kanal der laufende bzw. letzte Lauf misst
  (`ch` in `/get_wifi_tune`, im NVS mit den Messwerten): beim Start der zuletzt bekannte Router-Kanal, ab der
  ersten Verbindung der tatsächliche. Hotspot und Heimnetz teilen sich im Lauf diesen Kanal.
- **Messlauf als Entscheidungshilfe** (`requestWifiTune()` → `tuneLoop()` in `wifi_controller.cpp`, über den
  Ablauf der WLAN-Werkzeuge wie Suche und Test): jede Kombination aus 14 Leistungsstufen × HT20/HT40 einmal —
  Werte setzen, verbinden, bis zu 10 s auf die IP-Adresse warten, Zeit und Signal notieren, bei Erfolg den
  Router (Gateway) anpingen (10 Pings im Abstand von 100 ms, je bis 300 ms Wartezeit, `TUNE_PING_*`), trennen,
  0,5 s Pause. 28 Versuche. Anmeldefehler (202/15) brechen nicht ab: bei schwachem Funk kommen sie trotz
  richtigem Passwort vor (gemessen). Ping über `esp_ping` (ESP-IDF `ping_sock`, eigener Task, Ergebnis per
  Rückruf), der Hauptthread fragt nur ab (`tunePingStart/Done/Take`). Ein Ping vorweg zählt nicht (ARP).
  Gemessen am Gastnetz des Routers: Der Router beantwortet meist nur 9 von 10 Pings, bei jeder Stufe gleich
  — liegt am Router; der Vergleich zwischen den Stufen bleibt aussagekräftig.
- **Handy-Phase (Strecke Lampe → Handy):** War beim Start ein Gerät am Hotspot, folgt dem **HT40-Versuch** jeder
  Sendeleistung (Erfolg oder nicht) eine Phase von 3 s (`TUNE_AP_PHASE_MS`): Heimnetz trennen, Sendeleistung
  bleiben lassen, Testdaten zählen und das Handy anpingen. Testdaten gibt `/wifi_speedtest` **nur in der
  Handy-Phase** heraus, sonst sofort 204 (die Seite fragt nach 250 ms wieder): Lief der Download die ganze Zeit,
  belegte er den Kanal, während die Lampe den Router anpingt (gemessen 10–80 % Verlust ohne Muster). Nur einmal je Sendeleistung (nach dem HT40-Versuch), weil
  der Hotspot dabei mit seiner eingestellten Bandbreite (`apBandwidth`) sendet — die Lauf-Bandbreite gilt nur fürs
  Heimnetz; die HT20-Zeile hat deshalb keine Handy-Werte. Die
  Seite lädt während des ganzen Laufs ununterbrochen `GET /wifi_speedtest` (32 KB, `speedLoop()` in
  `Settings.svelte`); der Webserver zählt beim Füllen des TCP-Sendepuffers mit und merkt sich, wer die Daten
  abholt (`noteTuneApBytes()`) — diese Adresse wird gepingt. Weil das Zählen vor dem Empfang geschieht, bleibt
  ohne Verbindung höchstens ein Puffer (≈ 6 KB) hängen — eine Phase gilt erst mit Gerät am Hotspot und ab
  16 KB (`TUNE_AP_MIN_BYTES`) als Erfolg. Der Ping ans Handy läuft unter Last (die Seite lädt gleichzeitig),
  liegt also etwas höher als im Leerlauf. Ein Lauf dauert 3–5 min (≈ 2 min ohne Fehlschläge; jeder
  gescheiterte Versuch kostet 10 s). Gemessen wird nur die Richtung Lampe → Handy — genau die, die die eigene
  Sendeleistung beeinflusst.
  **Messung mit dem Test-Adapter (Standort: Router auf Kanal 6, Adapter neben der Lampe):** bis 17 dBm blieb
  der Adapter durchgehend verbunden, ab 18,5–19 dBm scheiterten Heimnetz-Versuch **und** Hotspot-Verbindung,
  bis der Lauf vorbei war; zum Adapter fiel der Durchsatz ab 15 dBm von ≈ 125 auf ≈ 40 KB/s und der Ping stieg
  von ≈ 10 auf ≈ 60 ms (`scripts/hotspot_tune_messung.py`).
  Deshalb verbindet sich ein Handy bei diesen Stufen erst nach dem Lauf wieder; die Lampe misst allein weiter
  und zählt die Phasen ohne Daten als Ausfall.
- **Tabelle (Einstellungen → WLAN):** zwei Spaltengruppen — „Router (STA)“: Breite, Erfolg (Verbindungen mit
  IP / Versuche, Tooltip: Zeit bis zur IP), Verlust (Pings ohne Antwort, bei Fehlschlag `#Grund`), Ping;
  „Handy (AP)“: Erfolg (Phasen mit Daten / alle), Verlust, Ping, KB/s (in HT20-Zeilen „–“). Je
  Sendeleistung ein Zeilenpaar, gescheiterte Zeilen blass, ● = gespeicherte Werte.
- **Messwerte summiert:** Erfolge, Versuche, Zeit bis zur IP, Signal, Pings und Handy-Werte je Kombination werden
  über alle Läufe addiert und im NVS gesichert (Schlüssel `wifiTune1`, `WifiTuneStats` ≈ 1,2 KB, überstehen
  Neustart und Stromausfall). Mehrere Läufe machen die Tabelle aussagekräftiger. **Tabelle löschen**
  (`/clear_wifi_tune`) setzt sie auf null — nach einem Standortwechsel. Ändert sich das Format, wird die
  Tabelle beim Laden verworfen (Größe passt nicht).
- **Übernommen wird nichts automatisch.** Die **Empfehlung** (`tuneBetter()`; Zeile hinterlegt und fett):
  höchste Erfolgsquote Router, dann Handy (HT20 zählt mit den Handy-Werten der HT40-Zeile derselben Leistung),
  dann weniger Verlust Router, dann Handy, dann kürzeste Zeit bis zur IP, dann geringste Leistung.
- **Gerät am Hotspot (das den Lauf gestartet hat):** Beim ersten Versuch wechselt der Hotspot auf den
  Kanal des Heimnetzes — das Gerät wird meist kurz getrennt und verbindet sich neu. Die Sendeleistung gilt
  fürs ganze Funkteil: Bei den Versuchen mit geringer Leistung sendet auch der Hotspot schwach. Beides stört
  den Lauf nicht: Er läuft allein in der Lampe, die Oberfläche fragt nur alle 2 s nach (bis 10 min) und
  übersteht Aussetzer; beim Öffnen der Seite zeigt sie die gespeicherten Messwerte und verfolgt einen
  laufenden Lauf weiter (`resumeTune()`). Während Suche/Test/Messlauf schaltet sich der Hotspot nicht ab
  („kein Gerät“ bzw. Laufzeit). Danach bekommt der Hotspot wieder die eingestellte Leistung (`restoreApTxPower()`, auch nach
  jedem Abgleich übers Heimnetz).
- Ein TSF-Snapshot oder NTP während des Laufs wird nicht ausgelöst.
- Ereignisprotokoll: „WLAN-Optimierung gestartet / Messlauf fertig / Messwerte gelöscht / fehlgeschlagen“
  (kein externes WLAN); je Versuch serielle Zeilen `WiFi tune: Schritt <n>, <dBm> dBm bw <20|40>`, dann
  `WiFi tune: … ok <ms> ms rssi <dBm>, ch <n>, <n> am Hotspot` bzw. `failed reason <n>`,
  `WiFi tune: … Router-Ping <Antworten>/<gesendet> <ms> ms` und mit Handy (HT40)
  `WiFi tune: … Handy ok|failed <B> B in <ms> ms (<KB/s> KB/s), ping <Antworten>/<gesendet> <ms> ms`. Jede An-/Abmeldung am Hotspot:
  `AP: Geraet verbunden|getrennt, Grund <n>, <n> am Hotspot, tx <dBm>, ch <n>[, tune Schritt <n>]`.

## TSF-Fallback (`src/tsf_clock.cpp`)

Uhr stellen ohne Internet aus den Beacon-Zählern (TSF) der WLANs in der Nähe. **Ausführlich mit
durchgerechnetem Beispiel über mehrere Tage: [tsf-uhrzeit.md](tsf-uhrzeit.md).** Kurzfassung:

```
Snapshot (Zeit bekannt):  unix_ref, tsf_ref, Gang   pro AP
Fallback (Zeit unbekannt): unix_jetzt = unix_ref + (tsf_jetzt − tsf_ref) · (1 − Gang)
```

- **Bei jedem NTP-Versuch:** Erfolg → Snapshot (Gang-Filter je Router: Prüfungen, Gang und Bezug aktualisieren);
  Fehlschlag → Fallback (Uhrzeit = Median der AP-Schätzungen, Ausreißer > 30 s raus, mindestens 3 APs;
  neu gestartete APs und Ausreißer werden neu basiert). Ohne Gerät am Hotspot über mehrere Kanäle
  (Snapshot alle, Fallback zuerst die der gespeicherten Router, je 300 ms), sonst 2 s auf dem aktuellen.
- **Je Router ein Eintrag:** Mehrere WLANs eines Routers (gleicher TSF-Zähler) zählen einmal.
- **Gangkorrektur:** Gang je AP gemessen zwischen zwei NTP-Snapshots mit ≥ 2 h Abstand, gemittelt.
- **Generation** je Bezug (0 = NTP, n = abgeleitet) nur zur Information; gerechnet wird mit allen.
- **Kein Snapshot von Hand:** Snapshots gibt es nur direkt nach einem NTP-Erfolg (sonst landete eine
  gedriftete Uhrzeit als NTP-Bezug in der Liste); „Uhr jetzt synchronisieren“ löst NTP und damit den
  Snapshot aus.
- Liste mit bis zu 24 Routern im NVS (Schlüssel `tsfData7`, 32 Byte je Router, dahinter die
  Zusammenfassung mit der Reichweite), je Router mit Kanal, Gang und dessen Unsicherheit (Kalman-Filter); neue Router erst ab −85 dBm.
- Erfolg zählt als gültige Zeitquelle für die Systemwarnung (nicht als NTP).
- Schalter: **TSF-Fallback** (Standard an).

## RDS-Uhrzeit (`src/rds_clock.cpp`, optional)

UKW-Sender übertragen in RDS-Gruppe 4A Datum und Uhrzeit in **UTC** (plus Ortszeit-Offset, der nur
informativ ist). Empfang über ein RDA5807M-Modul (I²C-Adresse 0x11, Pins in [hardware.md](hardware.md)).

```
OFF        → Modul einschalten
POWERING   → 300 ms warten, Chip initialisieren (antwortet er nicht → kein Signal)
TUNING     → je Kanal 500 ms, RSSI ≥ 25 → LOCKED, sonst nächster Kanal (87,5–108 MHz, 100 kHz)
LOCKED     → alle 100 ms RDS lesen; Zeit wird erst gesetzt, wenn zwei fehlerfreie CT-Pakete
             50–70 s auseinander liegen und zur tatsächlich vergangenen Zeit passen (±3 s)
DONE       → Modul aus; nach 24 h erneuter Abgleich
NO_SIGNAL  → Modul aus; nach 1 h neuer Versuch
```

- **Deep Sleep:** Ein laufender Abgleich hält die Lampe höchstens **3 min pro Wachphase** wach
  (`isRdsBusy()` in `checkToGoSleep()`). Danach darf sie schlafen; der Bandscan macht nach dem Aufwachen
  am gemerkten Kanal weiter (`s_resumeCh`). Der Zeitplan (nächster Versuch nach 24 h bzw. 1 h) liegt als
  Unix-Zeit im RTC-Speicher (`s_nextAttemptAt`) und gilt damit auch über den Deep Sleep hinweg. Ohne
  gültige Uhrzeit wird sofort versucht.

- Beim Einschalten (nicht nach Deep Sleep) wird das Modul kurz eingeschaltet und per I²C angefragt.
  Antwortet es nicht, läuft RDS nicht und der Schalter in der Weboberfläche ist gesperrt.
- Läuft nur ohne NTP und ohne externe WLAN-Verbindung; pausiert im APSTA-Modus.
- Der zuletzt gute Sender wird gespeichert und beim nächsten Mal zuerst versucht.
- Schalter: **RDS-Uhrzeit** (Standard aus).
