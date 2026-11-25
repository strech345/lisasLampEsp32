// Host-Tests der reinen Rechenlogik (lib/lamp_logic): nächste Weckzeit, Deep-Sleep-Dauer, TSF-Gang, Ereignis-Ringpuffer,
// Anmeldung im Heimnetz.
// Ausführen: ./test/native/run.sh (baut mit g++ und startet die Tests; Exit-Code 1 bei Fehlern).
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "alarm_calc.h"
#include "auth_logic.h"
#include "check.h"
#include "config_sanitize.h"
#include "date_utils.h"
#include "event_ring.h"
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

static const uint8_t TSF_BSSID[6] = {0x3a, 0x11, 0x22, 0x33, 0x44, 0x55};

static TsfEntry tsfEntry(uint64_t tsf, uint64_t unixUs) {
    TsfEntry e;
    tsfInitEntry(e, TSF_BSSID, tsf, unixUs, -60, 6, 0);
    return e;
}

static void tsf_entry_is_compact() {
    CHECK_EQ(sizeof(TsfEntry), 32u);
    TsfEntry e = tsfEntry(1, 2);
    CHECK_EQ(e.channel, 6);
    CHECK_EQ(tsfDriftPpb(e), TSF_DRIFT_UNKNOWN);
    tsfSetDriftPpb(e, -13684); // auf 10 ppb gerundet
    CHECK_EQ(tsfDriftPpb(e), -13680);
    tsfSetDriftPpb(e, 200000); // Grenze der Plausibilität passt noch hinein
    CHECK_EQ(tsfDriftPpb(e), 200000);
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
    tsfSetDriftPpb(e, 10000);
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
    CHECK_EQ(tsfDriftPpb(neu), 20000);
    CHECK_EQ(tsfHistPpb(neu, 0), 20000);
    CHECK_EQ(spanUs, span);
    uint64_t rt, ru; // neuer Messpunkt = der neue Bezug selbst
    CHECK(tsfRatePoint(neu, &rt, &ru));
    CHECK_EQ(rt, neu.tsf_us);
    CHECK_EQ(ru, tsfUnixUs(neu));
}

static void tsf_drift_too_short_keeps_old_point() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    TsfEntry old = tsfEntry(T0, U0);
    // nur 1 h (+ 0,5 ms), Zähler 20 ppm zu schnell
    const uint64_t s1 = 3600000501ULL; // ungerade µs: Rundung auf 2 µs
    TsfEntry neu = tsfEntry(T0 + s1 + s1 / 50000, U0 + s1);
    CHECK(!tsfUpdateDrift(old, neu, nullptr, nullptr));
    CHECK_EQ(tsfDriftPpb(neu), TSF_DRIFT_UNKNOWN);
    uint64_t rt, ru; // alter Messpunkt bleibt für eine längere Messung: Zähler exakt, Zeit auf 2 µs genau
    CHECK(tsfRatePoint(neu, &rt, &ru));
    CHECK_EQ(rt, T0);
    CHECK(ru >= U0 && ru - U0 < TSF_RATE_UNIT_US);
    // weitere 2 h später: gemessen über die ganzen 3 h ab dem alten Messpunkt
    const uint64_t s2 = 3ULL * 3600 * 1000000;
    TsfEntry later = tsfEntry(T0 + s2 + s2 / 50000, U0 + s2);
    int64_t measured = 0;
    CHECK(tsfUpdateDrift(neu, later, &measured, nullptr));
    CHECK(measured >= 19999 && measured <= 20001);
}

static void tsf_drift_implausible_or_restart_rejected() {
    const uint64_t T0 = 5000000000ULL, U0 = 1795000000ULL * 1000000ULL;
    const uint64_t span = 3ULL * 3600 * 1000000;
    TsfEntry old = tsfEntry(T0, U0);
    TsfEntry fast = tsfEntry(T0 + span + span / 1000, U0 + span); // 1000 ppm → unplausibel
    CHECK(!tsfUpdateDrift(old, fast, nullptr, nullptr));
    TsfEntry restarted = tsfEntry(1000, U0 + span); // Zähler kleiner → Router neu gestartet
    CHECK(!tsfUpdateDrift(old, restarted, nullptr, nullptr));
    TsfEntry rebased = old; // kein Messpunkt (nach Neu-Basieren) → keine Messung
    tsfClearRate(rebased);
    TsfEntry neu = tsfEntry(T0 + span + span / 50000, U0 + span);
    CHECK(!tsfUpdateDrift(rebased, neu, nullptr, nullptr));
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

static void tsf_check_error_uses_median() {
    // Ein Router mit springendem Zähler (16 s) bestimmt nicht das Ergebnis: Median der übrigen
    int32_t off[5] = {40000, -20000, 16000000, 30000, 25000};
    uint32_t span[5] = {24000, 24000, 24400, 18000, 24000};
    uint32_t err = 0, sp = 0;
    CHECK_EQ(tsfCheckError(off, span, 5, &err, &sp), 5); // 16 s liegt noch innerhalb von 30 s
    CHECK_EQ(err, 30u);
    CHECK_EQ(sp, 24000u);
    // Weit daneben (> 30 s vom Median) fällt ganz heraus
    int32_t off2[4] = {-50000, 31000000, -10000, -30000};
    uint32_t span2[4] = {3600, 3600, 3600, 3600};
    CHECK_EQ(tsfCheckError(off2, span2, 4, &err, &sp), 3);
    CHECK_EQ(err, 30u);
    // Zu wenige Router: kein Ergebnis
    int32_t off3[2] = {1000, 2000};
    uint32_t span3[2] = {10, 10};
    err = 7;
    CHECK_EQ(tsfCheckError(off3, span3, 2, &err, &sp), 2);
    CHECK_EQ(err, 7u);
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
    RUN(tsf_entry_is_compact);
    RUN(tsf_ref_rounding_keeps_exact_time);
    RUN(tsf_estimate_without_and_with_drift);
    RUN(tsf_drift_measured_after_two_hours);
    RUN(tsf_drift_too_short_keeps_old_point);
    RUN(tsf_drift_implausible_or_restart_rejected);
    RUN(tsf_same_router_by_counter);
    RUN(tsf_remove_stored_duplicates);
    RUN(tsf_beacon_channel_from_ds_element);
    RUN(tsf_fallback_channel_order);
    RUN(tsf_check_error_uses_median);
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

    std::printf("\n%d Prüfungen, %d Fehler\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
