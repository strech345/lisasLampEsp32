// Reine Rechenlogik der Wecker — Implementierung (siehe alarm_calc.h)
#include "alarm_calc.h"

int64_t msToNextAlarm(const Alarm* alarms, int count, time_t now, long nowUsec) {
    struct tm nowTm;
    localtime_r(&now, &nowTm);

    int64_t minMillis = -1;
    for(int i = 0; i < count; i++) {
        const Alarm& alarm = alarms[i];
        if(!alarm.active || (alarm.day == 0 && !alarm.once))
            continue;

        struct tm target = nowTm;
        target.tm_hour = alarm.hour;
        target.tm_min = alarm.minute;
        target.tm_sec = 0;
        target.tm_isdst = -1; // Sommer-/Winterzeit am Zieltag selbst bestimmen (sonst ggf. 1 h daneben)

        time_t alarmEpoch;
        if(alarm.once) {
            // Einmaliger Termin: festes Datum; liegt es in der Vergangenheit, zählt er nicht mehr
            target.tm_year = alarm.onceYear - 1900;
            target.tm_mon = alarm.onceMonth - 1;
            target.tm_mday = alarm.onceDay;
            alarmEpoch = mktime(&target);
            if(alarmEpoch <= now)
                continue;
        } else {
            // Wöchentlich: Tage bis zum nächsten Auslösetag (0 = heute)
            int currentDoW = nowTm.tm_wday == 0 ? 7 : nowTm.tm_wday;
            int daysDelta = alarm.day - currentDoW;
            if(daysDelta < 0)
                daysDelta += 7;
            target.tm_mday += daysDelta;
            alarmEpoch = mktime(&target);
            // Wenn Alarmzeit heute bereits vorbei ist → auf nächste Woche schieben
            if(alarmEpoch <= now) {
                target.tm_mday += 7;
                target.tm_isdst = -1;
                alarmEpoch = mktime(&target);
            }
        }

        int64_t diffMs = (int64_t)(alarmEpoch - now) * 1000LL - (nowUsec / 1000);
        if(diffMs > ALARM_CALC_MAX_MS)
            diffMs = ALARM_CALC_MAX_MS;
        if(minMillis == -1 || diffMs < minMillis)
            minMillis = diffMs;
    }
    return minMillis;
}

bool alarmReachedWithin(time_t now, uint8_t hour, uint8_t minute, int graceSec) {
    struct tm nowTm, prevTm;
    localtime_r(&now, &nowTm);
    const int alarmMin = hour * 60 + minute;
    if(nowTm.tm_hour * 60 + nowTm.tm_min < alarmMin)
        return false; // heute noch nicht erreicht
    const time_t prev = now - graceSec;
    localtime_r(&prev, &prevTm);
    // Vor graceSec Sekunden noch gestern → die Weckzeit (heute) war damals sicher noch nicht erreicht
    if(prevTm.tm_year != nowTm.tm_year || prevTm.tm_yday != nowTm.tm_yday)
        return true;
    return prevTm.tm_hour * 60 + prevTm.tm_min < alarmMin;
}
