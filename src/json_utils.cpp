// JSON-Serialisierung/-Deserialisierung — Implementierung
#include "json_utils.h"
#include "audio_gain.h" // VOICE_BOOST_MAX
#include "audio_sounds.h"
#include "date_utils.h"

// MIN_SYNC_INTERVAL_MIN als Text für Meldungen mit zwei Grenzwerten
#define STR_(x) #x
#define STR(x) STR_(x)
#define STR_SYNC_MIN STR(MIN_SYNC_INTERVAL_MIN)
#include "system_info.h"

static void sceneToJson(JsonObject s, const LightSet& set);                // weiter unten
static bool readScene(JsonVariantConst v, LightSet& set, String* error);   // weiter unten

String createConfigJson(const LightConfig& light, const AlarmConfig& alarms) {
    JsonDocument doc;

    // Szenen und aktives Set
    JsonArray setsArray = doc["sets"].to<JsonArray>();
    for(int i = 0; i < light.setCount && i < MAX_LIGHT_SETS; ++i)
        sceneToJson(setsArray.add<JsonObject>(), light.sets[i]);
    doc["activeSet"] = light.activeSet;
    doc["brightnessMode"] = light.brightnessMode;

    JsonArray alarmsArray = doc["alarms"].to<JsonArray>();
    for(int i = 0; i < MAX_ALARMS; ++i) {
        JsonObject alarmObj = alarmsArray.add<JsonObject>();
        alarmObj["day"] = alarms.alarms[i].day;
        alarmObj["hour"] = alarms.alarms[i].hour;
        alarmObj["minute"] = alarms.alarms[i].minute;
        alarmObj["active"] = alarms.alarms[i].active;
        alarmObj["once"] = alarms.alarms[i].once;
        if(alarms.alarms[i].once) {
            // Datum im Format des HTML-Datumsfelds (JJJJ-MM-TT)
            char date[16]; // 10 Zeichen + Reserve (Compiler-Warnung bei Extremwerten)
            snprintf(date, sizeof(date), "%04u-%02u-%02u", alarms.alarms[i].onceYear, alarms.alarms[i].onceMonth,
                     alarms.alarms[i].onceDay);
            alarmObj["date"] = date;
        }
    }

    fillLimitsJson(doc["limits"].to<JsonObject>()); // Grenzwerte für die UI (statt eigener Konstanten)
    String jsonResponse;
    serializeJson(doc, jsonResponse);
    return jsonResponse;
}

// Setzt die Fehlermeldung (falls gewünscht) und gibt false zurück
static bool fail(String* error, const char* msg) {
    if(error)
        *error = msg;
    return false;
}

// Wie fail(), mit printf-Format — für Meldungen, die Grenzwerte aus types.h nennen
static bool failf(String* error, const char* fmt, long value) {
    char buf[96];
    snprintf(buf, sizeof(buf), fmt, value);
    return fail(error, buf);
}

static bool readIntRange(JsonVariantConst v, long current, long minV, long maxV, long& out); // weiter unten

// Szene als {"colorMode", "animationMode", "sound", "color": {"r", "g", "b"}} (Szenen, Wecker, Gute Nacht)
static void sceneToJson(JsonObject s, const LightSet& set) {
    s["colorMode"] = set.colorMode;
    s["animationMode"] = set.animationMode;
    s["sound"] = set.sound;
    JsonObject c = s["color"].to<JsonObject>();
    c["r"] = set.color.r;
    c["g"] = set.color.g;
    c["b"] = set.color.b;
}

// Liest eine Szene; fehlende Felder behalten den Wert aus set. false (mit Meldung), wenn ein Wert außerhalb liegt:
// colorMode 0–4, animationMode 0–2, sound 0–SOUND_COUNT−1, Farbe je 0–255
static bool readScene(JsonVariantConst v, LightSet& set, String* error) {
    if(v.isNull())
        return true;
    if(!v.is<JsonObjectConst>())
        return fail(error, "Szene muss ein Objekt sein.");
    long x;
    if(!readIntRange(v["colorMode"], set.colorMode, 0, 4, x)) return fail(error, "Lichtfarbe (colorMode) muss 0–4 sein.");
    set.colorMode = x;
    if(!readIntRange(v["animationMode"], set.animationMode, 0, 2, x)) return fail(error, "Animation muss 0–2 sein.");
    set.animationMode = x;
    if(!readIntRange(v["sound"], set.sound, 0, SOUND_COUNT - 1, x))
        return failf(error, "Klang (sound) muss 0–%ld sein.", (long)(SOUND_COUNT - 1));
    set.sound = x;
    JsonVariantConst c = v["color"];
    if(!readIntRange(c["r"], set.color.r, 0, 255, x)) return fail(error, "Rotwert muss 0–255 sein.");
    set.color.r = x;
    if(!readIntRange(c["g"], set.color.g, 0, 255, x)) return fail(error, "Grünwert muss 0–255 sein.");
    set.color.g = x;
    if(!readIntRange(c["b"], set.color.b, 0, 255, x)) return fail(error, "Blauwert muss 0–255 sein.");
    set.color.b = x;
    return true;
}

// Lautstärke-Kurve als {"start", "mid", "end", "midPos"}
static void curveToJson(JsonObject o, const LevelCurve& c) {
    o["start"] = c.start;
    o["mid"] = c.mid;
    o["end"] = c.end;
    o["midPos"] = c.midPos;
}

// Liest eine Lautstärke-Kurve (fehlende Felder bleiben); false, wenn ein Wert außerhalb liegt oder es kein Objekt ist
static bool readCurve(JsonVariantConst v, LevelCurve& c) {
    if(v.isNull())
        return true;
    if(!v.is<JsonObjectConst>())
        return false;
    long x;
    if(!readIntRange(v["start"], c.start, 0, CURVE_LEVEL_MAX, x))
        return false;
    c.start = x;
    if(!readIntRange(v["mid"], c.mid, 0, CURVE_LEVEL_MAX, x))
        return false;
    c.mid = x;
    if(!readIntRange(v["end"], c.end, 0, CURVE_LEVEL_MAX, x))
        return false;
    c.end = x;
    if(!readIntRange(v["midPos"], c.midPos, 0, CURVE_MID_POSITIONS - 1, x))
        return false;
    c.midPos = x;
    return true;
}

void fillLimitsJson(JsonObject obj) {
    obj["maxAlarms"] = MAX_ALARMS;
    JsonArray tx = obj["txLevels"].to<JsonArray>(); // Sendeleistungen in 0,25 dBm (Auswahl in der UI)
    for(int8_t l : TX_LEVELS)
        tx.add(l);
    obj["maxSets"] = MAX_LIGHT_SETS;
    obj["soundCount"] = SOUND_COUNT; // Klänge 0 … soundCount − 1 (Namen sound.<nr> in der Oberfläche)
    obj["maxLeds"] = MAX_LED_COUNT;
    obj["maxCelebrations"] = MAX_CELEBRATIONS;
    obj["lampNameMax"] = LAMP_NAME_MAX_LEN;
    obj["durationMax"] = MAX_DURATION_MIN;
    obj["apTimeoutMax"] = MAX_AP_TIMEOUT_MIN;
    obj["syncMin"] = MIN_SYNC_INTERVAL_MIN;
    obj["syncMax"] = MAX_SYNC_INTERVAL_MIN;
    obj["rdsMin"] = MIN_RDS_INTERVAL_MIN;
    obj["rdsMax"] = MAX_RDS_INTERVAL_MIN;
    obj["ntpServerMax"] = NTP_SERVER_MAX_LEN;
    obj["staRetriesMax"] = MAX_STA_RETRIES;
    obj["ntpServerCount"] = NTP_SERVER_MAX_COUNT;
    // Standardwerte (nach dem Zurücksetzen) — die Oberfläche zeigt sie bei jedem Feld an
    JsonObject d = obj["defaults"].to<JsonObject>();
    d["ntpServer"] = DEFAULT_NTP_SERVER;
    d["syncIntervalMin"] = DEFAULT_SYNC_INTERVAL_MIN;
    d["syncRetryMin"] = DEFAULT_SYNC_RETRY_MIN;
    d["staRetries"] = DEFAULT_STA_RETRIES;
    d["rdsIntervalMin"] = DEFAULT_RDS_INTERVAL_MIN;
    d["apTimeoutMin"] = DEFAULT_AP_TIMEOUT_MIN;
    d["ledCount"] = DEFAULT_LED_COUNT;
    d["durationMin"] = DEFAULT_DURATION_MIN;
    d["animationSpeed"] = DEFAULT_ANIMATION_SPEED;
    {
        const uint8_t getup[3] = DEFAULT_GETUP_PCT;
        JsonArray g = d["getupPct"].to<JsonArray>();
        for(uint8_t v : getup)
            g.add(v);
    }
    d["txPower"] = DEFAULT_TX_POWER; // Sendeleistung in 0,25 dBm (Markierung „Standard“ in der Auswahl)
    d["apBandwidth"] = DEFAULT_AP_BANDWIDTH;
    d["staBandwidth"] = DEFAULT_STA_BANDWIDTH;
    d["speaker4Ohm"] = true; // Standard 4 Ω (store.cpp)
    d["speakerPower"] = DEFAULT_SPEAKER_POWER;
    d["volume"] = DEFAULT_VOLUME;
    d["voiceBoost"] = DEFAULT_VOICE_BOOST;
    curveToJson(d["alarmCurve"].to<JsonObject>(), LevelCurve DEFAULT_ALARM_CURVE);
    curveToJson(d["goodNightCurve"].to<JsonObject>(), LevelCurve DEFAULT_GOOD_NIGHT_CURVE);
    curveToJson(d["alarmLightCurve"].to<JsonObject>(), LevelCurve DEFAULT_ALARM_LIGHT_CURVE);
    curveToJson(d["goodNightLightCurve"].to<JsonObject>(), LevelCurve DEFAULT_GOOD_NIGHT_LIGHT_CURVE);
    obj["maxBody"] = MAX_BODY_SIZE;
}

// Liest eine Ganzzahl aus JSON; fehlt das Feld (oder ist es keine Zahl), bleibt `current`.
// Liefert false wenn der Wert außerhalb [minV, maxV] liegt.
static bool readIntRange(JsonVariantConst v, long current, long minV, long maxV, long& out) {
    out = v.is<long>() ? v.as<long>() : current;
    return out >= minV && out <= maxV;
}

// Parst /set_config. Arbeitet auf Kopien von Licht und Weckzeiten: fehlende Felder behalten ihren Wert.
// brightnessMode wird bewusst NICHT übernommen (Drehknopf ist Master der Helligkeit).
// Bei Fehler bleiben beide unverändert und `error` enthält eine deutsche Meldung.
bool parseConfigJson(const String& jsonString, LightConfig& light, AlarmConfig& alarms, String* error) {
    JsonDocument doc;

    DeserializationError err = deserializeJson(doc, jsonString);
    if(err) {
        return fail(error, "Ungültiges JSON.");
    }

    LightConfig tmpL = light; // erst auf Kopien arbeiten, bei Fehler nichts übernehmen
    AlarmConfig tmpA = alarms;
    long v;

    // Szenen: fehlt "sets", bleiben die aktuellen; sonst wird die Liste komplett ersetzt (1–6)
    JsonArrayConst setsArray = doc["sets"].as<JsonArrayConst>();
    if(!setsArray.isNull()) {
        if(setsArray.size() < 1 || setsArray.size() > MAX_LIGHT_SETS)
            return failf(error, "Es muss 1–%ld Szenen geben.", MAX_LIGHT_SETS);
        LightSet sets[MAX_LIGHT_SETS];
        memset(sets, 0, sizeof(sets));
        int i = 0;
        for(JsonObjectConst s : setsArray) {
            sets[i] = LightSet{1, 0, SOUND_OFF, {255, 255, 255}}; // fehlende Felder: Neutralweiß, statisch, kein Klang
            if(!readScene(s, sets[i], error))
                return false;
            i++;
        }
        memcpy(tmpL.sets, sets, sizeof(tmpL.sets));
        tmpL.setCount = i;
    }
    // Aktives Set: muss auf ein vorhandenes Set zeigen (fehlt es, bleibt es, notfalls gekürzt)
    if(!readIntRange(doc["activeSet"], tmpL.activeSet, 0, tmpL.setCount - 1, v)) {
        if(doc["activeSet"].is<long>())
            return fail(error, "Aktives Set existiert nicht.");
        v = tmpL.setCount - 1; // Liste wurde gekürzt → letztes Set
    }
    tmpL.activeSet = v;
    // brightnessMode aus dem JSON wird ignoriert (K8)

    JsonArrayConst alarmsArray = doc["alarms"].as<JsonArrayConst>();
    if(!alarmsArray.isNull()) {
        if(alarmsArray.size() > MAX_ALARMS) return failf(error, "Höchstens %ld Wecker.", MAX_ALARMS);
        int i = 0;
        for(JsonObjectConst alarmObj : alarmsArray) {
            if(!readIntRange(alarmObj["day"], tmpA.alarms[i].day, 0, 7, v)) return fail(error, "Wecker-Tag muss 0–7 sein.");
            tmpA.alarms[i].day = v;
            if(!readIntRange(alarmObj["hour"], tmpA.alarms[i].hour, 0, 23, v)) return fail(error, "Wecker-Stunde muss 0–23 sein.");
            tmpA.alarms[i].hour = v;
            if(!readIntRange(alarmObj["minute"], tmpA.alarms[i].minute, 0, 59, v)) return fail(error, "Wecker-Minute muss 0–59 sein.");
            tmpA.alarms[i].minute = v;
            tmpA.alarms[i].active = alarmObj["active"] | tmpA.alarms[i].active;
            // Einmaliger Termin: "once": true + "date": "JJJJ-MM-TT"
            tmpA.alarms[i].once = alarmObj["once"] | false;
            if(tmpA.alarms[i].once) {
                const char* date = alarmObj["date"] | "";
                unsigned y = 0, m = 0, d = 0;
                // Das Datum muss existieren (kein 31.02.): sonst fände checkAlarmStates() den Tag nie, der
                // Deep Sleep aber wachte für das per mktime normalisierte Datum (3. März) auf
                if(sscanf(date, "%4u-%2u-%2u", &y, &m, &d) != 3 || y < 2020 || y > 2099 || !isValidDate(y, m, d))
                    return fail(error, "Wecker-Datum ungültig (JJJJ-MM-TT, Tag muss im Monat existieren).");
                tmpA.alarms[i].onceYear = y;
                tmpA.alarms[i].onceMonth = m;
                tmpA.alarms[i].onceDay = d;
                tmpA.alarms[i].day = 0; // Wochentag spielt bei einmaligen Weckern keine Rolle
            } else {
                tmpA.alarms[i].onceYear = 0;
                tmpA.alarms[i].onceMonth = 0;
                tmpA.alarms[i].onceDay = 0;
            }
            i++;
        }
    }

    light = tmpL;
    alarms = tmpA;
    return true;
}

String createWiFiStatusJson(const WiFiStatus& status) {
    JsonDocument doc;

    if(status.currentTime.isEmpty()) {
        doc["currentTime"] = nullptr;
    } else {
        doc["currentTime"] = status.currentTime;
    }

    doc["timeSinceLastTestMs"]          = status.timeSinceLastTestMs;
    doc["timeSinceLastSucceededTestMs"] = status.timeSinceLastSucceededTestMs;
    doc["lastStaConnectionTime"]        = status.lastStaConnectionTime;
    doc["systemTime"]                   = status.systemTime;
    doc["clockSynced"]                  = status.clockSynced;
    doc["staConfigValid"]               = status.staConfigValid;
    doc["staActive"]                    = status.staActive;
    doc["lastSyncOk"]                   = status.lastSyncOk;
    doc["everSynced"]                   = status.everSynced;
    doc["nextSyncInMs"]                 = status.nextSyncInMs;

    String jsonString;
    serializeJson(doc, jsonString);
    return jsonString;
}

String createSystemConfigJson(const SystemSettings& systemSettings) {
    JsonDocument doc;

    doc["internalSSID"]     = systemSettings.internalSSID;
    doc["internalPW"]       = strlen(systemSettings.internalPW) > 0 ? PASSWORD_MASK : "";
    doc["externalSSID"]     = systemSettings.externalSSID;
    doc["externalPW"]       = strlen(systemSettings.externalPW) > 0 ? PASSWORD_MASK : "";
    doc["externalSSID2"]    = systemSettings.externalSSID2;
    doc["externalPW2"]      = strlen(systemSettings.externalPW2) > 0 ? PASSWORD_MASK : "";
    doc["warningsEnabled"]  = systemSettings.warningsEnabled;
    doc["deepSleepEnabled"] = systemSettings.deepSleepEnabled;
    doc["tsfFallbackEnabled"] = systemSettings.tsfFallbackEnabled;
    doc["rdsClockEnabled"]  = systemSettings.rdsClockEnabled;
    doc["rtcCrystalEnabled"] = systemSettings.rtcCrystalEnabled;
    doc["ledCount"]         = systemSettings.ledCount;
    // Persönliches
    doc["lampName"] = systemSettings.lampName;
    JsonArray cel = doc["celebrations"].to<JsonArray>();
    for(uint8_t i = 0; i < systemSettings.celebrationCount && i < MAX_CELEBRATIONS; i++) {
        JsonObject c = cel.add<JsonObject>();
        c["month"] = systemSettings.celebrations[i].month;
        c["day"] = systemSettings.celebrations[i].day;
    }
    // Debug
    doc["statusLedEnabled"] = systemSettings.statusLedEnabled;
    doc["serialLogEnabled"] = systemSettings.serialLogEnabled;
    doc["eventLogEnabled"]  = systemSettings.eventLogEnabled;
    doc["logToUsb"]         = systemSettings.logToUsb;
    // Hotspot-Laufzeit und Zeitabgleich (Minuten)
    doc["apTimeoutMin"]    = systemSettings.apTimeoutMin;
    doc["homeWithHotspot"] = systemSettings.homeWithHotspot;
    doc["syncIntervalMin"] = systemSettings.syncIntervalMin;
    doc["syncRetryMin"]    = systemSettings.syncRetryMin;
    doc["ntpServer"]       = systemSettings.ntpServer;
    doc["rdsIntervalMin"]  = systemSettings.rdsIntervalMin;
    doc["staRetries"]      = systemSettings.staRetries;
    // Funkwerte: Sendeleistung in 0,25 dBm, Bandbreite je Schnittstelle (0 = Treiber-Standard, 20, 40)
    doc["txPower"]         = systemSettings.txPower;
    doc["apBandwidth"]     = systemSettings.apBandwidth;
    doc["staBandwidth"]    = systemSettings.staBandwidth;
    // Töne: speakerOn nur ausgeben (geschaltet wird über /set_option "speaker"), die Stufen auch annehmen
    doc["speakerOn"]    = (bool)systemSettings.speakerOn;
    doc["speaker4Ohm"]  = (bool)systemSettings.speaker4Ohm;
    doc["speakerPower"] = systemSettings.speakerPower;
    doc["volume"]       = systemSettings.volume;
    doc["voiceBoost"]   = systemSettings.voiceBoost;
    curveToJson(doc["alarmCurve"].to<JsonObject>(), systemSettings.alarmCurve);
    curveToJson(doc["goodNightCurve"].to<JsonObject>(), systemSettings.goodNightCurve);
    curveToJson(doc["alarmLightCurve"].to<JsonObject>(), systemSettings.alarmLightCurve);
    curveToJson(doc["goodNightLightCurve"].to<JsonObject>(), systemSettings.goodNightLightCurve);
    doc["animationSpeed"]    = systemSettings.animationSpeed;
    // Wecker und Schlafen: Dauer (min), eigene Szene (Farbe, Animation, Klang), Aufsteh-Ansagen
    doc["alarmDuration"]     = systemSettings.alarmDuration;
    doc["goodNightDuration"] = systemSettings.goodNightDuration;
    sceneToJson(doc["alarmScene"].to<JsonObject>(), systemSettings.alarmScene);
    sceneToJson(doc["goodNightScene"].to<JsonObject>(), systemSettings.goodNightScene);
    doc["getupEnabled"]      = systemSettings.getupEnabled; // Aufsteh-Ansagen sprechen
    doc["getupSayTime"]      = systemSettings.getupSayTime; // nach Aufstehen die Uhrzeit
    JsonArray getup = doc["getupPct"].to<JsonArray>(); // Aufsteh-Ansagen in % der Weckdauer
    for(uint8_t g : systemSettings.getupPct)
        getup.add(g);
    // Firmware-Version: die UI vergleicht sie beim Laden mit ihrer eigenen (UI und Firmware getrennt geflasht)
    doc["fwVersion"] = firmwareVersion();
    fillLimitsJson(doc["limits"].to<JsonObject>()); // Grenzwerte für die UI
    String jsonResponse;
    serializeJson(doc, jsonResponse);
    return jsonResponse;
}

// Prüft/übernimmt ein Passwortfeld: fehlt das Feld oder ist es die Maske = unverändert,
// leer = Passwort löschen, sonst muss die Länge 8–63 sein (WPA). Gibt false bei ungültiger Länge zurück.
static bool applyPassword(JsonVariantConst value, char* dst, size_t dstSize) {
    if(!value.is<const char*>())
        return true;
    const char* src = value.as<const char*>();
    if(strcmp(src, PASSWORD_MASK) == 0)
        return true;
    size_t len = strlen(src);
    if(len > 0 && (len < 8 || len > 63 || len >= dstSize))
        return false;
    strlcpy(dst, src, dstSize);
    return true;
}

// Übernimmt eine SSID: fehlt das Feld, bleibt der Wert. Länge muss minLen–32 sein.
static bool applySsid(JsonVariantConst value, char* dst, size_t dstSize, size_t minLen) {
    if(!value.is<const char*>())
        return true;
    const char* src = value.as<const char*>();
    size_t len = strlen(src);
    if(len < minLen || len >= dstSize)
        return false;
    strlcpy(dst, src, dstSize);
    return true;
}

// Prüft eine NTP-Server-Liste und schreibt sie einheitlich ("a, b, c") nach out: 1–NTP_SERVER_MAX_COUNT
// Einträge, durch Komma getrennt (Leerzeichen drumherum erlaubt), je Eintrag nur Buchstaben, Ziffern, '.',
// '-' (Rechnername oder IPv4), insgesamt höchstens NTP_SERVER_MAX_LEN Zeichen. false bei Fehler.
static bool normalizeNtpServers(const char* in, char* out, size_t outSize) {
    if(strlen(in) > NTP_SERVER_MAX_LEN * 2) // auch mit vielen Leerzeichen kann das nicht passen
        return false;
    String result;
    uint8_t count = 0;
    const char* p = in;
    while(true) {
        const char* end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        while(len > 0 && *p == ' ') { p++; len--; }          // Leerzeichen vorn
        while(len > 0 && p[len - 1] == ' ') len--;            // … und hinten
        if(len == 0 || ++count > NTP_SERVER_MAX_COUNT)
            return false;                                     // leerer Eintrag oder zu viele
        for(size_t i = 0; i < len; i++)
            if(!isalnum((unsigned char)p[i]) && p[i] != '.' && p[i] != '-')
                return false;
        if(result.length() > 0)
            result += ", ";
        result.concat(p, len);
        if(!end)
            break;
        p = end + 1;
    }
    if(result.length() > NTP_SERVER_MAX_LEN || result.length() >= outSize)
        return false;
    strlcpy(out, result.c_str(), outSize);
    return true;
}

// Parst /set_system_config auf einer Kopie; Felder die fehlen behalten ihren Wert.
// Regeln: AP-SSID 1–32 Zeichen; externe SSID 0–32; Passwörter: Maske "******" = unverändert,
// leer = kein Passwort (Hotspot dann offen), sonst 8–63 Zeichen. Hotspot-Laufzeit 0–1440 min
// (0 = unbegrenzt), Sync-Intervalle (Erfolg/Fehlschlag) je 5–720 min, NTP-Server 1–3 durch Komma getrennt
// (zusammen ≤ 63 Zeichen; Buchstaben, Ziffern, '.', '-'), RDS-Intervall 60–1440 min, Wiederholungen je WLAN 0–10,
// Funkwerte: txPower nur Stufen aus TX_LEVELS, apBandwidth und staBandwidth je 0/20/40.
// Töne: speaker4Ohm (bool), speakerPower und volume je Stufe 0–7, voiceBoost 0–8, Kurven alarmCurve, goodNightCurve
// (Lautstärke), alarmLightCurve, goodNightLightCurve (Helligkeit) je {start, mid, end, midPos} 0–7; speakerOn wird
// hier nicht angenommen.
// LEDs: animationSpeed 10–65535 ms. Wecker und Schlafen: alarmDuration und goodNightDuration 1–MAX_DURATION_MIN min,
// alarmScene und goodNightScene wie eine Szene (readScene, fehlende Felder bleiben), getupPct [3 × 0–100
// aufsteigend], getupEnabled und getupSayTime (bool).
bool parseSystemConfigJson(const String& jsonString, SystemSettings& systemSettings, String* error) {
    JsonDocument doc;

    DeserializationError err = deserializeJson(doc, jsonString);
    if(err) {
        return fail(error, "Ungültiges JSON.");
    }

    SystemSettings tmp = systemSettings;

    if(!applySsid(doc["internalSSID"], tmp.internalSSID, sizeof(tmp.internalSSID), 1))
        return fail(error, "Hotspot-Name muss 1–32 Zeichen lang sein.");
    if(!applyPassword(doc["internalPW"], tmp.internalPW, sizeof(tmp.internalPW)))
        return fail(error, "Hotspot-Passwort muss leer oder 8–63 Zeichen lang sein.");

    if(!applySsid(doc["externalSSID"], tmp.externalSSID, sizeof(tmp.externalSSID), 0))
        return fail(error, "WLAN-Name (extern) darf höchstens 32 Zeichen lang sein.");
    if(!applyPassword(doc["externalPW"], tmp.externalPW, sizeof(tmp.externalPW)))
        return fail(error, "WLAN-Passwort (extern) muss leer oder 8–63 Zeichen lang sein.");

    if(!applySsid(doc["externalSSID2"], tmp.externalSSID2, sizeof(tmp.externalSSID2), 0))
        return fail(error, "WLAN-Name 2 darf höchstens 32 Zeichen lang sein.");
    if(!applyPassword(doc["externalPW2"], tmp.externalPW2, sizeof(tmp.externalPW2)))
        return fail(error, "WLAN-Passwort 2 muss leer oder 8–63 Zeichen lang sein.");

    tmp.warningsEnabled  = doc["warningsEnabled"]  | tmp.warningsEnabled;
    tmp.deepSleepEnabled = doc["deepSleepEnabled"] | tmp.deepSleepEnabled;
    tmp.homeWithHotspot  = doc["homeWithHotspot"]  | tmp.homeWithHotspot;

    // Hotspot-Laufzeit (0 = unbegrenzt) und Sync-Intervalle in Minuten; fehlende Felder bleiben
    long v;
    if(!readIntRange(doc["apTimeoutMin"], tmp.apTimeoutMin, 0, MAX_AP_TIMEOUT_MIN, v))
        return failf(error, "Hotspot-Laufzeit muss 0–%ld Minuten sein.", MAX_AP_TIMEOUT_MIN);
    tmp.apTimeoutMin = v;
    if(!readIntRange(doc["syncIntervalMin"], tmp.syncIntervalMin, MIN_SYNC_INTERVAL_MIN, MAX_SYNC_INTERVAL_MIN, v))
        return failf(error, "Sync-Intervall muss " STR_SYNC_MIN "–%ld Minuten sein.", MAX_SYNC_INTERVAL_MIN);
    tmp.syncIntervalMin = v;
    if(!readIntRange(doc["syncRetryMin"], tmp.syncRetryMin, MIN_SYNC_INTERVAL_MIN, MAX_SYNC_INTERVAL_MIN, v))
        return failf(error, "Wiederholungs-Intervall muss " STR_SYNC_MIN "–%ld Minuten sein.", MAX_SYNC_INTERVAL_MIN);
    tmp.syncRetryMin = v;
    if(!readIntRange(doc["rdsIntervalMin"], tmp.rdsIntervalMin, MIN_RDS_INTERVAL_MIN, MAX_RDS_INTERVAL_MIN, v))
        return failf(error, "RDS-Intervall muss 60–%ld Minuten sein.", MAX_RDS_INTERVAL_MIN);
    tmp.rdsIntervalMin = v;
    if(!readIntRange(doc["staRetries"], tmp.staRetries, MIN_STA_RETRIES, MAX_STA_RETRIES, v))
        return failf(error, "Wiederholungen je WLAN müssen 0–%ld sein.", MAX_STA_RETRIES);
    tmp.staRetries = v;
    // Funkwerte (Auswahl unter „Verbindung optimieren“): nur Stufen des Treibers bzw. 0/20/40
    if(!doc["txPower"].isNull()) {
        if(!doc["txPower"].is<int>() || !isTxLevel(doc["txPower"].as<int>()))
            return fail(error, "Sendeleistung: nur die Stufen des WLAN-Treibers (2–21 dBm).");
        tmp.txPower = doc["txPower"].as<int>();
    }
    if(!doc["apBandwidth"].isNull()) {
        const int bw = doc["apBandwidth"].is<int>() ? doc["apBandwidth"].as<int>() : -1;
        if(!isBandwidth(bw))
            return fail(error, "Bandbreite Hotspot: 0 (Standard), 20 oder 40.");
        tmp.apBandwidth = bw;
    }
    if(!doc["staBandwidth"].isNull()) {
        const int bw = doc["staBandwidth"].is<int>() ? doc["staBandwidth"].as<int>() : -1;
        if(!isBandwidth(bw))
            return fail(error, "Bandbreite Heimnetz: 0 (Standard), 20 oder 40.");
        tmp.staBandwidth = bw;
    }
    // Töne: Lautsprecher 4/8 Ω, Belastbarkeit und Lautstärke als Stufen 0–7 (speakerOn nur über /set_option)
    if(!doc["speaker4Ohm"].isNull()) {
        if(!doc["speaker4Ohm"].is<bool>())
            return fail(error, "Lautsprecher-Widerstand: true (4 Ω) oder false (8 Ω).");
        tmp.speaker4Ohm = doc["speaker4Ohm"].as<bool>() ? 1 : 0;
    }
    if(!readIntRange(doc["speakerPower"], tmp.speakerPower, 0, SPEAKER_LEVEL_MAX, v))
        return fail(error, "Belastbarkeit muss Stufe 0–7 sein.");
    tmp.speakerPower = v;
    if(!readIntRange(doc["volume"], tmp.volume, 0, SPEAKER_LEVEL_MAX, v))
        return fail(error, "Lautstärke muss Stufe 0–7 sein.");
    tmp.volume = v;
    if(!readIntRange(doc["voiceBoost"], tmp.voiceBoost, 0, VOICE_BOOST_MAX, v))
        return fail(error, "Lautstärke der Ansagen muss Stufe 0–8 sein.");
    tmp.voiceBoost = v;
    if(!readCurve(doc["alarmCurve"], tmp.alarmCurve))
        return fail(error, "Wecker-Kurve: Stufen und Lage der Mitte je 0–7.");
    if(!readCurve(doc["goodNightCurve"], tmp.goodNightCurve))
        return fail(error, "Gute-Nacht-Kurve: Stufen und Lage der Mitte je 0–7.");
    if(!readCurve(doc["alarmLightCurve"], tmp.alarmLightCurve))
        return fail(error, "Helligkeit Wecker: Stufen und Lage der Mitte je 0–7.");
    if(!readCurve(doc["goodNightLightCurve"], tmp.goodNightLightCurve))
        return fail(error, "Helligkeit Gute Nacht: Stufen und Lage der Mitte je 0–7.");
    if(!readIntRange(doc["animationSpeed"], tmp.animationSpeed, MIN_ANIMATION_SPEED, MAX_ANIMATION_SPEED, v))
        return fail(error, "Animationstempo muss 10–65535 ms sein.");
    tmp.animationSpeed = v;
    // Wecker und Schlafen
    if(!readIntRange(doc["goodNightDuration"], tmp.goodNightDuration, 1, MAX_DURATION_MIN, v))
        return failf(error, "Gute-Nacht-Dauer muss 1–%ld Minuten sein.", MAX_DURATION_MIN);
    tmp.goodNightDuration = v;
    if(!readIntRange(doc["alarmDuration"], tmp.alarmDuration, 1, MAX_DURATION_MIN, v))
        return failf(error, "Weckdauer muss 1–%ld Minuten sein.", MAX_DURATION_MIN);
    tmp.alarmDuration = v;
    tmp.getupEnabled = doc["getupEnabled"] | tmp.getupEnabled;
    tmp.getupSayTime = doc["getupSayTime"] | tmp.getupSayTime;
    // Aufsteh-Ansagen: genau 3 Werte 0–100, aufsteigend
    if(!doc["getupPct"].isNull()) {
        JsonArrayConst g = doc["getupPct"].as<JsonArrayConst>();
        if(g.isNull() || g.size() != 3)
            return fail(error, "Aufsteh-Ansagen: drei Werte in % der Weckdauer.");
        uint8_t prev = 0;
        for(uint8_t i = 0; i < 3; i++) {
            if(!g[i].is<int>() || g[i].as<int>() < prev || g[i].as<int>() > 100)
                return fail(error, "Aufsteh-Ansagen: 0–100 %, aufsteigend.");
            prev = tmp.getupPct[i] = g[i].as<int>();
        }
    }
    if(!readScene(doc["alarmScene"], tmp.alarmScene, error))
        return false;
    if(!readScene(doc["goodNightScene"], tmp.goodNightScene, error))
        return false;

    // NTP-Server: fehlt das Feld, bleibt er
    if(doc["ntpServer"].is<const char*>()) {
        if(!normalizeNtpServers(doc["ntpServer"], tmp.ntpServer, sizeof(tmp.ntpServer)))
            return failf(error, "NTP-Server: 1–3 durch Komma getrennt, zusammen höchstens %ld Zeichen, nur "
                                "Buchstaben, Ziffern, Punkt und Bindestrich.", NTP_SERVER_MAX_LEN);
    }

    // Name der Lampe: fehlt das Feld, bleibt er; sonst 1–20 Zeichen
    if(doc["lampName"].is<const char*>()) {
        const char* name = doc["lampName"];
        size_t len = strlen(name);
        if(len < 1 || len > LAMP_NAME_MAX_LEN)
            return failf(error, "Name der Lampe muss 1–%ld Zeichen lang sein.", LAMP_NAME_MAX_LEN);
        strlcpy(tmp.lampName, name, sizeof(tmp.lampName));
    }

    // Party-Tage: fehlt das Feld, bleiben sie; sonst Liste komplett ersetzen (0–8, Monat 1–12, Tag passend
    // zum Monat — 29.02. erlaubt, er wird nur in Schaltjahren gefeiert)
    JsonArrayConst cel = doc["celebrations"].as<JsonArrayConst>();
    if(!cel.isNull()) {
        if(cel.size() > MAX_CELEBRATIONS)
            return failf(error, "Höchstens %ld Party-Tage.", MAX_CELEBRATIONS);
        CelebrationDay days[MAX_CELEBRATIONS];
        memset(days, 0, sizeof(days));
        uint8_t n = 0;
        for(JsonObjectConst c : cel) {
            long m, d;
            if(!readIntRange(c["month"], 0, 1, 12, m) || !readIntRange(c["day"], 0, 1, 31, d)
               || d > daysInMonth(2024, (int)m)) // 2024 = Schaltjahr → 29.02. zulässig
                return fail(error, "Party-Tag ungültig (Tag passt nicht zum Monat).");
            days[n].month = m;
            days[n].day = d;
            n++;
        }
        memcpy(tmp.celebrations, days, sizeof(tmp.celebrations));
        tmp.celebrationCount = n;
    }

    systemSettings = tmp;
    return true;
}
