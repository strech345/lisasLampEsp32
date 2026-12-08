// event_types.h — Ereignistypen des Ereignisprotokolls (1 Byte pro Eintrag).
//
// Das Protokoll speichert statt eines Texts nur die Nummer des Typs (Ev) und den Zeitabstand zum vorigen
// Eintrag. Die Weboberfläche übersetzt die Nummer über den Schlüssel "ev.<nummer>" in de.js und en.js.
// Zahlenwerte, SSIDs, Versionen usw. erscheinen nur noch im seriellen Log.
//
// REGEL: Nummern NIE ändern oder neu vergeben — auch nicht für entfernte Typen. Neue Typen nur anhängen
// (nächste freie Nummer im passenden Block; ist er voll, die nächste freie Nummer überhaupt nehmen und hier
// notieren). Jeder neue Typ braucht einen Text in beiden Sprachdateien und einen Eintrag in evKnown().
//
// Blöcke (mit Reserve): 1-29 System/Neustart, 30-49 Lampenzustand/Szene, 50-79 Hinweise/Taster/
// Einstellungen, 80-129 WLAN/Hotspot/Test/Suche, 130-179 Uhr, 180-219 OTA, 220-229 Ton, 230-249 frei, 250-254 intern.
// 0 = ungültig. Neue Typen an das Ende ihres Blocks anhängen.
#pragma once
#include <stdint.h>

enum class Ev : uint8_t {
    NONE = 0, // ungültig / leer

    // --- 1-29 System / Neustart ---
    BOOT = 1, // "Boot" — Start der Firmware abgeschlossen
    LOG_FW_CHANGED = 2, // "(neu)" — Firmware geändert, Protokoll neu
    RESET_POWERON = 3, // "Reset: poweron" — Neustart: Stromversorgung eingeschaltet
    RESET_SOFTWARE = 4, // "Reset: software" — Neustart: per Software ausgelöst
    RESET_PANIC = 5, // "Reset: panic" — Neustart: Absturz (Panic)
    RESET_INT_WDT = 6, // "Reset: int_wdt" — Neustart: Interrupt-Watchdog
    RESET_TASK_WDT = 7, // "Reset: task_wdt" — Neustart: Task-Watchdog
    RESET_WDT = 8, // "Reset: wdt" — Neustart: sonstiger Watchdog
    RESET_BROWNOUT = 9, // "Reset: brownout" — Neustart: Spannungseinbruch
    RESET_DEEPSLEEP = 10, // "Reset: deepsleep" — Neustart: Aufwachen aus dem Tiefschlaf
    RESET_EXT = 11, // "Reset: ext" — Neustart: Reset-Pin
    RESET_USB = 12, // "Reset: usb" — Neustart: durch den USB-Anschluss (z. B. nach dem Flashen)
    RESET_UNKNOWN = 13, // "Reset: unknown" — Neustart: Grund unbekannt
    CRASH = 14, // "Crash: <task> pc <adresse>" — Absturz aus dem Core-Dump gemeldet (Task/Adresse nur seriell)

    // --- 30-49 Lampenzustand / Szene / LED-Anzahl ---
    STATE_DEFAULT = 30, // "State: x -> Default" — Lampenzustand: Normalbetrieb
    STATE_ALARM = 31, // "State: x -> Alarm" — Lampenzustand: Wecker
    STATE_GOOD_NIGHT = 32, // "State: x -> Good Night" — Lampenzustand: Gute Nacht
    STATE_ERROR = 33, // "State: x -> Error" — Lampenzustand: Hinweis rot
    STATE_SUCCESS = 34, // "State: x -> Success" — Lampenzustand: Hinweis grün
    STATE_WARNING = 35, // "State: x -> Warning" — Lampenzustand: Hinweis gelb
    STATE_SLEEP = 36, // "State: x -> Sleep" — Lampenzustand: Lampe aus, wartet auf Eingriff
    STATE_CELEBRATION = 37, // "State: x -> Celebration" — Lampenzustand: Feier
    STATE_SYS_ERROR = 38, // "State: x -> SysError: no time" — Lampenzustand: Systemfehler, keine Uhrzeit
    STATE_SYS_WARNING = 39, // "State: x -> SysWarning: stale NTP" — Lampenzustand: Systemwarnung, Zeitquelle zu alt
    STATE_AP_WAITING = 40, // "State: x -> AP waiting" — Lampenzustand: Hotspot wartet auf ein Gerät
    STATE_UNKNOWN = 41, // "State: x -> Unknown" — Lampenzustand: unbekannt (Absicherung)
    SCENE_CHANGED = 42, // "Scene <n>" — Szene gewechselt (Nummer nur seriell)
    LED_COUNT_CHANGED = 43, // "LED count: <n>" — LED-Anzahl per Web geändert (Zahl nur seriell)

    // --- 50-79 Hinweise / Taster / Einstellungen ---
    ALERT_START_ERROR = 50, // "Alert start: Error" — Hinweis gestartet: Fehler (rot)
    ALERT_START_WARNING = 51, // "Alert start: Warning" — Hinweis gestartet: Warnung (gelb)
    ALERT_START_OK = 52, // "Alert start: OK" — Hinweis gestartet: OK (grün)
    ALERT_STOP = 53, // "Alert stop: <typ>" — Hinweis beendet (Typ entfällt)
    CONFIG_REPAIRED = 54, // "Config repaired after load" — Konfiguration nach dem Laden repariert
    CONFIG_REJECTED = 55, // "Config update rejected" — Konfigurationsänderung abgelehnt
    CONFIG_UPDATED_WEB = 56, // "Config updated via WiFi" — Konfiguration per Weboberfläche geändert
    SETTINGS_REJECTED = 57, // "System settings rejected" — Systemeinstellungen abgelehnt
    SETTINGS_UPDATED_WEB = 58, // "System settings updated via WiFi" — Systemeinstellungen per Weboberfläche geändert
    DEBUG_SETTINGS_CHANGED = 59, // "Debug settings changed" — Debug-Schalter (Status-LED, Logs) geändert
    WARNINGS_ON = 60, // "Warnings enabled" — Warnungen eingeschaltet
    WARNINGS_OFF = 61, // "Warnings disabled" — Warnungen ausgeschaltet
    DEEPSLEEP_ON = 62, // "Deep sleep enabled" — Tiefschlaf eingeschaltet
    DEEPSLEEP_OFF = 63, // "Deep sleep disabled" — Tiefschlaf ausgeschaltet
    BUTTON_WIFI_LONG_PRESS = 64, // "WiFi started (long press)" — Hotspot per langem Tastendruck gestartet
    BUTTON_FACTORY_RESET = 65, // "Factory reset (BOOT button)" — Werksreset per BOOT-Taster
    BUTTON_FACTORY_COUNTDOWN = 66, // "BOOT held: factory reset countdown" — BOOT-Taster gehalten: Countdown zum Werksreset
    RESTART_WEB = 67, // "Restart via web" — Neustart per Weboberfläche
    FACTORY_RESET_WEB = 68, // "Factory reset via web" — Werksreset per Weboberfläche
    RTC_SETTING_RESTART = 69, // "RTC: setting changed, restarting" — RTC-Quarz-Einstellung geändert, Neustart

    // --- 80-129 WLAN / Hotspot / WLAN-Test / Suche ---
    HOTSPOT_OFF_NO_CLIENT = 80, // "Hotspot off: no client" — Hotspot aus: kein Gerät hat sich verbunden
    HOTSPOT_OFF_IDLE = 81, // "Hotspot off: idle timeout" — Hotspot aus: Laufzeit ohne Bedienung abgelaufen
    HOTSPOT_OFF_USER = 82, // "Hotspot off (user action)" — Hotspot aus: vom Benutzer abgeschaltet
    HOTSPOT_RESTART_SETTINGS = 83, // "Hotspot restart (settings)" — Hotspot neu gestartet wegen geänderter Einstellungen
    STA_RESTART_SETTINGS = 84, // "STA restart (settings)" — Heimnetz neu gestartet wegen geänderter Einstellungen
    STA_OFF_AFTER_FAILED_SYNC = 85, // "STA off after failed sync" — Heimnetz aus nach gescheitertem Abgleich
    STA_OFF_AFTER_NTP_HOTSPOT_STAYS = 86, // "STA off after NTP, hotspot stays" — Heimnetz aus nach NTP-Abgleich, Hotspot bleibt
    STA_OFF_AFTER_NTP = 87, // "STA off after NTP" — Heimnetz aus nach NTP-Abgleich (WLAN ganz aus)
    STA_FAILED_SYNC_TIMEOUT = 88, // "STA failed: sync timeout" — Heimnetz gescheitert: Zeitlimit des Abgleichs
    STA_FAILED_MAX_RETRIES = 89, // "STA failed: max retries" — Heimnetz gescheitert: alle Wiederholungen aufgebraucht
    HOTSPOT_STARTED_STA_STAYS = 90, // "Hotspot started (STA stays)" — Hotspot gestartet, Heimnetz läuft weiter
    HOTSPOT_STARTED = 91, // "Hotspot started" — Hotspot gestartet
    STA_STARTED_HOTSPOT_STAYS = 92, // "STA started (sync, hotspot stays)" — Heimnetz gestartet (Abgleich), Hotspot läuft weiter
    WIFI_STARTED_STA = 93, // "WiFi started (STA sync)" — WLAN gestartet für den Abgleich im Heimnetz
    WIFI_STOPPED = 94, // "WiFi stopped" — WLAN abgeschaltet
    STA_CONNECT = 95, // "STA connect: <ssid>" — Verbindung zum Heimnetz wird aufgebaut (SSID nur seriell)
    STA_CONNECT_FALLBACK = 96, // "STA connect (fallback): <ssid>" — Verbindung zum zweiten (Ersatz-)WLAN wird aufgebaut
    STA_DISCONNECTED = 97, // "STA disconnected: reason <n>" — Verbindung zum Heimnetz verloren (Grund nur seriell)
    STA_CONNECTED = 98, // "STA connected, NTP sync" — Mit dem Heimnetz verbunden, NTP-Abgleich startet
    WIFI_MSGS_DROPPED = 99, // "WiFi msgs dropped: <n>" — WLAN-Nachrichten verworfen (Warteschlange voll)
    WIFI_SCAN_STARTED = 100, // "WiFi scan started" — WLAN-Suche gestartet
    WIFI_SCAN_FAIL = 101, // "WiFi scan failed" — WLAN-Suche fehlgeschlagen (Name nicht WIFI_SCAN_FAILED: Makro des WLAN-Frameworks)
    WIFI_TEST_STARTED = 102, // "WiFi test: <ssid>" — WLAN-Verbindungstest gestartet (SSID nur seriell)
    WIFI_TEST_OK = 103, // "WiFi test: ok" — WLAN-Test: Verbindung erfolgreich
    WIFI_TEST_WRONG_PASSWORD = 104, // "WiFi test: wrong_password" — WLAN-Test: Passwort falsch
    WIFI_TEST_NOT_FOUND = 105, // "WiFi test: not_found" — WLAN-Test: Netz nicht gefunden
    WIFI_TEST_FAILED = 106, // "WiFi test: failed" — WLAN-Test: Verbindung fehlgeschlagen (anderer Grund)
    WIFI_TEST_TIMEOUT = 107, // "WiFi test: timeout" — WLAN-Test: Zeitüberschreitung
    WIFI_TUNE_STARTED = 108, // "WiFi tune started" — WLAN-Optimierung gestartet
    WIFI_TUNE_CHANGED = 109, // (nicht mehr erzeugt) "WiFi tune: <dBm> dBm <bw>" — WLAN-Optimierung: neue Funkparameter übernommen
    WIFI_TUNE_KEPT = 110, // (nicht mehr erzeugt) "WiFi tune: kept" — WLAN-Optimierung: bisherige Funkparameter bleiben
    WIFI_TUNE_FAILED = 111, // "WiFi tune failed: <grund>" — WLAN-Optimierung nicht möglich (kein externes WLAN; Grund nur seriell)
    WIFI_TUNE_DONE = 112, // "WiFi tune done, run <n>" — WLAN-Optimierung: Messlauf fertig (Nummer nur seriell)
    WIFI_TUNE_CLEARED = 113, // "WiFi tune cleared" — WLAN-Optimierung: Messwerte gelöscht
    HOTSPOT_STARTED_WITH_STA = 114, // "Hotspot + STA started" — Hotspot gestartet, Heimnetz wird dazu verbunden
    STA_OFF_WITH_HOTSPOT = 115, // "STA off with hotspot" — Heimnetz aus, weil der Hotspot aus ist
    STA_HOME_LOST = 116, // "STA lost, hotspot only" — Heimnetz verloren, solange der Hotspot läuft: bis zum nächsten Knopfdruck nur Hotspot
    LOGIN_OK = 117, // "Login ok" — Anmeldung über das Heimnetz erfolgreich
    LOGIN_FAILED = 118, // "Login failed" — Anmeldung über das Heimnetz: Passwort falsch
    LOGIN_LOCKED = 119, // "Login locked" — Anmeldung über das Heimnetz kurz gesperrt (zu viele Fehlversuche)
    AUTH_TOKEN_NEW = 120, // "Auth token new" — Neues Anmelde-Token (Hotspot-Passwort neu/geändert), alle Geräte abgemeldet
    STA_OFF_SETTING = 121, // "STA off (setting)" — Heimnetz aus: „Heimnetz mit dem Hotspot verbinden“ ausgeschaltet
    STA_HOME_NOT_FOUND = 122, // "STA home not found, hotspot only" — Hotspot-Start: Heimnetz nicht gefunden, nur Hotspot
    STA_HOME_FAILED = 123, // "STA home failed (reason <n>), hotspot only" — Hotspot-Start: Anmeldung am Heimnetz gescheitert, nur Hotspot (Grund nur seriell)
    HOTSPOT_OFF_HOME_USE = 124, // "Hotspot off: used via home network" — Hotspot aus: Lampe wird angemeldet über das Heimnetz bedient, kein Gerät am Hotspot (Sitzung läuft weiter)
    HOTSPOT_BACK = 125, // "Hotspot on again" — Hotspot der Sitzung wieder an (Heimnetz weg, Einstellung aus oder langer Druck)

    // --- 130-179 Uhr (NTP / TSF / RDS / RTC-Quarz / Browser) ---
    NTP_STALE = 130, // "NTP stale" — NTP-Abgleich seit 24 h nicht mehr erfolgt, Status zurückgenommen
    NTP_SYNC_TRIGGERED_WEB = 131, // "NTP sync triggered via web" — NTP-Abgleich per Weboberfläche angestoßen
    NTP_SYNC_OK = 132, // "NTP sync successful" — Erster erfolgreicher NTP-Abgleich (Uhr gilt als synchron)
    NTP_SYNC_DRIFT = 133, // "NTP sync: drift <n>ms" — NTP-Abgleich mit Abweichung zur vorigen Uhrzeit (Wert nur seriell)
    NTP_SYNC_NO_REF = 134, // "NTP sync: no reference time" — NTP-Abgleich ohne Vergleichszeit (Abweichung nicht bestimmbar)
    NTP_SERVER_CHANGED = 135, // "NTP server changed" — NTP-Server geändert
    TIME_FROM_CLIENT = 136, // "Time set from client" — Uhrzeit vom Browser übernommen
    TSF_CHECK = 137, // "TSF: kf <n> ok, … Reichweite <d> d" — TSF: Gang-Filter nach dem Snapshot zusammengefasst (Zahlen nur seriell)
    TSF_DRIFT = 138, // "TSF: kf <bssid> verworfen|Zaehlersprung|Gang neu|Neustart|Gangaenderung" — TSF: Besonderheit beim Gang eines Zugangspunkts (nur seriell)
    TSF_SNAPSHOT = 139, // "TSF: snapshot <n> new, <n> replaced, <n> total" — TSF: Momentaufnahme der Beacons gespeichert (Zahlen nur seriell)
    TSF_SNAPSHOT_DISCARDED = 140, // "TSF: snapshot discarded, time invalid" — TSF: Momentaufnahme verworfen, Uhrzeit ungültig
    TSF_TOO_FEW_APS = 141, // "TSF: too few APs (<n>)" — TSF: zu wenig brauchbare Zugangspunkte
    TSF_NO_DATA = 142, // "TSF: fallback has no data" — TSF-Fallback: keine gespeicherten Daten
    TSF_INVALID_REF = 143, // "TSF: invalid reference time" — TSF: Bezugszeit ungültig
    TSF_REBASED = 144, // "TSF: <n> entries rebased" — TSF: Einträge neu gestarteter Zugangspunkte neu basiert (Zahl nur seriell)
    TSF_TIME_SET = 145, // "TSF: time set, <n> APs gen <n> +-<n>ms" — Uhrzeit per TSF gesetzt (Zahlen nur seriell)
    TSF_SCAN_START_FAILED = 146, // "TSF: scan start failed" — TSF: Suche konnte nicht gestartet werden
    TSF_FALLBACK_ON = 147, // "TSF fallback enabled" — TSF-Fallback eingeschaltet
    TSF_FALLBACK_OFF = 148, // "TSF fallback disabled" — TSF-Fallback ausgeschaltet
    RDS_SYNC_REQUESTED = 149, // "RDS: sync requested" — RDS-Abgleich von Hand angefordert
    RDS_MODULE_OFF = 150, // "RDS: module off" — RDS-Modul abgeschaltet
    RDS_SCAN_STARTED = 151, // "RDS: scan started" — RDS-Sendersuche gestartet
    RDS_SCAN_RESUMED = 152, // "RDS: scan resumed" — RDS-Sendersuche fortgesetzt
    RDS_NO_MODULE = 153, // "RDS: module not responding (I2C)" — RDS-Modul antwortet nicht (I2C)
    RDS_NO_SIGNAL = 154, // "RDS: no signal found" — RDS: kein Sender mit Uhrzeit gefunden
    RDS_TIME_SET = 155, // "RDS: time set <f>MHz" — Uhrzeit per RDS gesetzt (Frequenz nur seriell)
    RDS_CLOCK_ON = 156, // "RDS clock enabled" — RDS-Uhr eingeschaltet
    RDS_CLOCK_OFF = 157, // "RDS clock disabled" — RDS-Uhr ausgeschaltet
    RTC_CRYSTAL_ACTIVE = 158, // "RTC: 32 kHz crystal active" — RTC: 32-kHz-Quarz aktiv
    RTC_NO_CRYSTAL = 159, // "RTC: no crystal, using RC oscillator" — RTC: kein Quarz, RC-Oszillator wird genutzt

    // --- 180-219 OTA-Update ---
    OTA_START_PKG = 180, // "OTA start: pkg <datei>" — Update gestartet: Gesamtpaket (Dateiname nur seriell)
    OTA_START_FS = 181, // "OTA start: fs <datei>" — Update gestartet: Dateisystem-Image
    OTA_START_FW = 182, // "OTA start: fw <datei>" — Update gestartet: Firmware-Image
    OTA_PACKAGE = 183, // "OTA package <version>" — Update-Paket erkannt (Version nur seriell)
    OTA_TRIAL = 184, // "OTA: neue Firmware im Probelauf" — Neue Firmware läuft im Probelauf
    OTA_ROLLED_BACK = 185, // "OTA: zurückgerollt" — Neue Firmware nicht bestätigt, zurückgerollt
    OTA_CONFIRMED = 186, // "OTA: Firmware bestätigt" — Neue Firmware bestätigt
    OTA_OK_RESTART = 187, // "OTA ok, restarting" — Update erfolgreich, Neustart
    OTA_FAIL_NO_PACKAGE = 188, // "OTA failed: Kein Update-Paket (lisas-lamp-update.bin)." — Update fehlgeschlagen: Datei ist kein Update-Paket
    OTA_FAIL_INCOMPLETE = 189, // "OTA failed: Paket unvollständig (Teil fehlt). / Paket unvollständig." — Update fehlgeschlagen: Paket unvollständig
    OTA_FAIL_CHECKSUM = 190, // "OTA failed: Paket: Prüfsumme ungültig." — Update fehlgeschlagen: Prüfsumme im Paketkopf ungültig
    OTA_FAIL_TOO_LONG = 191, // "OTA failed: Paket länger als angegeben." — Update fehlgeschlagen: Paket länger als im Kopf angegeben
    OTA_FAIL_HOTSPOT_ONLY = 192, // "OTA failed: Update nur angemeldet möglich." — Update fehlgeschlagen: im Heimnetz nicht angemeldet
    OTA_FAIL_ORIGIN = 193, // "OTA failed: Origin passt nicht zum Host." — Update fehlgeschlagen: Origin-Prüfung
    OTA_FAIL_BUSY = 194, // "OTA failed: Es läuft schon ein Update." — Update fehlgeschlagen: es läuft schon ein Update
    OTA_FAIL_UNKNOWN_TARGET = 195, // "OTA failed: Unbekanntes Update-Ziel." — Update fehlgeschlagen: unbekanntes Ziel
    OTA_FAIL_WRONG_IMAGE = 196, // "OTA failed: Das ist eine Firmware-Datei, kein Dateisystem-Image." — Update fehlgeschlagen: falsche Image-Art
    OTA_FAIL_WRITE = 197, // "OTA failed: <Update.errorString()>" — Update fehlgeschlagen: Fehler beim Starten/Schreiben/Abschließen (Update-Bibliothek)
    OTA_FAIL_VERIFY = 198, // Update.end() eines Paketteils gescheitert — Prüfung fehlgeschlagen (MD5, Größe oder Image; Text der Update-Bibliothek nur seriell)
    OTA_FAIL_UPLOAD_INCOMPLETE = 199, // "OTA failed: Upload unvollständig." — Update fehlgeschlagen: Verbindung vor dem Ende abgerissen

    // --- 220-229 Ton ---
    SPEAKER_ON = 220, // "Speaker enabled" — Lautsprecher eingeschaltet
    SPEAKER_OFF = 221, // "Speaker disabled" — Lautsprecher ausgeschaltet

    // --- 250 intern ---
    TIME_JUMP = 250, // "(intern)" — Nur Zeitabstand (> 45 Tage), wird nicht ausgeliefert
};

// true für jeden vergebenen Typ (Plausibilitätsprüfung); 0 und nicht vergebene Nummern liefern false
bool evKnown(uint8_t type);
