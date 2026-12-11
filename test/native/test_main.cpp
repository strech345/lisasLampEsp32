// Host-Tests der reinen Rechenlogik (lib/lamp_logic): nächste Weckzeit, Deep-Sleep-Dauer, TSF-Gang, Ereignis-Ringpuffer,
// Anmeldung im Heimnetz, Klangerzeuger und Lautstärke des Lautsprechers.
// Ausführen: ./test/native/run.sh (baut mit g++ und startet die Tests; Exit-Code 1 bei Fehlern).
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <ctime>
#include "alarm_calc.h"
#include "audio_gain.h"
#include "audio_synth.h"
#include "audio_upsample.h"
#include "auth_logic.h"
#include "check.h"
#include "config_sanitize.h"
#include "date_utils.h"
#include "event_ring.h"
#include "level_curve.h"
#include "sleep_calc.h"
#include "speech_ids.h"
#include "speech_pack.h"
#include "speech_plan.h"
#include <string>
#include <vector>
#include "tsf_math.h"

static const int64_t MIN = 60LL * 1000;
static const int64_t HOUR = 60 * MIN;

// Unix-Zeit für eine Ortszeit (TZ = MEZ/MESZ wie in der Firmware)
static time_t local(int y, int mo, int d, int h, int mi) {
    struct tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    t.tm_isdst = -1;
    return mktime(&t);
}

static Alarm weekly(uint8_t day, uint8_t h, uint8_t m) {
    Alarm a = {};
    a.day = day;
    a.hour = h;
    a.minute = m;
    a.active = true;
    return a;
}

// --- Wecker ---

static void alarm_later_today() {
    // Mittwoch, 18.11.2026 06:00 → Mittwochs-Wecker 07:00 = in 1 h
    Alarm a[1] = {weekly(3, 7, 0)};
    CHECK_EQ(msToNextAlarm(a, 1, local(2026, 11, 18, 6, 0), 0), 1 * HOUR);
}

static void alarm_passed_today_next_week() {
    // Mittwoch 08:00, Mittwochs-Wecker 07:00 → nächste Woche = 7 Tage − 1 h (gedeckelt auf 7 Tage)
    Alarm a[1] = {weekly(3, 7, 0)};
    CHECK_EQ(msToNextAlarm(a, 1, local(2026, 11, 18, 8, 0), 0), 7 * 24 * HOUR - 1 * HOUR);
}

static void alarm_inactive_and_empty_ignored() {
    Alarm a[2] = {weekly(3, 7, 0), {}};
    a[0].active = false;
    CHECK_EQ(msToNextAlarm(a, 2, local(2026, 11, 18, 6, 0), 0), -1);
}

static void alarm_earliest_wins_and_usec() {
    // Donnerstag 07:00 und Mittwoch 06:30; jetzt Mittwoch 06:00:00.250 → 30 min − 250 ms
    Alarm a[2] = {weekly(4, 7, 0), weekly(3, 6, 30)};
    CHECK_EQ(msToNextAlarm(a, 2, local(2026, 11, 18, 6, 0), 250000), 30 * MIN - 250);
}

static void alarm_across_dst_spring() {
    // Samstag 28.03.2026 07:00 → Sonntags-Wecker 07:00 am 29.03. (Umstellung auf Sommerzeit): nur 23 h
    Alarm a[1] = {weekly(7, 7, 0)};
    CHECK_EQ(msToNextAlarm(a, 1, local(2026, 3, 28, 7, 0), 0), 23 * HOUR);
}

static void alarm_reached_window() {
    const int G = 10 * 60;
    // normaler Tag: 07:00 erreicht von 07:00:00 bis 07:09:59
    CHECK(!alarmReachedWithin(local(2026, 11, 18, 6, 59), 7, 0, G));
    CHECK(alarmReachedWithin(local(2026, 11, 18, 7, 0), 7, 0, G));
    CHECK(alarmReachedWithin(local(2026, 11, 18, 7, 9) + 59, 7, 0, G));
    CHECK(!alarmReachedWithin(local(2026, 11, 18, 7, 10), 7, 0, G));
    // kurz nach Mitternacht: Rückblick reicht in den Vortag
    CHECK(alarmReachedWithin(local(2026, 11, 18, 0, 0) + 30, 0, 0, G));
    CHECK(!alarmReachedWithin(local(2026, 11, 18, 0, 3), 0, 5, G));
}

static void alarm_reached_in_skipped_dst_hour() {
    const int G = 10 * 60;
    // 29.03.2026: 01:59:59 MEZ → 03:00:00 MESZ. Wecker 02:30 gilt ab 03:00 als erreicht, 10 min lang
    const time_t jump = local(2026, 3, 29, 1, 59) + 60; // = 03:00 MESZ
    CHECK(!alarmReachedWithin(jump - 1, 2, 30, G));
    CHECK(alarmReachedWithin(jump, 2, 30, G));
    CHECK(alarmReachedWithin(jump + 9 * 60 + 59, 2, 30, G));
    CHECK(!alarmReachedWithin(jump + 10 * 60, 2, 30, G));
    // Wecker 03:00 an diesem Tag ganz normal
    CHECK(alarmReachedWithin(jump, 3, 0, G));
}

static void alarm_once_future_and_past() {
    Alarm a[1] = {};
    a[0].active = true;
    a[0].once = true;
    a[0].onceYear = 2026;
    a[0].onceMonth = 11;
    a[0].onceDay = 20;
    a[0].hour = 9;
    // 18.11. 09:00 → 2 Tage
    CHECK_EQ(msToNextAlarm(a, 1, local(2026, 11, 18, 9, 0), 0), 48 * HOUR);
    // 21.11. → vorbei, zählt nicht
    CHECK_EQ(msToNextAlarm(a, 1, local(2026, 11, 21, 9, 0), 0), -1);
}

// --- Datum ---

static void date_days_and_leap_years() {
    CHECK_EQ(daysInMonth(2026, 2), 28);
    CHECK_EQ(daysInMonth(2028, 2), 29);
    CHECK_EQ(daysInMonth(2100, 2), 28); // durch 100, nicht durch 400 teilbar
    CHECK_EQ(daysInMonth(2000, 2), 29);
    CHECK_EQ(daysInMonth(2026, 4), 30);
    CHECK_EQ(daysInMonth(2026, 13), 0);
    CHECK(isValidDate(2028, 2, 29));
    CHECK(!isValidDate(2026, 2, 29));
    CHECK(!isValidDate(2026, 2, 31));
    CHECK(!isValidDate(2026, 4, 31));
    CHECK(!isValidDate(2026, 1, 0));
    CHECK(isValidDate(2026, 12, 31));
}

// --- Plausibilisierung von Licht und Weckzeiten ---

// Gültiges Licht (wie die Standardwerte der Firmware)
static LightConfig goodLight() {
    LightConfig c;
    std::memset(&c, 0, sizeof(c));
    c.sets[0] = {1, 0, SOUND_OFF, {255, 255, 255}};
    c.sets[1] = {2, 1, SOUND_WAVES, {255, 255, 255}};
    c.setCount = 2;
    c.activeSet = 1;
    c.brightnessMode = 5;
    return c;
}

// Gültige Weckzeiten: ein wöchentlicher Wecker
static AlarmConfig goodAlarms() {
    AlarmConfig a;
    std::memset(&a, 0, sizeof(a));
    a.alarms[0] = weekly(1, 7, 0);
    return a;
}

static void sanitize_keeps_valid_config() {
    LightConfig c = goodLight();
    LightConfig before = c;
    CHECK(!sanitizeLightConfig(c));
    CHECK(std::memcmp(&c, &before, sizeof(c)) == 0);
    AlarmConfig a = goodAlarms();
    AlarmConfig aBefore = a;
    CHECK(!sanitizeAlarmConfig(a));
    CHECK(std::memcmp(&a, &aBefore, sizeof(a)) == 0);
}

static void sanitize_repairs_sets_and_indices() {
    LightConfig c = goodLight();
    c.setCount = 0;
    c.activeSet = 9;
    c.brightnessMode = 200;
    CHECK(sanitizeLightConfig(c));
    CHECK_EQ(c.setCount, 1);
    CHECK_EQ(c.sets[0].colorMode, 1);
    CHECK_EQ(c.activeSet, 0);
    CHECK_EQ(c.brightnessMode, 7);

    LightConfig d = goodLight();
    d.setCount = 40;
    d.sets[1].colorMode = 9;
    d.sets[1].animationMode = 7;
    d.sets[1].sound = 15; // ungültiger Klang → aus
    CHECK(sanitizeLightConfig(d));
    CHECK_EQ(d.setCount, MAX_LIGHT_SETS);
    CHECK_EQ(d.sets[1].colorMode, 1);
    CHECK_EQ(d.sets[1].animationMode, 0);
    CHECK_EQ(d.sets[1].sound, SOUND_OFF);
}

// Klang einer Szene: gültige Werte bleiben, die Szene bleibt 5 Byte groß (Bitfelder teilen sich ein Byte)
static void sanitize_keeps_valid_sound() {
    LightConfig c = goodLight();
    CHECK(!sanitizeLightConfig(c));
    CHECK_EQ(c.sets[1].sound, SOUND_WAVES);
    CHECK_EQ(c.sets[1].animationMode, 1);
    CHECK_EQ((int)sizeof(LightSet), 5);
}

static void sanitize_clears_broken_alarms() {
    AlarmConfig c = goodAlarms();
    c.alarms[1] = weekly(9, 7, 0); // Tag 9
    c.alarms[2] = weekly(1, 25, 0); // Stunde 25
    c.alarms[3].once = true;        // 31.02.
    c.alarms[3].active = true;
    c.alarms[3].onceYear = 2026;
    c.alarms[3].onceMonth = 2;
    c.alarms[3].onceDay = 31;
    CHECK(sanitizeAlarmConfig(c));
    CHECK_EQ(c.alarms[0].day, 1); // gültiger bleibt
    CHECK(!c.alarms[1].active && c.alarms[1].day == 0);
    CHECK(!c.alarms[2].active && c.alarms[2].hour == 0);
    CHECK(!c.alarms[3].active && !c.alarms[3].once);
}

// --- Deep-Sleep-Dauer ---

static SleepParams sleepParams(int64_t alarm, int64_t celebration) {
    SleepParams p;
    p.maxSleepMs = 5 * HOUR;
    p.msToAlarm = alarm;
    p.msToCelebration = celebration;
    p.leadMs = 5 * MIN;
    p.driftPpm = 15000; // RC-Oszillator 1,5 %
    p.minSleepMs = 2 * MIN;
    return p;
}

static void sleep_no_events_full_interval() {
    CHECK_EQ(calcSleepMs(sleepParams(-1, -1)), 5 * HOUR);
}

static void sleep_alarm_running_or_imminent() {
    CHECK_EQ(calcSleepMs(sleepParams(0, -1)), 0);         // Wecker läuft
    CHECK_EQ(calcSleepMs(sleepParams(4 * MIN, -1)), 0);   // im Vorlauffenster
}

static void sleep_wakes_before_alarm_with_drift() {
    // Wecker in 2 h: Vorlauf 5 min + 1,5 % von 2 h (108 s) → 2 h − 5 min − 108 s
    CHECK_EQ(calcSleepMs(sleepParams(2 * HOUR, -1)), 2 * HOUR - 5 * MIN - 108000);
}

static void sleep_short_window_stays_awake() {
    // Wecker in 6 min: Fenster < 2 min → wach bleiben
    CHECK_EQ(calcSleepMs(sleepParams(6 * MIN, -1)), 0);
}

static void sleep_alarm_just_beyond_lead_not_ignored() {
    // Wecker in 5 min + 2 s: Vorlauf + Drift (5 min + 4,5 s) ist größer als die Wartezeit. Der Wecker darf
    // dann nicht übersehen werden (sonst 5 h Schlaf) — die Lampe muss wach bleiben.
    CHECK_EQ(calcSleepMs(sleepParams(5 * MIN + 2000, -1)), 0);
}

static void sleep_celebration_far_away_no_overflow() {
    // Feier in 200 Tagen (> 2^32 ms): darf die Schlafdauer nicht verkürzen
    CHECK_EQ(calcSleepMs(sleepParams(-1, 200LL * 24 * HOUR)), 5 * HOUR);
}

// --- TSF ---

static const uint8_t TSF_BSSID[6] = {0x3a, 0x11, 0x22, 0x33, 0x44, 0x55};

static TsfEntry tsfEntry(uint64_t tsf, uint64_t unixUs) {
    TsfEntry e;
    tsfInitEntry(e, TSF_BSSID, tsf, unixUs, -60, 6, 0);
    return e;
}

static void tsf_entry_is_compact() {
    CHECK_EQ(sizeof(TsfEntry), 32u);
    CHECK_EQ(sizeof(TsfCheck), 8u);
    TsfEntry e = tsfEntry(1, 2);
    CHECK_EQ(e.channel, 6);
    CHECK_EQ(tsfDriftPpb(e), TSF_DRIFT_UNKNOWN); // neu: Gang unbekannt (Unsicherheit 100 ppm)
    CHECK(!tsfDriftKnown(e));
    CHECK(tsfDriftSdPpb(e) > 99000 && tsfDriftSdPpb(e) < 101000);
    CHECK_EQ(tsfReachS(e, 1.0), 0u);
    TsfEntry g;
    tsfInitEntry(g, TSF_BSSID, 1, 2, -60, 1, 40); // Generation hat 4 Bit
    CHECK_EQ(g.gen, TSF_GEN_MAX);
}

// Uhrzeit wird in ms gespeichert, der Zähler um den Rundungsrest mitverschoben: Schätzungen bleiben µs-genau
static void tsf_ref_rounding_keeps_exact_time() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL + 123457; // krumme µs
    TsfEntry e = tsfEntry(T0, U0);
    CHECK_EQ(tsfUnixUs(e) % 1000, 0u);
    CHECK_EQ(e.tsf_us - T0, tsfUnixUs(e) - U0); // beide um denselben Rest verschoben
    CHECK_EQ(tsfEstimateUnixUs(e, T0 + 3600000000ULL), U0 + 3600000000ULL);
    // Router-Kennung: letzte 3 Bytes der BSSID
    CHECK_EQ(tsfBssidId(TSF_BSSID), 0x334455u);
    CHECK_EQ((uint32_t)e.bssid_id, 0x334455u);
    // größter speicherbarer Zähler bleibt erhalten
    TsfEntry m = tsfEntry(TSF_MAX_US - 1000, U0 - 123457);
    CHECK_EQ((uint64_t)m.tsf_us, TSF_MAX_US - 1000);
}

static void tsf_estimate_without_and_with_drift() {
    const uint64_t T0 = 1000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    TsfEntry e = tsfEntry(T0, U0);
    // ohne Gang: Zählerdifferenz = Zeitdifferenz
    CHECK_EQ(tsfEstimateUnixUs(e, T0 + 3600000000ULL) - U0, 3600000000LL);
    // Router-Zähler 10 ppm zu schnell: nach 1 h Zähler 36 ms mehr → echte Zeit 36 ms weniger
    e.drift_cppb = 1000000; // 10 ppm in 0,01 ppb
    CHECK_EQ(tsfEstimateUnixUs(e, T0 + 3600000000ULL) - U0, 3600000000LL - 36000);
}

// --- Kalman-Filter (Szenarien wie test/sim/tsf_gang_sim.py) ---

// Router-Zähler mit Gang ppm (ab stepAt Tagen + stepPpm), ab jumpAt Tagen um jumpUs versetzt, ab restartAt neu
struct KfWorld {
    double ppm = -12.0;
    double stepAt = -1, stepPpm = 0;
    double jumpAt = -1;
    int64_t jumpUs = 0;
    double restartAt = -1;
    uint64_t c0 = 5000000000000ULL; // läuft seit ~58 Tagen
    uint64_t u0 = 1795000000ULL * 1000000ULL;
    uint64_t counter(double t) const {
        const double day = 86400.0;
        double c = t * (1 + ppm * 1e-6);
        if(stepAt >= 0 && t > stepAt * day)
            c += (t - stepAt * day) * stepPpm * 1e-6;
        int64_t us = (int64_t)llround(c * 1e6);
        if(jumpAt >= 0 && t > jumpAt * day)
            us += jumpUs;
        if(restartAt >= 0 && t > restartAt * day) // neu gestartet: Zähler ab 0, gleicher Quarz (gleicher Gang)
            return (uint64_t)llround((t - restartAt * day) * (1 + ppm * 1e-6) * 1e6);
        return c0 + (uint64_t)us;
    }
};

// Reproduzierbares Normalrauschen (eigener Zufallsgenerator, unabhängig von der Plattform)
static uint64_t g_kfRng = 88172645463325252ULL;
static double kfGauss() {
    auto next = [] {
        g_kfRng ^= g_kfRng << 13;
        g_kfRng ^= g_kfRng >> 7;
        g_kfRng ^= g_kfRng << 17;
        return ((g_kfRng >> 11) + 0.5) / 9007199254740992.0;
    };
    const double a = next(), b = next();
    return sqrt(-2 * log(a)) * cos(6.283185307179586 * b);
}

// Ein Abgleich zur echten Zeit t (s) mit NTP-Fehler errS (+ 3 ms Rauschen)
static uint8_t kfFeed(TsfEntry& e, const KfWorld& w, double t, double errS = 0) {
    const double ntp = t + errS + 0.003 * kfGauss();
    return tsfKalmanStep(e, w.counter(t), w.u0 + (uint64_t)llround(ntp * 1e6), nullptr);
}

// Neuer Eintrag zur Zeit 0 und Abgleiche alle 5 h bis zum Tag days; zählt die Ergebnisse
static TsfEntry kfRun(const KfWorld& w, double days, int* counts = nullptr, double glitchAt = -1, double glitchS = 0) {
    g_kfRng = 88172645463325252ULL;
    TsfEntry e;
    tsfInitEntry(e, TSF_BSSID, w.counter(0), w.u0, -60, 6, 0);
    for(double t = 5 * 3600.0; t <= days * 86400.0; t += 5 * 3600.0) {
        const uint8_t r = kfFeed(e, w, t, (glitchAt >= 0 && fabs(t - glitchAt) < 1) ? glitchS : 0);
        if(counts) {
            counts[r & 0x0f]++;
            if(r & TSF_KF_CHANGE)
                counts[5]++;
        }
    }
    return e;
}

static double driftPpm(const TsfEntry& e) {
    return e.drift_cppb * 1e-5; // 0,01 ppb → ppm
}

// Stabiler Gang: Schätzung wird mit der Zeit sehr genau, Reichweite lang, keine Fehlalarme
static void tsf_kf_stable_converges() {
    KfWorld w;
    int n[6] = {};
    const TsfEntry e = kfRun(w, 20, n);
    CHECK(fabs(driftPpm(e) - (-12.0)) < 0.02);
    CHECK(tsfDriftKnown(e));
    std::printf("    Gang %.4f ppm ± %u ppb, Reichweite %u Tage\n", driftPpm(e), tsfDriftSdPpb(e),
                tsfReachS(e, 1.0) / 86400);
    CHECK(tsfDriftSdPpb(e) < 60);
    CHECK(tsfReachS(e, 1.0) > 60u * 86400);
    CHECK_EQ(n[TSF_KF_REJECTED] + n[TSF_KF_PHASE_RESET] + n[TSF_KF_DRIFT_RESET], 0);
    // Uhrzeit aus dem Bezug: 7 Tage später auf wenige ms genau
    const double t = 27 * 86400.0;
    const int64_t err = (int64_t)tsfEstimateUnixUs(e, w.counter(t)) - (int64_t)(w.u0 + (uint64_t)(t * 1e6));
    CHECK(err > -30000 && err < 30000);
}

// Gang über 200 ppm (z. B. +649 ppm ≈ 56 s/Tag) gilt als unplausibel → Eintrag wird gelöscht; normaler Gang nicht
static void tsf_drift_implausible() {
    TsfEntry e;
    tsfInitEntry(e, TSF_BSSID, 1000000, 1795000000ULL * 1000000ULL, -60, 6, 0);
    CHECK(!tsfDriftImplausible(e));
    e.drift_cppb = 64900000; // +649 ppm
    CHECK(tsfDriftImplausible(e));
    e.drift_cppb = -64900000;
    CHECK(tsfDriftImplausible(e));
    e.drift_cppb = -1200000; // -12 ppm
    CHECK(!tsfDriftImplausible(e));
}

// Einzelner Ausrutscher (800 ms) wird verworfen und ändert den Gang nicht
static void tsf_kf_rejects_glitch() {
    KfWorld w;
    TsfEntry e = kfRun(w, 10);
    const int32_t before = e.drift_cppb;
    CHECK_EQ(kfFeed(e, w, 10.2 * 86400, 0.8), TSF_KF_REJECTED);
    CHECK_EQ(e.drift_cppb, before);
    CHECK_EQ(kfFeed(e, w, 10.4 * 86400) & 0x0f, TSF_KF_UPDATED);
    CHECK_EQ(e.rej_n, 0);
    // unplausibel (1000 ppm über 5 h = 18 s) wird ebenso verworfen
    CHECK_EQ(kfFeed(e, w, 10.6 * 86400, 18.0), TSF_KF_REJECTED);
}

// Ausrutscher ganz am Anfang (der zweite Abgleich): Der falsche Start-Gang wird erkannt und korrigiert
static void tsf_kf_glitch_at_start_heals() {
    KfWorld w;
    int n[6] = {};
    const TsfEntry e = kfRun(w, 12, n, 5 * 3600.0, 0.75);
    CHECK(n[TSF_KF_DRIFT_RESET] >= 1);
    CHECK(fabs(driftPpm(e) - (-12.0)) < 0.1);
}

// Zählersprung (+300 ms, Router stellt TSF nach): dreimal verworfen, dann Phase neu — der Gang bleibt.
// (Sprünge im Bereich der NTP-Unschärfe, z. B. 50 ms, gleicht der Filter dagegen sanft aus.)
static void tsf_kf_phase_jump_keeps_drift() {
    KfWorld w;
    w.jumpAt = 10.1;
    w.jumpUs = 300000;
    int n[6] = {};
    const TsfEntry e = kfRun(w, 14, n);
    CHECK_EQ(n[TSF_KF_PHASE_RESET], 1);
    CHECK_EQ(n[TSF_KF_DRIFT_RESET], 0);
    CHECK(fabs(driftPpm(e) - (-12.0)) < 0.05);
}

// Gang ändert sich um +0,5 ppm (Heizung an): CUSUM erkennt es, der Filter zieht nach
static void tsf_kf_detects_drift_change() {
    KfWorld w;
    w.stepAt = 10;
    w.stepPpm = 0.5;
    int n[6] = {};
    const TsfEntry e = kfRun(w, 14, n);
    CHECK(n[5] >= 1); // Änderung erkannt
    CHECK(fabs(driftPpm(e) - (-11.5)) < 0.15);
}

// Router-Neustart (Zähler kleiner): Phase neu, Gang bleibt (gleicher Quarz)
static void tsf_kf_restart_keeps_drift() {
    KfWorld w;
    TsfEntry e = kfRun(w, 10);
    const int32_t before = e.drift_cppb;
    w.restartAt = 10.1;
    CHECK_EQ(kfFeed(e, w, 10.2 * 86400), TSF_KF_RESTART);
    CHECK_EQ(e.drift_cppb, before);
    CHECK(tsfDriftKnown(e));
    // Zwei Abgleiche kurz hintereinander (z. B. von Hand) richten keinen Schaden an
    CHECK_EQ(kfFeed(e, w, 10.4 * 86400) & 0x0f, TSF_KF_UPDATED);
    CHECK_EQ(kfFeed(e, w, 10.4 * 86400 + 10) & 0x0f, TSF_KF_UPDATED);
    CHECK(fabs(driftPpm(e) - (-12.0)) < 0.05);
}

// Neu basieren im Fallback: Gang bleibt, außer bei einem Ausreißer
static void tsf_kf_rebase() {
    KfWorld w;
    TsfEntry e = kfRun(w, 10);
    const int32_t before = e.drift_cppb;
    tsfRebase(e, w.counter(11 * 86400.0), w.u0 + (uint64_t)(11 * 86400.0 * 1e6), 50000, false);
    CHECK_EQ(e.drift_cppb, before);
    CHECK(tsfDriftKnown(e));
    tsfRebase(e, w.counter(12 * 86400.0), w.u0 + (uint64_t)(12 * 86400.0 * 1e6), 50000, true);
    CHECK(!tsfDriftKnown(e));
}

static void tsf_same_router_by_counter() {
    // Zwei WLANs eines Routers: Zähler 100 ms auseinander, Empfang 100,3 ms auseinander → gleicher Zähler
    CHECK(tsfSameRouter(9000100000ULL, 5100300, 9000000000ULL, 5000000));
    // gemessen: WLANs eines Routers um 51 ms gegeneinander versetzt
    CHECK(tsfSameRouter(9000051000ULL, 5000000, 9000000000ULL, 5000000));
    // anderer Router: Zähler um Sekunden verschoben
    CHECK(!tsfSameRouter(9003100000ULL, 5100300, 9000000000ULL, 5000000));
    CHECK(!tsfSameRouter(9000000000ULL, 5000000, 9000000000ULL, 5150000)); // 150 ms > 100 ms
}

static void tsf_remove_stored_duplicates() {
    const uint64_t U0 = 1795000000ULL * 1000000ULL;
    TsfEntry e[4];
    tsfInitEntry(e[0], TSF_BSSID, 5000000000ULL, U0, -80, 6, 0);          // Router A, WLAN 1
    tsfInitEntry(e[1], TSF_BSSID, 7000000000ULL, U0 + 1000, -60, 1, 0);   // Router B
    tsfInitEntry(e[2], TSF_BSSID, 5000034000ULL, U0 + 2000, -70, 6, 0);   // Router A, WLAN 2 (34 ms versetzt, stärker)
    tsfInitEntry(e[3], TSF_BSSID, 5000000000ULL + 3600000000ULL, U0 + 3600000000ULL, -50, 6, 0); // 1 h später: nicht vergleichbar
    const uint8_t n = tsfRemoveDuplicates(e, 4);
    CHECK_EQ(n, 3);
    CHECK_EQ(e[0].tsf_us, 7000000000ULL); // B bleibt
    CHECK_EQ(e[1].rssi, -70);             // von A bleibt das stärkere WLAN
}

static void tsf_beacon_channel_from_ds_element() {
    uint8_t f[60] = {0x80, 0x00};
    // Elemente ab Byte 36: SSID "ab", Raten (1 Byte), DS Parameter Set = Kanal 11
    const uint8_t ies[] = {0, 2, 'a', 'b', 1, 1, 0x82, 3, 1, 11};
    std::memcpy(f + 36, ies, sizeof(ies));
    CHECK_EQ(tsfBeaconChannel(f, 36 + sizeof(ies)), 11);
    CHECK_EQ(tsfBeaconChannel(f, 36 + 7), 0); // abgeschnitten vor dem DS-Element
    f[36 + 9] = 99;                           // ungültiger Kanal
    CHECK_EQ(tsfBeaconChannel(f, 36 + sizeof(ies)), 0);
}

static void tsf_fallback_channel_order() {
    TsfEntry e[5];
    const uint8_t ch[5] = {6, 1, 1, 11, 1};
    for(int i = 0; i < 5; i++)
        tsfInitEntry(e[i], TSF_BSSID, 1, 2, -60, ch[i], 0);
    uint8_t out[TSF_MAX_CHANNEL], known = 0;
    const uint8_t n = tsfFallbackChannels(e, 5, 1, 13, out, &known);
    CHECK_EQ(known, 3);
    CHECK_EQ(n, 13);
    CHECK_EQ(out[0], 1); // 3 Router
    CHECK_EQ(out[1], 6); // Gleichstand 6/11 → niedrigerer zuerst
    CHECK_EQ(out[2], 11);
    CHECK_EQ(out[3], 2); // danach die übrigen der Reihe nach
    CHECK_EQ(out[12], 13);
}

// Haupt- und Gastnetz mit gleicher Kennung, aber getrennten Zählern: Der Eintrag gehört zu dem WLAN, dessen
// Zähler zum gespeicherten Bezug passt (Bezug + vergangene Zeit), nicht zum zuerst gehörten
static void tsf_counter_mismatch_picks_same_clock() {
    const uint64_t DAY = 86400ULL * 1000000ULL, HOUR = 3600ULL * 1000000ULL;
    const uint64_t U0 = 1795000000ULL * 1000000ULL;
    TsfEntry e = tsfEntry(5 * DAY, U0);              // Hauptnetz: läuft seit 5 Tagen
    const uint64_t now = U0 + 2 * HOUR;               // Snapshot 2 h später
    const uint64_t mainTsf = 5 * DAY + 2 * HOUR + 40; // gleiche Uhr, 40 µs Gang
    const uint64_t guestTsf = 1 * HOUR;               // Gastnetz: eigener Zähler, seit 1 h
    CHECK_EQ(tsfCounterMismatchUs(e, mainTsf, now), 40u);
    CHECK(tsfCounterMismatchUs(e, guestTsf, now) > 4 * DAY);
    // Router neu gestartet: beide Zähler klein, der Abstand bleibt trotzdem definiert (kein Überlauf)
    CHECK(tsfCounterMismatchUs(e, 10, now) > 5 * DAY);
}

// --- Ereignis-Ringpuffer ---

static bool ringKnown(uint8_t t) { return t >= 1 && t <= 20; }

static void ring_gap_is_counter_minutes() {
    // Der Zähler wird von der Hülle schon auf ganze Minuten abgerundet; der Abstand ist die Differenz
    EventLog l;
    ringReset(l);
    ringAppend(l, 1, 100);
    ringAppend(l, 2, 130);
    CHECK_EQ(l.e[1].gapMin, 30);
    CHECK_EQ(l.anchorMin, 130u);
    ringAppend(l, 3, 130); // gleiche Minute: Abstand 0
    CHECK_EQ(l.e[2].gapMin, 0);
    CHECK_EQ(l.e[0].gapMin, 0); // erster Eintrag
}

static void ring_overflow_keeps_newest() {
    EventLog l;
    ringReset(l);
    for (int i = 0; i < 210; i++) ringAppend(l, (uint8_t)(1 + i % 20), 1000 + i);
    CHECK_EQ(l.count, EVENT_LOG_SIZE);
    CHECK_EQ(ringSeqAt(l, 0), 11u);
    CHECK_EQ(ringSeqAt(l, EVENT_LOG_SIZE - 1), 210u);
    CHECK_EQ(ringTypeAt(l, 0), 1 + 10 % 20);
    CHECK_EQ(ringAgeAt(l, EVENT_LOG_SIZE - 1, 1209), 0u);
    CHECK_EQ(ringAgeAt(l, 0, 1209), 199u);
    CHECK(ringValid(l, ringKnown));
}

static void ring_time_jump_for_long_gap() {
    EventLog l;
    ringReset(l);
    ringAppend(l, 1, 1000);
    const uint32_t gap = 60u * 1440u; // 60 Tage > GAP_MAX (≈45,5 Tage)
    ringAppend(l, 2, 1000 + gap);
    CHECK_EQ(l.count, 3);
    CHECK_EQ(ringTypeAt(l, 1), EV_TIME_JUMP);
    CHECK_EQ(l.e[(l.head + 1) % EVENT_LOG_SIZE].gapMin, GAP_MAX);
    CHECK_EQ(l.e[(l.head + 2) % EVENT_LOG_SIZE].gapMin, gap - GAP_MAX);
    CHECK_EQ(l.nextSeq, 4u); // der Zeitsprung zählt als Eintrag
    // Alter des ersten: Zeitsprung und Rest werden mitgezählt
    CHECK_EQ(ringAgeAt(l, 0, 1000 + gap), gap);
    CHECK_EQ(ringAgeAt(l, 2, 1000 + gap), 0u);
}

static void ring_age_over_several_entries() {
    EventLog l;
    ringReset(l);
    ringAppend(l, 1, 500);
    ringAppend(l, 2, 510);
    ringAppend(l, 3, 540);
    ringAppend(l, 4, 541);
    const uint32_t now = 550; // neuester ist 9 min her
    CHECK_EQ(ringAgeAt(l, 3, now), 9u);
    CHECK_EQ(ringAgeAt(l, 2, now), 10u);
    CHECK_EQ(ringAgeAt(l, 1, now), 40u);
    CHECK_EQ(ringAgeAt(l, 0, now), 50u);
    CHECK_EQ(ringAgeAt(l, 4, now), AGE_UNKNOWN); // außerhalb
    CHECK(!ringGapBefore(l, 2));
}

static void ring_counter_reset_gives_unknown() {
    EventLog l;
    ringReset(l);
    ringAppend(l, 1, 5000);
    ringAppend(l, 2, 5010);
    ringAppend(l, 3, 20);   // Zähler kleiner als Anker (Stromausfall ohne Erkennung)
    CHECK_EQ(l.e[(l.head + 2) % EVENT_LOG_SIZE].gapMin, GAP_UNKNOWN);
    ringAppend(l, 4, 30);
    CHECK(ringGapBefore(l, 2));
    CHECK(!ringGapBefore(l, 1));
    CHECK_EQ(ringAgeAt(l, 3, 35), 5u);
    CHECK_EQ(ringAgeAt(l, 2, 35), 15u);
    CHECK_EQ(ringAgeAt(l, 1, 35), AGE_UNKNOWN);
    CHECK_EQ(ringAgeAt(l, 0, 35), AGE_UNKNOWN);
    // jetzt kleiner als Anker → alles unbekannt
    CHECK_EQ(ringAgeAt(l, 3, 10), AGE_UNKNOWN);
}

static void ring_valid_rejects_broken() {
    EventLog l;
    ringReset(l);
    ringAppend(l, 1, 10);
    ringAppend(l, EV_TIME_JUMP, 11);
    CHECK(ringValid(l, ringKnown));
    EventLog a = l;
    a.head = EVENT_LOG_SIZE;
    CHECK(!ringValid(a, ringKnown));
    EventLog b = l;
    b.e[0].type = 99;
    CHECK(!ringValid(b, ringKnown));
    EventLog c = l;
    c.count = EVENT_LOG_SIZE + 1;
    CHECK(!ringValid(c, ringKnown));
    EventLog d = l;
    d.nextSeq = 1; // kleiner als count
    CHECK(!ringValid(d, ringKnown));
}

// --- Anmeldung im Heimnetz ---

static void auth_const_time_equals() {
    CHECK(constTimeEquals("geheim", "geheim"));
    CHECK(!constTimeEquals("geheim", "geheiM"));
    CHECK(!constTimeEquals("geheim", "geheim1"));
    CHECK(!constTimeEquals("geheim", "gehei"));
    CHECK(!constTimeEquals("ab", "abab")); // Wiederholung des kürzeren Texts ist nicht gleich
    CHECK(!constTimeEquals("", "x"));
    CHECK(!constTimeEquals("x", ""));
    CHECK(constTimeEquals("", ""));
    CHECK(constTimeEquals(nullptr, ""));
}

static void auth_lock_after_fails_and_release() {
    LoginGuard g = {};
    for(int i = 0; i < LOGIN_MAX_FAILS - 1; i++)
        CHECK(!loginFailed(g, 1000));
    CHECK(!loginLocked(g, 1000));
    CHECK(loginFailed(g, 2000)); // fünfter Fehlversuch sperrt
    CHECK(loginLocked(g, 2000 + LOGIN_LOCK_MS - 1));
    CHECK(!loginLocked(g, 2000 + LOGIN_LOCK_MS)); // Sperre abgelaufen, Zähler neu
    CHECK_EQ(g.fails, 0);
    CHECK(!loginFailed(g, 70000));
    loginSucceeded(g);
    CHECK_EQ(g.fails, 0);
}

static void auth_lock_survives_millis_overflow() {
    LoginGuard g = {};
    for(int i = 0; i < LOGIN_MAX_FAILS; i++)
        loginFailed(g, 0xFFFFFF00u);
    CHECK(loginLocked(g, 0x100u)); // 512 ms später, über den Überlauf hinweg
    CHECK(!loginLocked(g, 0xFFFFFF00u + LOGIN_LOCK_MS));
}

static void auth_hex() {
    const uint8_t b[] = {0x00, 0x9f, 0xa5, 0xff};
    char out[9];
    bytesToHex(b, sizeof(b), out, sizeof(out));
    CHECK(std::strcmp(out, "009fa5ff") == 0);
    char small[4];
    bytesToHex(b, sizeof(b), small, sizeof(small)); // zu klein: abgeschnitten, aber mit Endnull
    CHECK(std::strcmp(small, "00") == 0);
}

// --- Klangerzeuger (audio_synth) ---

// 10 s Sanfter Ton: nie über ±32767, deutlich hörbar (RMS > 1000), klingt zwischen den Anschlägen ab
static void synth_chime_range_and_level() {
    static int16_t buf[10 * AUDIO_SAMPLE_RATE];
    SynthState s;
    synthInit(s, SOUND_CHIME, 1);
    synthRender(s, buf, 10 * AUDIO_SAMPLE_RATE);
    double sum = 0;
    int peak = 0;
    for(int16_t v : buf) {
        sum += (double)v * v;
        if(std::abs(v) > peak)
            peak = std::abs(v);
    }
    CHECK(peak <= 32767);
    CHECK(peak > 20000); // Anschlag laut genug
    CHECK(std::sqrt(sum / (10 * AUDIO_SAMPLE_RATE)) > 1000);
    // Spitze in der letzten Zehntelsekunde vor dem zweiten Anschlag: nach 4 s Abklingen (Zeitkonstante 1 s) < 5 %
    int late = 0;
    for(int i = 4 * AUDIO_SAMPLE_RATE - AUDIO_SAMPLE_RATE / 10; i < 4 * AUDIO_SAMPLE_RATE; i++)
        if(std::abs(buf[i]) > late)
            late = std::abs(buf[i]);
    CHECK(late < peak / 20);
    // nach 1 s noch hörbar (≈ 37 %): Spitze um die Sekunde herum > 25 % der Anfangsspitze
    int oneSec = 0;
    for(int i = AUDIO_SAMPLE_RATE; i < AUDIO_SAMPLE_RATE + AUDIO_SAMPLE_RATE / 50; i++)
        if(std::abs(buf[i]) > oneSec)
            oneSec = std::abs(buf[i]);
    CHECK(oneSec > peak / 4);
}

// Gleicher Klang und Startwert → gleiche Ausgabe, auch wenn in unterschiedlich großen Stücken gerechnet
static void synth_same_seed_same_output() {
    static int16_t a[AUDIO_SAMPLE_RATE], b[AUDIO_SAMPLE_RATE];
    SynthState s1, s2;
    synthInit(s1, SOUND_CHIME, 42);
    synthInit(s2, SOUND_CHIME, 42);
    synthRender(s1, a, AUDIO_SAMPLE_RATE);
    for(int i = 0; i < AUDIO_SAMPLE_RATE; i += 240)
        synthRender(s2, b + i, 240); // wie im Audio-Task: 10-ms-Blöcke
    CHECK(std::memcmp(a, b, sizeof(a)) == 0);
}

// Wellen, Regen, Gewitter, Handpan, Wind: 30 s in 10-ms-Blöcken → kaum begrenzte Proben (< 0,1 %), Pegel im
// hörbaren Bereich (RMS 500–12000). Wellen: hörbarer Puls (lautestes Sekunden-RMS mindestens 1,5 × leisestes), aber
// nie still (leisestes mindestens ein Viertel des lautesten).
static void synth_noise_levels() {
    static int16_t buf[30 * AUDIO_SAMPLE_RATE];
    const int n = 30 * AUDIO_SAMPLE_RATE;
    const uint8_t sounds[] = {SOUND_WAVES, SOUND_RAIN, SOUND_STORM, SOUND_HANDPAN, SOUND_WIND};
    for(uint8_t sound : sounds) {
        SynthState st;
        synthInit(st, sound, 12345);
        for(int i = 0; i < n; i += 240)
            synthRender(st, buf + i, 240);
        double sum = 0, secMin = 1e9, secMax = 0;
        int clipped = 0;
        for(int sec = 0; sec < 30; sec++) {
            double q = 0;
            for(int i = sec * AUDIO_SAMPLE_RATE; i < (sec + 1) * AUDIO_SAMPLE_RATE; i++) {
                q += (double)buf[i] * buf[i];
                if(std::abs(buf[i]) >= 32767)
                    clipped++;
            }
            sum += q;
            q = std::sqrt(q / AUDIO_SAMPLE_RATE);
            secMin = q < secMin ? q : secMin;
            secMax = q > secMax ? q : secMax;
        }
        const double rms = std::sqrt(sum / n);
        CHECK(clipped < n / 1000);
        CHECK(rms > 500 && rms < 12000);
        if(sound == SOUND_WAVES) {
            CHECK(secMax > 1.5 * secMin);
            CHECK(secMin > secMax / 4);
        }
    }
}

// Rauschklänge: gleicher Startwert → gleiche Ausgabe, anderer Startwert → andere
static void synth_noise_same_seed() {
    static int16_t a[AUDIO_SAMPLE_RATE], b[AUDIO_SAMPLE_RATE], c[AUDIO_SAMPLE_RATE];
    const uint8_t sounds[] = {SOUND_WAVES, SOUND_RAIN, SOUND_STORM, SOUND_HANDPAN, SOUND_WIND};
    for(uint8_t sound : sounds) {
        SynthState s1, s2, s3;
        synthInit(s1, sound, 7);
        synthInit(s2, sound, 7);
        synthInit(s3, sound, 8);
        synthRender(s1, a, AUDIO_SAMPLE_RATE);
        for(int i = 0; i < AUDIO_SAMPLE_RATE; i += 240)
            synthRender(s2, b + i, 240);
        synthRender(s3, c, AUDIO_SAMPLE_RATE);
        CHECK(std::memcmp(a, b, sizeof(a)) == 0);
        CHECK(std::memcmp(a, c, sizeof(a)) != 0);
    }
}

// Gewitter: gemessen über 250 Hz (was ein kleiner Lautsprecher wiedergibt). Erster Donner in den ersten 8 s (beim
// Probehören zu hören), dort mindestens 1,6 × der Regen allein; in 2 min mindestens zwei Donner, aber nicht dauernd.
static void synth_storm_thunder() {
    static int16_t buf[AUDIO_SAMPLE_RATE];
    SynthState s;
    synthInit(s, SOUND_STORM, 99);
    const double a = 1 - std::exp(-2 * M_PI * 250.0 / AUDIO_SAMPLE_RATE); // Hochpass 250 Hz (erster Ordnung)
    double lp = 0, rms[120];
    for(int sec = 0; sec < 120; sec++) {
        for(int i = 0; i < AUDIO_SAMPLE_RATE; i += 240)
            synthRender(s, buf + i, 240);
        double q = 0;
        for(int16_t v : buf) {
            lp += a * (v - lp);
            q += (v - lp) * (v - lp);
        }
        rms[sec] = std::sqrt(q / AUDIO_SAMPLE_RATE);
    }
    double base = 1e9, first = 0;
    for(double r : rms)
        base = r < base ? r : base; // Regen allein
    for(int sec = 0; sec < 8; sec++)
        first = rms[sec] > first ? rms[sec] : first;
    int loud = 0, starts = 0;
    for(int sec = 0; sec < 120; sec++) {
        const bool l = rms[sec] > 1.3 * base;
        loud += l;
        starts += l && (sec == 0 || rms[sec - 1] <= 1.3 * base);
    }
    CHECK(first > 1.6 * base);
    CHECK(starts >= 2);
    CHECK(loud < 60);
}

// 30 s Wellen (aufwendigster Klang) rechnet der PC in unter 50 ms
static void synth_waves_fast() {
    static int16_t buf[240];
    SynthState s;
    synthInit(s, SOUND_WAVES, 3);
    const auto t0 = std::chrono::steady_clock::now();
    for(int i = 0; i < 30 * AUDIO_SAMPLE_RATE; i += 240)
        synthRender(s, buf, 240);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 50);
}

// Aus und unbekannte Klänge: Stille
static void synth_off_and_unknown_silent() {
    int16_t buf[240];
    SynthState s;
    const uint8_t sounds[] = {SOUND_OFF, SOUND_COUNT, 14}; // SOUND_COUNT = erste nicht vergebene Nummer (15 = Probeton)
    for(uint8_t sound : sounds) {
        std::memset(buf, 0x55, sizeof(buf));
        synthInit(s, sound, 1);
        synthRender(s, buf, 240);
        bool silent = true;
        for(int16_t v : buf)
            silent = silent && v == 0;
        CHECK(silent);
    }
}

// --- Lautstärke (audio_gain) ---

// Stufen steigen streng an, Stufe 7 = volle Verstärkung, über 7 wird begrenzt
static void gain_volume_table() {
    for(uint8_t v = 1; v < 8; v++)
        CHECK(volumeQ15(v) > volumeQ15(v - 1));
    CHECK_EQ(volumeQ15(7), GAIN_FULL_Q15);
    CHECK_EQ(volumeQ15(9), GAIN_FULL_Q15);
}

// Grenze: 1 W an 8 Ω ≈ 0,79 (±1 %), 3 W an 4 Ω = voll, 4 Ω immer strenger als 8 Ω
static void gain_speaker_limit() {
    const double l = speakerLimitQ15(false, 3) / 32767.0;
    CHECK(l > 0.79 * 0.99 && l < 0.7906 * 1.01);
    CHECK_EQ(speakerLimitQ15(true, 7), GAIN_FULL_Q15);
    for(uint8_t p = 0; p < 8; p++)
        CHECK(speakerLimitQ15(true, p) <= speakerLimitQ15(false, p));
    CHECK_EQ(levelQ15(7, true, 7), GAIN_FULL_Q15);
}

// Kurve: Anfang, Mitte (Position 2 = 3/9 der Dauer), Ende stimmen; dazwischen in dB; Stufe 0 = genau still;
// nach Ende = Ende; Mitte an der ersten bzw. letzten Position
static void gain_volume_curve() {
    LevelCurve c;
    c.start = 3;
    c.mid = 7;
    c.end = 0;
    c.midPos = 2; // 3/9 → bei 30 000 von 90 000 ms
    const int32_t s = curveGainQ15(c, 0, 90000);
    CHECK(s > 440 && s < 450); // Stufe 3 = −37,3 dB ≈ 445
    CHECK_EQ(curveGainQ15(c, 30000, 90000), GAIN_FULL_Q15);
    CHECK_EQ(curveGainQ15(c, 90000, 90000), 0);
    CHECK_EQ(curveGainQ15(c, 200000, 90000), 0);
    CHECK_EQ(curveStepGainQ15(0), 0);
    CHECK_EQ(curveStepGainQ15(7), GAIN_FULL_Q15);
    CHECK_EQ(curveStepGainQ15(3), curveGainQ15(c, 0, 90000)); // Stufe 3 = Anfang dieser Kurve
    // halber Weg Anfang → Mitte: −18,7 dB (Mitte in dB, nicht linear)
    const int32_t h = curveGainQ15(c, 15000, 90000);
    CHECK(h > 3700 && h < 3900);
    // kurz vor dem Ende sehr leise, aber nicht still
    const int32_t e = curveGainQ15(c, 89000, 90000);
    CHECK(e > 0 && e < 20);
    // Mitte an Position 0 (1/9) bzw. 7 (8/9)
    c.midPos = 0;
    CHECK_EQ(curveGainQ15(c, 1000, 9000), GAIN_FULL_Q15);
    c.midPos = 7;
    CHECK_EQ(curveGainQ15(c, 8000, 9000), GAIN_FULL_Q15);
    CHECK_EQ(curveGainQ15(c, 9000, 9000), 0);
}

// Helligkeit nach Kurve: Punkte exakt, dazwischen linear in 1/256-Stufen, nach dem Ende das Ende, Obergrenze cap
static void light_curve_levels() {
    const uint16_t S = LEVEL_FINE_ONE;
    LevelCurve c;
    c.start = 1;
    c.mid = 7;
    c.end = 3;
    c.midPos = 5; // 6/9 → bei 60 000 von 90 000 ms
    CHECK_EQ(curveFineAt(c, 0, 90000), 1 * S);
    CHECK_EQ(curveFineAt(c, 30000, 90000), 4 * S);  // halber Weg 1 → 7
    CHECK_EQ(curveFineAt(c, 10000, 90000), 2 * S);     // ein Sechstel des Wegs 1 → 7: Stufe 2
    CHECK_EQ(curveFineAt(c, 5000, 90000), S + S / 2);  // dazwischen fein: Stufe 1,5
    CHECK_EQ(curveFineAt(c, 2500, 90000), S + S / 4);  // Stufe 1,25
    CHECK_EQ(curveFineAt(c, 60000, 90000), 7 * S);
    CHECK_EQ(curveFineAt(c, 75000, 90000), 5 * S);  // halber Weg 7 → 3
    CHECK_EQ(curveFineAt(c, 90000, 90000), 3 * S);
    CHECK_EQ(curveFineAt(c, 500000, 90000), 3 * S);
    CHECK_EQ(curveFineAt(c, 1000, 0), 3 * S);       // ohne Dauer: Ende
    // Gute Nacht: nie heller als beim Start eingestellt
    CHECK_EQ(curveFineAt(c, 60000, 90000, 2), 2 * S);
    CHECK_EQ(curveFineAt(c, 0, 90000, 2), 1 * S);
    // bis aus
    c.end = 0;
    CHECK_EQ(curveFineAt(c, 90000, 90000), 0);
}

// PWM aus feiner Stufe: ganze Stufen wie die alte Tabelle, dazwischen nie fallend und ohne großen Sprung
static void light_fine_pwm() {
    const uint8_t table[8] = {0, 20, 31, 47, 71, 108, 166, 255};
    for(uint8_t l = 0; l < 8; l++)
        CHECK_EQ(levelFineToPwm(l * LEVEL_FINE_ONE), table[l]);
    CHECK_EQ(levelFineToPwm(LEVEL_FINE_MAX + 100), 255);
    CHECK_EQ(levelFineToPwm(LEVEL_FINE_ONE / 2), 10); // aus → Stufe 1 linear
    uint8_t prev = 0;
    int maxStep = 0;
    for(uint16_t f = 0; f <= LEVEL_FINE_MAX; f++) {
        const uint8_t p = levelFineToPwm(f);
        CHECK(p >= prev);
        maxStep = p - prev > maxStep ? p - prev : maxStep;
        prev = p;
    }
    CHECK(maxStep <= 2); // je 1/256 Stufe höchstens 2 PWM-Schritte (oben, wo 1 Schritt < 1 % ist)
}

// Ansagen: Stufe 4 = gleich, je Stufe 3 dB nach oben oder unten, höchstens 1,0
static void gain_voice_boost() {
    CHECK_EQ(voiceGainQ15(1000, VOICE_BOOST_ZERO), 1000);
    const int32_t b6 = voiceGainQ15(1000, 6); // +6 dB ≈ ×1,995
    CHECK(b6 > 1980 && b6 < 2010);
    const int32_t b0 = voiceGainQ15(1000, 0); // −12 dB ≈ ×0,251
    CHECK(b0 > 245 && b0 < 256);
    CHECK_EQ(voiceGainQ15(20000, 8), GAIN_FULL_Q15);
    CHECK_EQ(voiceGainQ15(0, 8), 0);
    CHECK_EQ(limitQ15(GAIN_FULL_Q15, true, 7), GAIN_FULL_Q15);
}

// Blende erreicht genau nach total Proben das Ziel, nicht früher; total 0 = sofort am Ziel
static void gain_fade_reaches_target() {
    Fade f;
    fadeStart(f, 0, GAIN_FULL_Q15, 7200);
    int32_t prev = fadeValue(f);
    CHECK_EQ(prev, 0);
    for(int i = 0; i < 29; i++) {
        const int32_t v = fadeNext(f, 240);
        CHECK(v > prev);
        CHECK(!fadeDone(f));
        prev = v;
    }
    CHECK_EQ(fadeNext(f, 240), GAIN_FULL_Q15);
    CHECK(fadeDone(f));
    CHECK_EQ(fadeNext(f, 240), GAIN_FULL_Q15); // bleibt am Ziel
    fadeStart(f, 1000, 0, 0);
    CHECK(fadeDone(f));
    CHECK_EQ(fadeValue(f), 0);
}

// dB-Tabelle: steigt streng an, endet genau bei voll, beginnt bei −45 dB (≈ 184)
static void gain_db_table() {
    for(int i = 1; i < DB_STEPS; i++)
        CHECK(dbStepQ15(i) > dbStepQ15(i - 1));
    CHECK_EQ(dbStepQ15(DB_STEPS - 1), GAIN_FULL_Q15);
    CHECK_EQ(dbStepQ15(0), 184);
}

// Lange Blende in dB: von Stille bis voll steigt sie stetig, erreicht genau am Ende voll; in der Mitte ≈ −23 dB
// (linear wäre es dort schon −6 dB); abwärts von voll bis Stille endet sie genau bei 0
static void gain_db_fade() {
    Fade f;
    const uint32_t total = 24000 * 60; // 1 min
    fadeStartDb(f, 0, GAIN_FULL_Q15, total);
    CHECK_EQ(fadeValue(f), 0);
    int32_t prev = 0;
    for(uint32_t t = 0; t < total; t += 2400) {
        const int32_t v = fadeNext(f, 2400);
        CHECK(v >= prev);
        prev = v;
    }
    CHECK_EQ(fadeValue(f), GAIN_FULL_Q15);
    fadeStartDb(f, 0, GAIN_FULL_Q15, total);
    const int32_t mid = fadeNext(f, total / 2);
    CHECK(mid > 1500 && mid < 3500); // ≈ −22,75 dB → 2400
    fadeStartDb(f, GAIN_FULL_Q15, 0, total);
    fadeNext(f, total - 1);
    CHECK(fadeValue(f) < 200);
    fadeNext(f, 1);
    CHECK_EQ(fadeValue(f), 0);
    // Start mitten aus einem Wert: kein Sprung
    fadeStartDb(f, 5000, 0, total);
    const int32_t first = fadeNext(f, 1);
    CHECK(first <= 5000 && first > 4900);
}

// --- Ansage-Paket (speech_pack) ---

// Ein Eintrag zum Bauen: Kennung, Teile (je Teil eine Liste von Paketlängen; Inhalt beliebig)
struct TestClip {
    std::string id;
    std::vector<std::vector<int>> parts;
};

static void put16(std::vector<uint8_t>& v, size_t at, uint32_t x) {
    v[at] = x & 0xFF;
    v[at + 1] = (x >> 8) & 0xFF;
}
static void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) {
    for(int i = 0; i < 4; i++)
        v[at + i] = (x >> (8 * i)) & 0xFF;
}

// Baut ein Paket wie speechPack.js (Clips müssen schon nach Kennung sortiert sein)
static std::vector<uint8_t> buildPack(const std::vector<TestClip>& clips) {
    std::vector<uint8_t> v(SPEECH_HEADER_SIZE + clips.size() * SPEECH_ENTRY_SIZE, 0);
    for(size_t i = 0; i < clips.size(); i++) {
        const TestClip& c = clips[i];
        const size_t start = v.size();
        const size_t n = c.parts.size();
        if(n > 1)
            v.resize(v.size() + 4 * n, 0);
        for(size_t p = 0; p < n; p++) {
            if(n > 1)
                put32(v, start + 4 * p, (uint32_t)(v.size() - start));
            for(int len : c.parts[p]) {
                v.push_back(len & 0xFF);
                v.push_back(len >> 8);
                for(int k = 0; k < len; k++)
                    v.push_back((uint8_t)(k * 7 + p));
            }
            v.push_back(0);
            v.push_back(0);
        }
        const size_t e = SPEECH_HEADER_SIZE + i * SPEECH_ENTRY_SIZE;
        for(size_t k = 0; k < c.id.size(); k++)
            v[e + k] = c.id[k];
        put32(v, e + 16, (uint32_t)start);
        put32(v, e + 20, (uint32_t)(v.size() - start));
        put32(v, e + 24, 1000);
        put16(v, e + 28, 4096);
        put16(v, e + 30, (uint32_t)n);
    }
    memcpy(v.data(), "LLA1", 4);
    put16(v, 4, (uint32_t)clips.size());
    put32(v, 8, (uint32_t)v.size());
    put32(v, 12, speechCrc32(0, v.data() + SPEECH_HEADER_SIZE, v.size() - SPEECH_HEADER_SIZE));
    return v;
}

// CRC neu berechnen (nach absichtlichen Änderungen hinter dem Kopf)
static void fixCrc(std::vector<uint8_t>& v) {
    put32(v, 12, speechCrc32(0, v.data() + SPEECH_HEADER_SIZE, v.size() - SPEECH_HEADER_SIZE));
}

// Lese-Funktion über einen Puffer (wie esp_partition_read)
static bool readVec(void* ctx, uint32_t off, void* buf, size_t len) {
    const std::vector<uint8_t>* v = (const std::vector<uint8_t>*)ctx;
    if(off > v->size() || len > v->size() - off)
        return false;
    memcpy(buf, v->data() + off, len);
    return true;
}

// Gültiges Paket: zwei Varianten „aufstehen“, eine „nacht“, eine 91-teilige Uhrzeit-Stimme
static std::vector<uint8_t> goodPack() {
    std::vector<std::vector<int>> time;
    for(int p = 0; p < SPEECH_TIME_PARTS; p++)
        time.push_back({20 + p % 5, 30});
    return buildPack({{"aufstehen", {{40, 50, 60}}}, {"aufstehen", {{33}}}, {"nacht", {{70, 70}}}, {"uhrzeit", time}});
}

static void speech_crc_known_value() {
    CHECK_EQ(speechCrc32(0, "123456789", 9), 0xCBF43926u); // Prüfwert von CRC-32
    uint32_t c = speechCrc32(0, "1234", 4);
    CHECK_EQ(speechCrc32(c, "56789", 5), 0xCBF43926u);     // stückweise gleich
}

static void speech_ids_and_parts() {
    CHECK_EQ(speechIdParts("aufstehen"), 1);
    CHECK_EQ(speechIdParts("morgen"), 0); // entfernt
    CHECK_EQ(speechIdParts("uhrzeit"), SPEECH_TIME_PARTS);
    CHECK_EQ(speechIdParts("gibtsnicht"), 0);
    char b[8];
    CHECK(speechPartName(0, b, sizeof(b)) && std::string(b) == "es_ist");
    CHECK(speechPartName(SPEECH_PART_HOUR(7), b, sizeof(b)) && std::string(b) == "h07");
    CHECK(speechPartName(SPEECH_PART_MINUTE(30), b, sizeof(b)) && std::string(b) == "m30");
    CHECK(speechPartName(SPEECH_PART_WEEKDAY(7), b, sizeof(b)) && std::string(b) == "wd7");
    CHECK_EQ(SPEECH_PART_WEEKDAY(7), SPEECH_TIME_PARTS - 1);
    CHECK(!speechPartName(SPEECH_TIME_PARTS, b, sizeof(b)));
}

static void speech_valid_pack() {
    std::vector<uint8_t> v = goodPack();
    SpeechHeader h;
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_OK);
    CHECK_EQ(h.count, 4);
    uint16_t first = 99;
    CHECK_EQ(speechFindVariants(readVec, &v, h, "aufstehen", first), 2);
    CHECK_EQ(first, 0);
    CHECK_EQ(speechFindVariants(readVec, &v, h, "nacht", first), 1);
    CHECK_EQ(first, 2);
    CHECK_EQ(speechFindVariants(readVec, &v, h, "aufstehen2", first), 0);
    // Uhrzeit: Teil „m30“ liegt im Eintrag und beginnt mit seiner ersten Paketlänge
    SpeechEntry e;
    CHECK(speechReadEntry(readVec, &v, 3, e));
    CHECK_EQ(e.parts, SPEECH_TIME_PARTS);
    uint32_t off, len;
    CHECK(speechPartRange(readVec, &v, e, SPEECH_PART_MINUTE(30), off, len));
    CHECK(off > e.offset && off + len <= e.offset + e.length);
    CHECK_EQ((int)(v[off] | (v[off + 1] << 8)), 20 + SPEECH_PART_MINUTE(30) % 5);
    CHECK_EQ((int)len, 2 + 20 + SPEECH_PART_MINUTE(30) % 5 + 2 + 30 + 2);
}

static void speech_rejects_broken_packs() {
    SpeechHeader h;
    std::vector<uint8_t> v = goodPack();
    v[0] = 'X';
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_MAGIC);
    v = goodPack();
    std::vector<uint8_t> empty(64, 0xFF);
    CHECK_EQ(speechValidate(readVec, &empty, 262144, h), SPEECH_EMPTY);
    v[v.size() - 10] ^= 1; // Daten verändert
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_CRC);
    v = goodPack();
    CHECK_EQ(speechValidate(readVec, &v, (uint32_t)v.size() - 1, h), SPEECH_BAD_SIZE); // größer als die Partition
    v = goodPack();
    v.resize(v.size() - 5); // abgeschnitten (Gesamtgröße im Kopf stimmt nicht mehr)
    CHECK(speechValidate(readVec, &v, 262144, h) != SPEECH_OK);
    v = goodPack();
    put32(v, SPEECH_HEADER_SIZE + 20, 999999); // Länge des ersten Eintrags außerhalb
    fixCrc(v);
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_ENTRY);
    v = goodPack();
    put16(v, SPEECH_HEADER_SIZE + 2 * SPEECH_ENTRY_SIZE + 30, 2); // „nacht“ mit 2 Teilen
    fixCrc(v);
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_ENTRY);
    v = goodPack();
    // entfernte (unbekannte) Kennung, z. B. „morgen“ aus älteren Paketen: Paket bleibt gültig
    v = buildPack({{"morgen", {{10}}}, {"nacht", {{10}}}});
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_OK);
    // ungültige Zeichen in der Kennung
    v = goodPack();
    memcpy(v.data() + SPEECH_HEADER_SIZE, "Auf!\0", 5);
    fixCrc(v);
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_ENTRY);
    // Paketfolge ohne Ende: letzte Länge 0 durch eine Länge über das Eintragsende ersetzt
    v = buildPack({{"nacht", {{10}}}});
    put16(v, v.size() - 2, 500);
    fixCrc(v);
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_DATA);
    // nicht sortiert
    v = buildPack({{"nacht", {{10}}}, {"aufstehen", {{10}}}});
    CHECK_EQ(speechValidate(readVec, &v, 262144, h), SPEECH_BAD_ENTRY);
}

// --- Ansagen je Ereignis (speech_plan) ---

// Bausteine als Text „id:teil id:teil …“ (zum Vergleichen)
static std::string planText(SpeechEvent ev, SpeechTime t) {
    SpeechPart p[SPEECH_PLAN_MAX];
    const uint8_t n = speechPlanFor(ev, t, p, SPEECH_PLAN_MAX);
    std::string s;
    for(uint8_t i = 0; i < n; i++) {
        char b[32];
        std::snprintf(b, sizeof(b), "%s%s:%u", i ? " " : "", p[i].id, (unsigned)p[i].part);
        s += b;
    }
    return s;
}

static void speech_plan_events() {
    // 7:00: volle Stunde ohne Minute
    CHECK(planText(SPEECH_EVENT_TIME, {true, 7, 0, 1}) == "uhrzeit:0 uhrzeit:8");
    CHECK(planText(SPEECH_EVENT_ALARM_GETUP, {true, 0, 5, 3}) == "aufstehen:0 uhrzeit:0 uhrzeit:1 uhrzeit:29");
    CHECK(planText(SPEECH_EVENT_ALARM_GETUP2, {true, 0, 5, 3}) == "aufstehen2:0 uhrzeit:0 uhrzeit:1 uhrzeit:29");
    CHECK(planText(SPEECH_EVENT_ALARM_GETUP3, {false, 0, 0, 0}) == "aufstehen3:0");
    CHECK(planText(SPEECH_EVENT_TIME, {true, 23, 59, 3}) == "uhrzeit:0 uhrzeit:24 uhrzeit:83");
    CHECK(planText(SPEECH_EVENT_GOOD_NIGHT, {true, 22, 0, 2}) == "nacht:0");
    // Uhrzeit unbekannt: nichts
    CHECK(planText(SPEECH_EVENT_TIME, {false, 0, 0, 0}) == "");
    CHECK_EQ(speechWeekdayFromTm(0), 7); // Sonntag
    CHECK_EQ(speechWeekdayFromTm(1), 1);
    SpeechPart p[2];
    CHECK_EQ(speechPlanFor(SPEECH_EVENT_TIME, {true, 8, 30, 7}, p, 2), 2); // Platz begrenzt
}

// Aufsteh-Stufen: Stufe n ab pct[n−1] % der Weckdauer (Standard 25 / 50 / 75)
static void speech_getup_levels() {
    const uint32_t M = 60000;
    const uint32_t T = 40 * M; // Weckdauer 40 min: Marker genau bei 10 / 20 / 30 min
    const uint8_t def[3] = {25, 50, 75};
    CHECK_EQ(speechGetupLevel(0, T, def), 0);
    CHECK_EQ(speechGetupLevel(10 * M - 1, T, def), 0);
    CHECK_EQ(speechGetupLevel(10 * M, T, def), 1);
    CHECK_EQ(speechGetupLevel(20 * M, T, def), 2);
    CHECK_EQ(speechGetupLevel(30 * M - 1, T, def), 2);
    CHECK_EQ(speechGetupLevel(30 * M, T, def), 3);
    // Ränder: 0 % gleich zu Beginn, 100 % SPEECH_GETUP_END_MS vor dem Ende
    const uint8_t edges[3] = {0, 50, 100};
    CHECK_EQ(speechGetupLevel(0, T, edges), 1);
    CHECK_EQ(speechGetupLevel(T - SPEECH_GETUP_END_MS - 1, T, edges), 2);
    CHECK_EQ(speechGetupLevel(T - SPEECH_GETUP_END_MS, T, edges), 3);
    // Testlauf 1 min: 25 % genau nach 15 s (vorher wegen der verkürzten Spanne schon nach 13,75 s)
    CHECK_EQ(speechGetupLevel(14999, M, def), 0);
    CHECK_EQ(speechGetupLevel(15000, M, def), 1);
    CHECK_EQ(speechGetupLevel(45000, M, def), 3);
    const uint8_t late[3] = {50, 95, 100}; // 95 % von 1 min = 57 s liegt nach 55 s: vorgezogen wie 100 %
    CHECK_EQ(speechGetupLevel(M - SPEECH_GETUP_END_MS, M, late), 3);
    CHECK_EQ(speechGetupLevel(0xFFFFFFFFu, 1440 * M, def), 3); // kein Überlauf bei langen Weckern
    CHECK_EQ(speechGetupLevel(5 * M, 0, def), 0);               // ohne Dauer: keine
    const uint8_t same[3] = {60, 60, 90}; // zwei Stufen am selben Zeitpunkt: die höhere zählt
    const uint32_t T100 = 100 * M;
    CHECK_EQ(speechGetupLevel(60 * M, T100, same), 2);
    CHECK_EQ(speechGetupLevel(59 * M, T100, same), 0);
    CHECK_EQ(speechGetupEvent(2), SPEECH_EVENT_ALARM_GETUP2);
    CHECK(std::string(speechGetupId(3)) == "aufstehen3");
    CHECK(std::string(speechGetupId(1)) == "aufstehen");
}

// --- Abtastrate verdoppeln (audio_upsample) ---

// Sinus mit 24 kHz in Blöcken zu 240 Proben verdoppeln und mit dem exakten 48-kHz-Sinus vergleichen (8 Proben
// Verzögerung): Fehler (Durchlass-Abweichung + Spiegelung) für Töne bis 8 kHz mindestens 60 dB unter dem Signal
static void upsample_sine_accuracy() {
    for(double f : {100.0, 1000.0, 4000.0, 8000.0}) {
        Upsampler u = {};
        const int N = 24000;
        std::vector<int32_t> in(N), out(2 * N);
        for(int i = 0; i < N; i++)
            in[i] = (int32_t)(std::sin(2 * M_PI * f * i / 24000.0) * (1 << 29));
        for(int i = 0; i < N; i += 240)
            upsample2(u, in.data() + i, 240, out.data() + 2 * i);
        double sig = 0, err = 0;
        for(int j = 2000; j < 2 * N; j++) {
            const double ideal = std::sin(2 * M_PI * f * (j - 16) / 48000.0) * (1 << 29);
            sig += ideal * ideal;
            err += (out[j] - ideal) * (out[j] - ideal);
        }
        const double db = 10 * std::log10(err / sig);
        std::printf("  Hochrechnen %5.0f Hz: Fehler %.1f dB\n", f, db);
        CHECK(db < -60);
    }
    // Vollaussteuerung läuft nicht über (Begrenzung auf ±2^30)
    Upsampler u = {};
    int32_t in[240], out[480];
    for(int i = 0; i < 240; i++)
        in[i] = (i / 3) % 2 ? (1 << 30) : -(1 << 30); // harte Rechteck-Sprünge
    upsample2(u, in, 240, out);
    bool ok = true;
    for(int32_t v : out)
        ok = ok && v <= (1 << 30) && v >= -(1 << 30);
    CHECK(ok);
}

// Angeschlagene Instrumente: hörbar, nie übersteuert, gleicher Startwert → gleiche Ausgabe; Windspiel ruhig
// (höchstens ≈ 25 Anschläge je Minute, nie schneller als alle 0,8 s)
static void synth_modal_instruments() {
    static int16_t a[120 * AUDIO_SAMPLE_RATE], b[120 * AUDIO_SAMPLE_RATE];
    for(uint8_t sound : {SOUND_BOWL, SOUND_KALIMBA, SOUND_CHIMES}) {
        SynthState s1, s2;
        synthInit(s1, sound, 5);
        synthInit(s2, sound, 5);
        for(int i = 0; i < 120 * AUDIO_SAMPLE_RATE; i += 240) {
            synthRender(s1, a + i, 240);
            synthRender(s2, b + i, 240);
        }
        int32_t peak = 0;
        bool same = true;
        for(int i = 0; i < 120 * AUDIO_SAMPLE_RATE; i++) {
            const int32_t v = a[i] < 0 ? -a[i] : a[i];
            peak = v > peak ? v : peak;
            same = same && a[i] == b[i];
        }
        CHECK(peak > 8000);  // hörbar
        CHECK(peak < 30000); // Reserve, nie am Anschlag
        CHECK(same);
    }
    SynthState st;
    synthInit(st, SOUND_CHIMES, 3);
    int16_t one[1];
    long strikes = 0, last = -1000000, minGap = 1L << 30;
    uint16_t prev[SYNTH_MODE_VOICES] = {};
    for(long i = 0; i < 300L * AUDIO_SAMPLE_RATE; i++) {
        synthRender(st, one, 1);
        for(int k = 0; k < SYNTH_MODE_VOICES; k++) {
            if(st.modal.v[k].attack < prev[k]) {
                strikes++;
                minGap = i - last < minGap ? i - last : minGap;
                last = i;
            }
            prev[k] = st.modal.v[k].attack;
        }
    }
    CHECK(strikes > 20 && strikes < 125); // 5 min: ≈ 4–25 je Minute
    CHECK(minGap >= AUDIO_SAMPLE_RATE * 8 / 10);
}

int main() {
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1); // wie TIMEZONE in wifi_controller.cpp
    tzset();

    RUN(alarm_later_today);
    RUN(alarm_passed_today_next_week);
    RUN(alarm_inactive_and_empty_ignored);
    RUN(alarm_earliest_wins_and_usec);
    RUN(alarm_across_dst_spring);
    RUN(alarm_once_future_and_past);
    RUN(alarm_reached_window);
    RUN(alarm_reached_in_skipped_dst_hour);
    RUN(date_days_and_leap_years);
    RUN(sanitize_keeps_valid_config);
    RUN(sanitize_repairs_sets_and_indices);
    RUN(sanitize_keeps_valid_sound);
    RUN(sanitize_clears_broken_alarms);
    RUN(sleep_no_events_full_interval);
    RUN(sleep_alarm_running_or_imminent);
    RUN(sleep_wakes_before_alarm_with_drift);
    RUN(sleep_short_window_stays_awake);
    RUN(sleep_alarm_just_beyond_lead_not_ignored);
    RUN(sleep_celebration_far_away_no_overflow);
    RUN(tsf_entry_is_compact);
    RUN(tsf_ref_rounding_keeps_exact_time);
    RUN(tsf_estimate_without_and_with_drift);
    RUN(tsf_kf_stable_converges);
    RUN(tsf_drift_implausible);
    RUN(tsf_kf_rejects_glitch);
    RUN(tsf_kf_glitch_at_start_heals);
    RUN(tsf_kf_phase_jump_keeps_drift);
    RUN(tsf_kf_detects_drift_change);
    RUN(tsf_kf_restart_keeps_drift);
    RUN(tsf_kf_rebase);
    RUN(tsf_same_router_by_counter);
    RUN(tsf_remove_stored_duplicates);
    RUN(tsf_beacon_channel_from_ds_element);
    RUN(tsf_fallback_channel_order);
    RUN(tsf_counter_mismatch_picks_same_clock);
    RUN(ring_gap_is_counter_minutes);
    RUN(ring_overflow_keeps_newest);
    RUN(ring_time_jump_for_long_gap);
    RUN(ring_age_over_several_entries);
    RUN(ring_counter_reset_gives_unknown);
    RUN(ring_valid_rejects_broken);
    RUN(auth_const_time_equals);
    RUN(auth_lock_after_fails_and_release);
    RUN(auth_lock_survives_millis_overflow);
    RUN(auth_hex);
    RUN(synth_chime_range_and_level);
    RUN(synth_same_seed_same_output);
    RUN(synth_off_and_unknown_silent);
    RUN(upsample_sine_accuracy);
    RUN(synth_modal_instruments);
    RUN(synth_noise_levels);
    RUN(synth_noise_same_seed);
    RUN(synth_storm_thunder);
    RUN(synth_waves_fast);
    RUN(gain_volume_table);
    RUN(gain_volume_curve);
    RUN(gain_voice_boost);
    RUN(light_curve_levels);
    RUN(light_fine_pwm);
    RUN(gain_speaker_limit);
    RUN(gain_fade_reaches_target);
    RUN(gain_db_table);
    RUN(gain_db_fade);
    RUN(speech_crc_known_value);
    RUN(speech_ids_and_parts);
    RUN(speech_valid_pack);
    RUN(speech_rejects_broken_packs);
    RUN(speech_plan_events);
    RUN(speech_getup_levels);

    std::printf("\n%d Prüfungen, %d Fehler\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
