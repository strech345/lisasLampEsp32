// Serielle Befehlszeile — Implementierung (siehe serial_console.h)
// Läuft in loop(): WLAN-Funktionen dürfen direkt aufgerufen werden. Änderungen an den Systemeinstellungen gehen
// trotzdem über die Auftragsablage (queueJsonCommand) — derselbe Weg wie aus der Weboberfläche, inklusive
// Prüfung, Speichern und Neustart des betroffenen WLAN-Modus.
#include "serial_console.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include "json_utils.h"
#include "shared_state.h"
#include "web_commands.h"
#include "wifi_controller.h"
#include "rtc_persist.h"
#include "store.h"
#include "tsf_clock.h"
#include "audio.h"
#include "speech_store.h"
#include "button.h"

#define CONSOLE_LINE_MAX 512 // längste Zeile (set {json} mit Passwörtern passt locker hinein)
// Längere Antworten in Stücke teilen: der Test-Adapter puffert nur ≈ 512 Zeichen pro Zeile
#define CONSOLE_CHUNK 400

// Sicherung der Systemeinstellungen für Tests (backup/restore), nur im RAM: Ein Neustart verwirft sie —
// dann bleiben die Testwerte stehen, bis sie von Hand zurückgesetzt werden.
static SystemSettings s_backup;
static bool s_hasBackup = false;

// TSF-Sicherung zum Einspielen: passt nicht in eine Zeile (bis ≈ 1040 Zeichen Base64), daher stückweise
// mit "tsf add <stück>" sammeln und mit "tsf load" übernehmen; nur im RAM
static String s_tsfUpload;
#define TSF_UPLOAD_MAX 1100

static char s_line[CONSOLE_LINE_MAX + 1];
static size_t s_len = 0;
static bool s_overflow = false; // Zeile war zu lang → bis zum Zeilenende verwerfen

// Antwort "@<tag> <text>" — immer auf UART0, unabhängig davon, ob serielle Logs an sind. Längere Texte in
// Stücken zu CONSOLE_CHUNK Zeichen: "@<tag>~ <stück>" für alle bis auf das letzte, dann "@<tag> <rest>";
// zusammengesetzt (ohne Trenner) ergibt sich wieder der ganze Text.
static void reply(const char* tag, const String& text) {
    size_t pos = 0;
    const size_t len = text.length();
    do {
        const size_t n = len - pos > CONSOLE_CHUNK ? CONSOLE_CHUNK : len - pos;
        const bool last = pos + n >= len;
        Serial.print('@');
        Serial.print(tag);
        Serial.print(last ? " " : "~ ");
        Serial.write((const uint8_t*)text.c_str() + pos, n);
        Serial.println();
        pos += n;
    } while(pos < len);
}

// Netzwerkdaten aus dem Schnappschuss als JSON (wie /get_net_info)
static String netJson() {
    const NetInfo n = readStatusSnapshot().net;
    JsonDocument doc;
    JsonObject ap = doc["ap"].to<JsonObject>();
    ap["on"] = n.apOn;
    ap["ip"] = IPAddress(n.apIp).toString();
    ap["ch"] = n.apCh;
    ap["bw"] = n.apBw;               // genutzte Bandbreite 20/40 (0 = Hotspot aus)
    ap["bwDefault"] = n.apBwDefault; // „Standard“ des Treibers 20/40 (0 = noch nicht ermittelt)
    JsonObject sta = doc["sta"].to<JsonObject>();
    sta["on"] = n.staOn;
    sta["connected"] = n.staConnected;
    sta["ip"] = n.staIp ? IPAddress(n.staIp).toString() : String("");
    sta["ch"] = n.staCh;
    sta["bw"] = n.staBw;               // genutzte Bandbreite 20/40 (aktuell bzw. zuletzt, 0 = unbekannt)
    sta["bwDefault"] = n.staBwDefault; // „Standard“ des Treibers 20/40 (0 = noch nicht ermittelt)
    // Heimnetz-Zugang der Sitzung: off | searching | connecting | connected | not_found | failed | lost
    sta["home"] = homeStateName(n.home);
    sta["reason"] = n.homeReason; // failed/lost: Trennungsgrund des WLAN-Treibers (0 = keiner)
    String out;
    serializeJson(doc, out);
    return out;
}

// Gesicherte Einstellungen als JSON für /set_system_config — mit den echten Passwörtern (createSystemConfigJson
// maskiert sie, die Maske hieße beim Zurückschreiben „unverändert“, also die Testwerte)
static String backupJson() {
    JsonDocument doc;
    deserializeJson(doc, createSystemConfigJson(s_backup));
    doc["internalPW"] = s_backup.internalPW;
    doc["externalPW"] = s_backup.externalPW;
    doc["externalPW2"] = s_backup.externalPW2;
    String out;
    serializeJson(doc, out);
    return out;
}

// Führt eine Zeile aus. cmd = erstes Wort, arg = Rest (ohne führende Leerzeichen)
static void runLine(char* line) {
    char* arg = strchr(line, ' ');
    if(arg != nullptr) {
        *arg++ = '\0';
        while(*arg == ' ')
            arg++;
    } else {
        arg = line + strlen(line);
    }
    const char* cmd = line;

    if(strcmp(cmd, "help") == 0) {
        reply("help", "get | set {json} | backup | restore | net | time | ap on|off | sync | scan | scan? | test <ssid> [pw] | test? | "
                      "tune | tune? | tune clear | tsf | tsf add <b64> | tsf load | audio | audio play <nr> | audio stop | audio opus | led | led <0-7> | "
                      "restart | factory_reset");
    } else if(strcmp(cmd, "get") == 0) {
        reply("get", createSystemConfigJson(readSystemSettingsSnapshot()));
    } else if(strcmp(cmd, "set") == 0) {
        // Erst prüfen (Fehlermeldung sofort), dann wie aus der Weboberfläche als Auftrag ablegen
        SystemSettings check = readSystemSettingsSnapshot();
        String error;
        if(*arg == '\0' || !parseSystemConfigJson(String(arg), check, &error))
            reply("err", error.isEmpty() ? String("set: JSON fehlt") : error);
        else if(!queueJsonCommand(STATE_CHANGE_SYSTEM_CONFIG, String(arg)))
            reply("err", "set: Warteschlange voll");
        else
            reply("set", "ok");
    } else if(strcmp(cmd, "backup") == 0) {
        s_backup = readSystemSettingsSnapshot();
        s_hasBackup = true;
        reply("backup", "ok");
    } else if(strcmp(cmd, "restore") == 0) {
        // Wie ein Speichern aus der Weboberfläche: geprüft, gespeichert, betroffener WLAN-Modus neu gestartet
        if(!s_hasBackup)
            reply("err", "restore: keine Sicherung (backup fehlt oder Neustart dazwischen)");
        else if(!queueJsonCommand(STATE_CHANGE_SYSTEM_CONFIG, backupJson()))
            reply("err", "restore: Warteschlange voll");
        else
            reply("restore", "ok");
    } else if(strcmp(cmd, "net") == 0) {
        publishSharedStateNow(); // frischer Stand, nicht bis zu 250 ms alt
        reply("net", netJson());
    } else if(strcmp(cmd, "ap") == 0) {
        if(strcmp(arg, "on") == 0) {
            startWifi(true);
            reply("ap", "on");
        } else if(strcmp(arg, "off") == 0) {
            stopAccessPoint();
            reply("ap", "off");
        } else {
            reply("err", "ap on|off");
        }
    } else if(strcmp(cmd, "time") == 0) {
        // Uhr der Lampe: Unix-Zeit, per NTP synchron (< 24 h), Bezug laut Systemmonitor
        const StatusSnapshot st = readStatusSnapshot();
        JsonDocument doc;
        doc["now"] = (long long)time(nullptr);
        doc["synced"] = st.tracker.clockSynced;
        doc["ntpAt"] = (long long)st.ntpAt;
        String out;
        serializeJson(doc, out);
        reply("time", out);
    } else if(strcmp(cmd, "sync") == 0) {
        requestTimeSync();
        reply("sync", "ok");
    } else if(strcmp(cmd, "scan") == 0) {
        reply("scan", requestWifiScan() ? "ok" : "busy");
    } else if(strcmp(cmd, "scan?") == 0) {
        reply("scan?", getWifiScanJson());
    } else if(strcmp(cmd, "test") == 0) {
        // test <ssid> [passwort] — SSID ohne Leerzeichen; ohne Passwort = offenes Netz, "******" = gespeichertes
        char* pw = strchr(arg, ' ');
        if(pw != nullptr)
            *pw++ = '\0';
        if(*arg == '\0')
            reply("err", "test <ssid> [pw]");
        else
            reply("test", requestWifiTest(1, arg, pw != nullptr ? pw : "") ? "ok" : "busy");
    } else if(strcmp(cmd, "test?") == 0) {
        reply("test?", getWifiTestJson());
    } else if(strcmp(cmd, "tune") == 0) {
        if(strcmp(arg, "clear") == 0)
            reply("tune", requestWifiTuneClear() ? "cleared" : "busy");
        else
            reply("tune", requestWifiTune() ? "ok" : "busy");
    } else if(strcmp(cmd, "tune?") == 0) {
        reply("tune?", getWifiTuneJson());
    } else if(strcmp(cmd, "tsf") == 0) {
        // tsf = Sicherung ausgeben (Base64), tsf add <stück> = Sicherung stückweise sammeln, tsf load = einspielen
        if(*arg == '\0') {
            reply("tsf", tsfExportBase64());
        } else if(strncmp(arg, "add ", 4) == 0) {
            if(s_tsfUpload.length() + strlen(arg + 4) > TSF_UPLOAD_MAX) {
                s_tsfUpload = "";
                reply("err", "tsf add: zu lang, verworfen");
            } else {
                s_tsfUpload += (arg + 4);
                reply("tsf", String(s_tsfUpload.length()));
            }
        } else if(strcmp(arg, "load") == 0) {
            const String error = tsfImportBase64(s_tsfUpload);
            if(error.isEmpty()) {
                s_tsfUpload = "";
                reply("tsf", "loaded");
            } else {
                reply("err", "tsf load: " + error); // Gesammeltes bleibt (z. B. nach laufender Erfassung nochmal)
            }
        } else if(strcmp(arg, "clear") == 0) {
            s_tsfUpload = "";
            reply("tsf", "cleared");
        } else {
            reply("err", "tsf | tsf add <base64> | tsf load | tsf clear");
        }
    } else if(strcmp(cmd, "led") == 0) {
        // Helligkeit wie am Drehknopf: "led" = aktuelle Stufe, "led <0-7>" = setzen (0 = aus, NeoPixel-Daten stoppen)
        if(*arg != '\0') {
            const int level = atoi(arg);
            if(level < 0 || level > 7 || (level == 0 && arg[0] != '0')) {
                reply("err", "led <0-7>");
                return;
            }
            setBrightnessManual(level);
            reply("led", String(level)); // Schnappschuss wäre erst nach dem nächsten loop()-Durchlauf aktuell
        } else {
            reply("led", String(readConfigSnapshot().brightnessMode));
        }
    } else if(strcmp(cmd, "audio") == 0) {
        // Lautsprecher: "audio" = Zustand, "audio play <nr>" = Klang starten (audio_sounds.h), "audio stop" = Ruhe,
        // "audio opus" = Opus-Testclip (Prototyp P4.1, nur wenn src/opus_test_clip.h erzeugt wurde),
        // "audio say <kennung> …" = Ansage aus dem Paket („uhrzeit“ = jetzige Uhrzeit, Varianten zufällig)
        if(*arg == '\0') {
            JsonDocument doc;
            doc["busy"] = isAudioBusy();
            doc["sound"] = audioCurrentSound();
            doc["underruns"] = audioUnderruns();
            doc["packTotal"] = audioPackPartitionSize(); // Ansage-Bereich in Byte (0 = fehlt)
            String out;
            serializeJson(doc, out);
            reply("audio", out);
        } else if(strncmp(arg, "play ", 5) == 0) {
            const int sound = atoi(arg + 5);
            if(sound > 0 && sound < 256 && audioPlay((uint8_t)sound, 0))
                reply("audio", "ok");
            else
                reply("err", "audio play: unbekannter Klang oder RDS an");
        } else if(strcmp(arg, "stop") == 0) {
            audioStop(300); // weich ausblenden
            reply("audio", "ok");
        } else if(strcmp(arg, "opus") == 0) {
            if(audioOpusTest())
                reply("audio", "ok");
            else
                reply("err", "audio opus: Testclip nicht eingebaut, RDS an oder Ton laeuft");
        } else if(strncmp(arg, "say ", 4) == 0) {
            SpeechPart parts[SPEECH_PLAN_MAX];
            uint8_t n = 0;
            static char words[96]; // Kennungen müssen bis zum Aufruf leben (SpeechPart zeigt hinein)
            strncpy(words, arg + 4, sizeof(words) - 1);
            words[sizeof(words) - 1] = '\0';
            for(char* w = strtok(words, " "); w != nullptr && n < SPEECH_PLAN_MAX; w = strtok(nullptr, " ")) {
                if(strcmp(w, "uhrzeit") == 0) { // Uhrzeit-Teile wie bei der Wecker-Ansage
                    SpeechPart t[SPEECH_PLAN_MAX];
                    String e;
                    const time_t now = time(nullptr);
                    struct tm tm;
                    localtime_r(&now, &tm);
                    const SpeechTime st = {tm.tm_year + 1900 >= 2020, (uint8_t)tm.tm_hour, (uint8_t)tm.tm_min,
                                           speechWeekdayFromTm(tm.tm_wday)};
                    const uint8_t nt = speechPlanFor(SPEECH_EVENT_TIME, st, t, SPEECH_PLAN_MAX);
                    for(uint8_t i = 0; i < nt && n < SPEECH_PLAN_MAX; i++)
                        parts[n++] = t[i];
                } else {
                    parts[n++] = {w, 0};
                }
            }
            String err;
            if(n > 0 && speechSayParts(parts, n, err))
                reply("audio", "ok");
            else
                reply("err", (String("audio say: ") + (n == 0 ? "keine Kennung" : err)).c_str());
        } else {
            reply("err", "audio | audio play <nr> | audio stop | audio opus | audio say <kennung> …");
        }
    } else if(strcmp(cmd, "factory_reset") == 0) {
        // Vollständiger Werksreset (für Tests und zum sicheren Zurücksetzen): WLAN aus, ganze NVS-Partition
        // löschen, RTC-Daten ungültig, Neustart — die Lampe startet wie neu mit den Standardwerten aus secrets.h.
        // Anders als /factory_reset und die Boot-Taste (nur Konfiguration und Einstellungen) bleibt nichts übrig.
        reply("factory_reset", "ok");
        Serial.flush();
        stopWifi();
        delay(100); // WLAN-Treiber zur Ruhe kommen lassen, bevor NVS verschwindet
        rtcPersistInvalidate();
        eraseAllStoredData();
        esp_restart();
    } else if(strcmp(cmd, "restart") == 0) {
        reply("restart", "ok");
        queueWebCommand(STATE_CHANGE_RESTART, nullptr); // verzögert, ausstehende Config wird vorher gesichert
    } else if(*cmd != '\0') {
        reply("err", String("unbekannt: ") + cmd + " (help)");
    }
}

void serialConsoleLoop() {
    while(Serial.available() > 0) {
        int c = Serial.read();
        if(c < 0)
            break;
        if(c == '\r')
            continue;
        if(c == '\n') {
            if(s_overflow) {
                reply("err", "Zeile zu lang");
            } else {
                s_line[s_len] = '\0';
                runLine(s_line);
            }
            s_len = 0;
            s_overflow = false;
            continue;
        }
        if(s_len < CONSOLE_LINE_MAX)
            s_line[s_len++] = (char)c;
        else
            s_overflow = true;
    }
}
