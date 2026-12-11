// Wecker-Modul — Implementierung
// Der Auslösetag (Jahr + Jahrestag) wird pro Wecker im RTC-Speicher gemerkt, damit ein Wecker pro Tag nur
// einmal feuert — auch über Deep Sleep, Neustart und Absturz hinweg (nicht über einen Stromausfall).
#include "alarm.h"
#include "level_curve.h" // curveFineAt
#include <string.h>
#include <time.h>
#include <esp_attr.h>
#include "debug_utils.h"
#include <sys/time.h>
#include "alarm_calc.h"
#include "rtc_persist.h"

// Hilfsstruct: aktuelle Uhrzeit und Wochentag
struct TimeInfo {
    int hour;
    int minute;
    int dayOfWeek; // 1–7 (Mo–So)
    int day;       // Tag des Jahres (0–365), zur Entdopplung genutzt
    int year;      // z. B. 2026
    int month;     // 1–12
    int mday;      // 1–31
};

TimeInfo getCurrentTimeInfo();

// Zeitfenster (Minuten), in dem ein verpasster Alarm noch nachträglich auslöst
#define ALARM_GRACE_MINUTES 10

// Prüft ob die Systemzeit plausibel ist (>= 2020-01-01)
static bool isSystemTimeValid() {
    return time(nullptr) >= 1577836800L;
}

static Alarm alarms[MAX_ALARMS];

// --- Alarmstatus ---

// Tag des letzten Auslösens pro Alarm als Jahr * 1000 + Jahrestag (tm_yday); -1 = noch nie.
// RTC_NOINIT: übersteht Deep Sleep (jedes Aufwachen ist ein Neustart), ESP.restart(), Watchdog und Panic.
// Sonst feuerte ein gestoppter Wecker nach einem Aufwachen im 10-min-Nachlauffenster erneut.
// Nach dem Einschalten ist der Speicher zufällig → rtc_persist erkennt das (Einschalten, andere Firmware) → alles auf -1.
struct AlarmRtcState {
    int32_t lastTriggeredDay[MAX_ALARMS];
};
RTC_NOINIT_ATTR static AlarmRtcState s_rtc;

// Stellt den RTC-Zustand bereit: sind die RTC-Daten ungültig, alle Auslösetage leeren — nur beim ersten Aufruf
static void ensureRtcState() {
    static bool checked = false;
    if(checked)
        return;
    checked = true;
    if(rtcDataValid())
        return;
    for(int i = 0; i < MAX_ALARMS; i++)
        s_rtc.lastTriggeredDay[i] = -1;
}

// Schlüssel für "heute": Jahr * 1000 + Jahrestag (eindeutig auch über den Jahreswechsel)
static int32_t dayKey(int year, int yday) {
    return (int32_t)year * 1000 + yday;
}

static int activeAlarmId = -1;               // -1 = kein aktiver Alarm, ALARM_TEST_ID = Testlauf
#define ALARM_TEST_ID MAX_ALARMS             // Testlauf-Wecker: kein Eintrag der Liste
static unsigned long alarm_start_millis = 0; // millis()-Wert beim Alarmstart

static long s_msToNextAlarm = -1; // -1 = kein Wecker, 0 = läuft gerade

// Ersetzt die Alarmliste und berechnet den nächsten Auslösezeitpunkt.
// Ein laufender Alarm und die "heute schon ausgelöst"-Tage bleiben erhalten; nur für geänderte
// Einträge (Tag/Stunde/Minute/aktiv) wird der Auslösetag zurückgesetzt, ein geänderter oder
// deaktivierter aktiver Alarm wird gestoppt. Der erste Aufruf nach dem Start (aus setup()) übernimmt
// die Liste nur: Die Auslösetage im RTC-Speicher gelten weiter.
void setAlarms(const Alarm newAlarms[MAX_ALARMS]) {
    static bool s_loaded = false; // false = erster Aufruf seit dem Start (alarms[] ist noch leer)
    ensureRtcState();
    if(!s_loaded) {
        s_loaded = true;
        memcpy(alarms, newAlarms, sizeof(alarms));
        calculateMillisToNextAlarm();
        return;
    }
    for(int i = 0; i < MAX_ALARMS; i++) {
        bool timeChanged = alarms[i].day != newAlarms[i].day || alarms[i].hour != newAlarms[i].hour
            || alarms[i].minute != newAlarms[i].minute || alarms[i].once != newAlarms[i].once
            || alarms[i].onceDay != newAlarms[i].onceDay || alarms[i].onceMonth != newAlarms[i].onceMonth
            || alarms[i].onceYear != newAlarms[i].onceYear;
        bool changed = timeChanged || alarms[i].active != newAlarms[i].active;
        if(changed) {
            s_rtc.lastTriggeredDay[i] = -1; // Eintrag geändert → darf heute wieder auslösen
        }
        // Aktiver Alarm wurde deaktiviert oder zeitlich geändert → stoppen
        if(i == activeAlarmId && (timeChanged || !newAlarms[i].active)) {
            stopActiveAlarm();
        }
    }
    memcpy(alarms, newAlarms, sizeof(alarms));
    calculateMillisToNextAlarm();
}

uint32_t alarmElapsedMs() {
    return activeAlarmId == -1 ? 0 : (uint32_t)(millis() - alarm_start_millis);
}

bool isAlarmActive() {
    return activeAlarmId != -1;
}

void startTestAlarm() {
    activeAlarmId = ALARM_TEST_ID;
    alarm_start_millis = millis();
    serialPrint("Test alarm started (1 min)");
}

bool isTestAlarm() {
    return activeAlarmId == ALARM_TEST_ID;
}

uint16_t alarmDurationMin(uint16_t configured) {
    return isTestAlarm() ? TEST_RUN_MINUTES : configured;
}

// Aktiviert einen Alarm per Index und merkt die Startzeit; -1 deaktiviert
void setActiveAlarm(int index) {
    if(index < -1 || index >= MAX_ALARMS || activeAlarmId == index) {
        return;
    }

    activeAlarmId = index;

    if(activeAlarmId != -1) {
        TimeInfo currentTimeInfo = getCurrentTimeInfo();
        // Merken an welchem Jahrestag der Alarm ausgelöst hat, damit er heute nicht doppelt feuert
        s_rtc.lastTriggeredDay[activeAlarmId] = dayKey(currentTimeInfo.year, currentTimeInfo.day);
        alarm_start_millis = millis();
    }
    serialPrintf("Active alarm set to: %d", activeAlarmId);
}

// Stoppt den laufenden Alarm
void stopActiveAlarm() {
    if(activeAlarmId == ALARM_TEST_ID) { // Testlauf: kein Listeneintrag, nur beenden
        activeAlarmId = -1;
        serialPrint("Active alarm set to: -1");
    } else if(activeAlarmId != -1) {
        setActiveAlarm(-1);
    }
}

// Prüft alle 10 Sekunden ob ein Alarm starten oder stoppen soll
void checkAlarmStates(uint16_t durationMinutes) {
    // --- Laufenden Alarm stoppen wenn Dauer überschritten (jeden Durchlauf: der Testlauf dauert nur 1 min) ---
    durationMinutes = alarmDurationMin(durationMinutes);
    const unsigned long runningMs = millis() - alarm_start_millis;
    if(activeAlarmId != -1 && runningMs > (unsigned long)durationMinutes * 60 * 1000) {
        serialPrintf("Stopping active alarm after duration: %d", activeAlarmId);
        stopActiveAlarm();
    }

    static unsigned long lastCheck = 0;
    unsigned long currentTime = millis();

    if(currentTime - lastCheck < 10000) {
        return;
    }
    lastCheck = currentTime;

    TimeInfo currentTimeInfo = getCurrentTimeInfo();

    // --- Alarm starten wenn heute der Wochentag passt, die Alarmzeit in den letzten 10 Minuten lag
    //     und der Alarm heute noch nicht ausgelöst wurde (robust gegen verspätetes Aufwachen/Zeitsprünge) ---
    if(!isSystemTimeValid()) {
        calculateMillisToNextAlarm();
        return; // Ohne gültige Uhrzeit nie auslösen
    }
    const time_t now = time(nullptr);
    const int32_t todayKey = dayKey(currentTimeInfo.year, currentTimeInfo.day);
    for(int i = 0; i < MAX_ALARMS; i++) {
        // Überspringen wenn: anderer Alarm aktiv, Alarm deaktiviert, heute schon ausgelöst oder falscher Tag
        // (wöchentlich: Wochentag; einmalig: genaues Datum inkl. Jahr → feuert nie ein zweites Mal)
        const Alarm& a = alarms[i];
        bool today = a.once ? (a.onceYear == currentTimeInfo.year && a.onceMonth == currentTimeInfo.month
                               && a.onceDay == currentTimeInfo.mday)
                            : (a.day == currentTimeInfo.dayOfWeek);
        if(i == activeAlarmId || !a.active || !today || todayKey == s_rtc.lastTriggeredDay[i]) {
            continue;
        }
        // Weckzeit in den letzten 10 min erreicht (echte Zeit; Weckzeit in der übersprungenen Stunde der
        // Sommerzeit-Umstellung zählt ab 3:00, alarm_calc.cpp)
        if(activeAlarmId == -1 && alarmReachedWithin(now, a.hour, a.minute, ALARM_GRACE_MINUTES * 60)) {
            serialPrintf("Alarm[%d]: day=%u, hour=%u, minute=%u, last_triggered=%ld", i, (unsigned)alarms[i].day,
                         (unsigned)alarms[i].hour, (unsigned)alarms[i].minute, (long)s_rtc.lastTriggeredDay[i]);

            setActiveAlarm(i);
            break; // Nur einen Alarm gleichzeitig starten
        }
    }

    calculateMillisToNextAlarm();
}

// Helligkeit des laufenden Weckers nach der Kurve über die Weckdauer als feine Stufe (Stufe · 256,
// level_curve.cpp); 0 ohne Wecker
uint16_t getAlarmBrightness(const LevelCurve& curve, uint16_t durationMinutes) {
    if(activeAlarmId == -1) {
        return 0;
    }
    return curveFineAt(curve, alarmElapsedMs(), (uint32_t)alarmDurationMin(durationMinutes) * 60000u);
}

// Setzt alle Alarm-Zustände zurück (kein Alarm aktiv, Auslösetage geleert)
void resetAlarms() {
    serialPrint("Resetting all alarms and active states");
    stopActiveAlarm();
    for(int i = 0; i < MAX_ALARMS; ++i) {
        s_rtc.lastTriggeredDay[i] = -1;
    }
    activeAlarmId = -1;
    alarm_start_millis = 0;
}

// Liest aktuelle Systemzeit und gibt Stunde, Minute, Wochentag und Jahrestag zurück
TimeInfo getCurrentTimeInfo() {
    time_t now;
    time(&now);
    struct tm* ptm = localtime(&now);
    TimeInfo info;
    info.hour = ptm->tm_hour;
    info.minute = ptm->tm_min;
    // tm_wday: 0=Sonntag → umrechnen auf 1=Montag bis 7=Sonntag
    info.dayOfWeek = ptm->tm_wday == 0 ? 7 : ptm->tm_wday;
    info.day = ptm->tm_yday;
    info.year = ptm->tm_year + 1900;
    info.month = ptm->tm_mon + 1;
    info.mday = ptm->tm_mday;
    return info;
}

// Berechnet Millisekunden bis zum nächsten Alarm und speichert sie in msToNextAlarm
// (Rechnung in lib/lamp_logic/alarm_calc.cpp, auf dem Rechner getestet: test/native)
void calculateMillisToNextAlarm() {
    if(isAlarmActive()) {
        s_msToNextAlarm = 0;
        return;
    }
    struct timeval tv;
    gettimeofday(&tv, NULL);
    s_msToNextAlarm = (long)msToNextAlarm(alarms, MAX_ALARMS, tv.tv_sec, tv.tv_usec);
}

// Gibt den berechneten Wert zurück (-1 = kein Alarm gesetzt, 0 = Alarm läuft gerade)
long getMillisToNextAlarm() {
    return s_msToNextAlarm;
}
