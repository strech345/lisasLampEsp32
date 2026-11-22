// RTC-Quarz-Extension — Implementierung
// Schaltet beim Boot auf den externen 32.768-kHz-Uhrenquarz um (GPIO0/GPIO1), wenn er aktiviert ist.
// Prüft via Kalibrierungsmessung ob der Quarz tatsächlich schwingt; fällt sonst sicher auf den internen
// RC-Oszillator zurück. Ist er deaktiviert, wird beim Start nicht gesucht (kostet bis zu 2 s): die Suche
// startet die Weboberfläche per Knopf (requestRtcCrystalSearch), sie läuft nicht blockierend in loop().
#include "rtc_crystal.h"
#include "store.h"
#include "event_log.h"
#include "debug_utils.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <soc/rtc.h>
#include <esp_idf_version.h>
#include <esp_private/esp_clk.h> // esp_clk_slowclk_cal_set: Kalibrierwert der Systemzeit-Umrechnung

// Zeiger auf SystemSettings für Statusabfragen nach der Initialisierung
static SystemSettings* g_settings = nullptr;

// Gemessene Frequenz des Quarzes beim letzten Boot bzw. der letzten Suche (0 = nicht gemessen)
static uint32_t s_measuredFreqHz = 0;

// Höchstwartezeit auf das Anschwingen des Quarzes. Gemessen am Gerät: der angelötete Quarz schwingt
// nach 0,5–0,8 s an (300 ms reichten nicht → „nicht erkannt“). 2 s lassen Reserve, z. B. bei Kälte.
#define RTC_XTAL_STARTUP_TIMEOUT_MS 2000
// Abstand zwischen zwei Prüfungen während des Anschwingens
#define RTC_XTAL_POLL_INTERVAL_MS 50

// Suche per Knopf: Auftrag aus dem Webserver-Task, Ablauf in loop() (rtcCrystalLoop)
static volatile bool s_searchRequested = false;
static bool s_searching = false;           // Suche läuft (nur loop())
static volatile bool s_searchBusy = false; // für die Statusabfrage: angefordert oder läuft
static uint32_t s_searchStartMs = 0, s_searchPollMs = 0;

// Berechnet Frequenz aus dem IDF-Kalibrierungswert
// cal enthält die Taktperiode in Einheiten von 1/(2^19) Sekunden
static uint32_t calcFreqFromCal(uint32_t cal) {
    if(cal == 0) return 0;
    return (uint32_t)(1000000ULL * (1ULL << 19) / cal);
}

// Prüft ob eine Frequenz zu einem 32.768-kHz-Uhrenquarz passt
static bool isCrystalFreq(uint32_t freqHz) {
    return freqHz >= 32000 && freqHz <= 33000;
}

// Kurze Messung (100 Takte, ≈ 3 ms): schwingt der Quarz gerade? cal = 0 heißt Zeitüberschreitung
static bool crystalRunning() {
    return isCrystalFreq(calcFreqFromCal(rtc_clk_cal(RTC_CAL_32K_XTAL, 100)));
}

// Genaue Messung über 1000 Takte (≈ 30 ms); setzt s_measuredFreqHz, true wenn die Frequenz passt
static bool measureCrystal(uint32_t startupMs) {
    const uint32_t cal = rtc_clk_cal(RTC_CAL_32K_XTAL, 1000);
    s_measuredFreqHz = calcFreqFromCal(cal);
    serialPrintf("RTC: Kalibrierung cal=%lu, freq=%lu Hz, Anlauf %lu ms", (unsigned long)cal,
                 (unsigned long)s_measuredFreqHz, (unsigned long)startupMs);
    return cal > 0 && isCrystalFreq(s_measuredFreqHz);
}

// Ein Prüfschritt: schwingt er (kurze Messung) und hält er auch die genaue Messung durch? Direkt nach dem
// Anschwingen besteht er die kurze schon, die genaue aber noch nicht (am Gerät: 550 ms → cal=0) — dann gilt
// er noch nicht als gefunden, der nächste Schritt misst erneut.
static bool crystalStable(uint32_t startupMs) {
    return crystalRunning() && measureCrystal(startupMs);
}

// Misst blockierend ob der externe 32-kHz-Quarz schwingt. Prüft zuerst sofort (nach Deep Sleep oder
// Software-Neustart schwingt er meist noch → ≈ 35 ms), sonst bis zu RTC_XTAL_STARTUP_TIMEOUT_MS lang alle
// RTC_XTAL_POLL_INTERVAL_MS. Ohne Quarz kostet das den vollen Timeout, mit Quarz nur die Anlaufzeit.
static bool probeCrystal() {
    rtc_clk_32k_bootstrap(200); // Anlauf-Pulse: lädt den Schwingkreis an (C3: schaltet ihn nur ein)
    const uint32_t start = millis();
    while(!crystalStable(millis() - start)) {
        if(millis() - start >= RTC_XTAL_STARTUP_TIMEOUT_MS) {
            s_measuredFreqHz = 0;
            serialPrintf("RTC: Quarz schwingt nach %lu ms nicht", (unsigned long)(millis() - start));
            return false;
        }
        delay(RTC_XTAL_POLL_INTERVAL_MS);
    }
    return true;
}

// Schaltet die RTC-Taktquelle um und trägt den neuen Kalibrierwert ein. Ohne diesen rechnet die Systemzeit
// (esp_rtc_get_time_us) weiter mit der Periode des RC-Oszillators (≈ 136 kHz) — IDF setzt ihn sonst nur
// beim Start in esp_clk_init(), vor unserer Umschaltung.
static void setSlowClock(bool crystal) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    rtc_clk_slow_src_set(crystal ? SOC_RTC_SLOW_CLK_SRC_XTAL32K : SOC_RTC_SLOW_CLK_SRC_RC_SLOW);
#else
    rtc_clk_slow_freq_set(crystal ? RTC_SLOW_FREQ_32K_XTAL : RTC_SLOW_FREQ_8MD256);
#endif
    const uint32_t before = esp_clk_slowclk_cal_get();
    const uint32_t cal = rtc_clk_cal(RTC_CAL_RTC_MUX, 1024);
    if(cal != 0)
        esp_clk_slowclk_cal_set(cal);
    serialPrintf("RTC: Kalibrierwert %lu -> %lu", (unsigned long)before, (unsigned long)cal);
}

// Speichert rtcCrystalAvailable nur bei Änderung (schont den Flash)
static void setAvailable(bool available) {
    if(g_settings->rtcCrystalAvailable == available)
        return;
    g_settings->rtcCrystalAvailable = available;
    saveSystemSettings(*g_settings);
}

// Initialisiert den RTC-Takt beim Boot.
// - Deaktiviert: keine Suche (die macht der Knopf in der Weboberfläche), Schwingkreis aus.
// - Aktiviert, nach Deep Sleep, beim vorigen Start nicht gefunden: nicht erneut suchen (sonst 2 s pro
//   Aufwachen), bleibt bis zum nächsten Einschalten auf dem RC-Oszillator.
// - Sonst: Quarz prüfen (nach Deep Sleep schwingt er noch → ≈ 35 ms) und bei Erfolg umschalten.
void initRtcCrystal(SystemSettings* settings, bool fromDeepSleep) {
    g_settings = settings;
    serialPrintf("RTC-Takt beim Start: %lu Hz", (unsigned long)rtc_clk_slow_freq_get_hz());

    if(!settings->rtcCrystalEnabled) {
        rtc_clk_32k_enable(false); // kann nach einem Neustart noch vom vorigen Lauf schwingen
        return;
    }
    if(fromDeepSleep && !settings->rtcCrystalAvailable) {
        serialPrint("RTC: Quarz beim Einschalten nicht gefunden, bleibe auf RC-Oszi");
        return;
    }

    serialPrint("RTC: Starte 32kHz-Quarz-Initialisierung...");
    const bool valid = probeCrystal();
    if(valid) {
        setSlowClock(true);
        logEventf(Ev::RTC_CRYSTAL_ACTIVE, "RTC: 32 kHz crystal active");
        serialPrintf("RTC: 32 kHz crystal active (%lu Hz)", (unsigned long)s_measuredFreqHz);
    } else {
        // Quarz fehlt oder schwingt nicht → sicher auf RC-Oszillator zurückfallen
        rtc_clk_32k_enable(false);
        logEventf(Ev::RTC_NO_CRYSTAL, "RTC: no crystal, using RC oscillator");
        serialPrint("RTC: Quarz nicht erkannt, bleibe auf RC-Oszi");
    }
    setAvailable(valid);
}

// Fordert die Suche nach dem Quarz an (aus dem Webserver-Task). false, wenn der Quarz schon Taktquelle ist
// (dann gibt es nichts zu suchen; er wird bei jedem Start geprüft).
bool requestRtcCrystalSearch() {
    if(isRtcCrystalActive())
        return false;
    s_searchBusy = true;
    s_searchRequested = true;
    return true;
}

// Führt eine angeforderte Suche aus, ohne loop() zu blockieren: Schwingkreis einschalten, dann alle
// RTC_XTAL_POLL_INTERVAL_MS kurz messen, bis er schwingt oder RTC_XTAL_STARTUP_TIMEOUT_MS um sind.
// Danach Schwingkreis wieder aus (Taktquelle bleibt der RC-Oszillator) und Ergebnis speichern.
void rtcCrystalLoop() {
    if(s_searchRequested && !s_searching) {
        s_searchRequested = false;
        s_searching = true;
        s_searchStartMs = s_searchPollMs = millis();
        rtc_clk_32k_bootstrap(200);
        serialPrint("RTC: Quarz-Suche gestartet");
    }
    if(!s_searching || millis() - s_searchPollMs < RTC_XTAL_POLL_INTERVAL_MS)
        return;
    s_searchPollMs = millis();

    const uint32_t elapsed = millis() - s_searchStartMs;
    const bool found = crystalStable(elapsed);
    if(!found && elapsed < RTC_XTAL_STARTUP_TIMEOUT_MS)
        return;
    if(!found)
        s_measuredFreqHz = 0;
    rtc_clk_32k_enable(false);
    serialPrint(found ? "RTC: Quarz gefunden" : "RTC: kein Quarz gefunden");
    setAvailable(found);
    s_searching = false;
    s_searchBusy = false;
}

// Liefert true, wenn der externe 32-kHz-Quarz aktiviert und vorhanden ist (= RTC-Taktquelle)
bool isRtcCrystalActive() {
    return g_settings != nullptr && g_settings->rtcCrystalEnabled && g_settings->rtcCrystalAvailable;
}

// Liefert den Quarz-Status als JSON für das Frontend (searching = Suche angefordert oder läuft)
String getRtcCrystalStatusJson() {
    JsonDocument doc;
    doc["enabled"]   = g_settings != nullptr && g_settings->rtcCrystalEnabled;
    doc["available"] = g_settings != nullptr && g_settings->rtcCrystalAvailable;
    doc["freqHz"]    = s_measuredFreqHz;
    doc["searching"] = (bool)s_searchBusy;
    String out;
    serializeJson(doc, out);
    return out;
}
