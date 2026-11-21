// Host-Tests der reinen Rechenlogik (lib/lamp_logic): nächste Weckzeit, Deep-Sleep-Dauer, TSF-Gang.
// Ausführen: ./test/native/run.sh (baut mit g++ und startet die Tests; Exit-Code 1 bei Fehlern).
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "alarm_calc.h"
#include "check.h"
#include "config_sanitize.h"
#include "date_utils.h"
#include "sleep_calc.h"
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

// --- Plausibilisierung der Konfiguration ---

// Eine gültige Konfiguration (wie die Standardwerte der Firmware)
static FullConfig goodConfig() {
    FullConfig c;
    std::memset(&c, 0, sizeof(c));
    c.sets[0] = {1, 0, {255, 255, 255}};
    c.sets[1] = {2, 1, {255, 255, 255}};
    c.setCount = 2;
    c.activeSet = 1;
    c.brightnessMode = 5;
    c.alarms[0] = weekly(1, 7, 0);
    c.goodNightDuration = 30;
    c.alarmDuration = 30;
    c.animationSpeed = 200;
    return c;
}

static void sanitize_keeps_valid_config() {
    FullConfig c = goodConfig();
    FullConfig before = c;
    CHECK(!sanitizeFullConfig(c));
    CHECK(std::memcmp(&c, &before, sizeof(c)) == 0);
}

static void sanitize_repairs_sets_and_indices() {
    FullConfig c = goodConfig();
    c.setCount = 0;
    c.activeSet = 9;
    c.brightnessMode = 200;
    CHECK(sanitizeFullConfig(c));
    CHECK_EQ(c.setCount, 1);
    CHECK_EQ(c.sets[0].colorMode, 1);
    CHECK_EQ(c.activeSet, 0);
    CHECK_EQ(c.brightnessMode, 7);

    FullConfig d = goodConfig();
    d.setCount = 40;
    d.sets[1].colorMode = 9;
    d.sets[1].animationMode = 7;
    CHECK(sanitizeFullConfig(d));
    CHECK_EQ(d.setCount, MAX_LIGHT_SETS);
    CHECK_EQ(d.sets[1].colorMode, 1);
    CHECK_EQ(d.sets[1].animationMode, 0);
}

static void sanitize_clears_broken_alarms_and_durations() {
    FullConfig c = goodConfig();
    c.alarms[1] = weekly(9, 7, 0); // Tag 9
    c.alarms[2] = weekly(1, 25, 0); // Stunde 25
    c.alarms[3].once = true;        // 31.02.
    c.alarms[3].active = true;
    c.alarms[3].onceYear = 2026;
    c.alarms[3].onceMonth = 2;
    c.alarms[3].onceDay = 31;
    c.goodNightDuration = 0;
    c.alarmDuration = 5000;
    c.animationSpeed = 3;
    CHECK(sanitizeFullConfig(c));
    CHECK_EQ(c.alarms[0].day, 1); // gültiger bleibt
    CHECK(!c.alarms[1].active && c.alarms[1].day == 0);
    CHECK(!c.alarms[2].active && c.alarms[2].hour == 0);
    CHECK(!c.alarms[3].active && !c.alarms[3].once);
    CHECK_EQ(c.goodNightDuration, 30);
    CHECK_EQ(c.alarmDuration, 30);
    CHECK_EQ(c.animationSpeed, 200);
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

static TsfEntry tsfEntry(uint64_t tsf, uint64_t unixUs) {
    TsfEntry e;
    std::memset(&e, 0, sizeof(e));
    e.tsf_us = tsf;
    e.unix_us = unixUs;
    e.drift_ppb = TSF_DRIFT_UNKNOWN;
    for(int i = 0; i < TSF_DRIFT_HIST; i++)
        e.drift_hist[i] = TSF_DRIFT_UNKNOWN;
    e.rate_tsf_us = tsf;
    e.rate_unix_us = unixUs;
    return e;
}

static void tsf_estimate_without_and_with_drift() {
    const uint64_t T0 = 1000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    TsfEntry e = tsfEntry(T0, U0);
    // ohne Gang: Zählerdifferenz = Zeitdifferenz
    CHECK_EQ(tsfEstimateUnixUs(e, T0 + 3600000000ULL) - U0, 3600000000LL);
    // AP-Zähler 10 ppm zu schnell: nach 1 h Zähler 36 ms mehr → echte Zeit 36 ms weniger
    e.drift_ppb = 10000;
    CHECK_EQ(tsfEstimateUnixUs(e, T0 + 3600000000ULL) - U0, 3600000000LL - 36000);
}

static void tsf_drift_measured_after_two_hours() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    TsfEntry old = tsfEntry(T0, U0);
    // 3 h später, Zähler 20 ppm zu schnell
    const uint64_t span = 3ULL * 3600 * 1000000;
    TsfEntry neu = tsfEntry(T0 + span + span / 50000, U0 + span);
    int64_t measured = 0;
    uint64_t spanUs = 0;
    CHECK(tsfUpdateDrift(old, neu, &measured, &spanUs));
    CHECK_EQ(measured, 20000);
    CHECK_EQ(neu.drift_ppb, 20000);
    CHECK_EQ(neu.drift_hist[0], 20000);
    CHECK_EQ(spanUs, span);
}

static void tsf_drift_too_short_keeps_old_point() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    TsfEntry old = tsfEntry(T0, U0);
    TsfEntry neu = tsfEntry(T0 + 3600000000ULL, U0 + 3600000000ULL); // nur 1 h
    CHECK(!tsfUpdateDrift(old, neu, nullptr, nullptr));
    CHECK_EQ(neu.rate_unix_us, U0); // alter Messpunkt bleibt für eine längere Messung
    CHECK_EQ(neu.drift_ppb, TSF_DRIFT_UNKNOWN);
}

static void tsf_drift_implausible_or_restart_rejected() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    const uint64_t span = 3ULL * 3600 * 1000000;
    TsfEntry old = tsfEntry(T0, U0);
    TsfEntry fast = tsfEntry(T0 + span + span / 1000, U0 + span); // 1000 ppm → unplausibel
    CHECK(!tsfUpdateDrift(old, fast, nullptr, nullptr));
    TsfEntry restarted = tsfEntry(1000, U0 + span); // Zähler kleiner → AP neu gestartet
    CHECK(!tsfUpdateDrift(old, restarted, nullptr, nullptr));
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
    RUN(sanitize_clears_broken_alarms_and_durations);
    RUN(sleep_no_events_full_interval);
    RUN(sleep_alarm_running_or_imminent);
    RUN(sleep_wakes_before_alarm_with_drift);
    RUN(sleep_short_window_stays_awake);
    RUN(sleep_alarm_just_beyond_lead_not_ignored);
    RUN(sleep_celebration_far_away_no_overflow);
    RUN(tsf_estimate_without_and_with_drift);
    RUN(tsf_drift_measured_after_two_hours);
    RUN(tsf_drift_too_short_keeps_old_point);
    RUN(tsf_drift_implausible_or_restart_rejected);

    std::printf("\n%d Prüfungen, %d Fehler\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
