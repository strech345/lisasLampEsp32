#ifndef ALARM_H
#define ALARM_H
// Wecker-Modul: prüft Wochentag/Uhrzeit gegen konfigurierte Alarme,
// verwaltet den aktiven Alarm und berechnet die ansteigende Alarm-Helligkeit.

#include "types.h"
#include <time.h> // For time_t

void setAlarms(const Alarm newAlarms[MAX_ALARMS]); // Alarme übernehmen (laufender Alarm/Auslösetage bleiben erhalten, außer bei Änderung)
void resetAlarms();

void setActiveAlarm(int index);
void stopActiveAlarm();

void checkAlarmStates(uint16_t durationMinutes); // Prüft ob ein Alarm ausgelöst werden soll
void calculateMillisToNextAlarm();               // Berechnet ms bis zum nächsten Alarm für Deep Sleep

// Gibt ms bis zum nächsten aktiven Alarm zurück; -1 wenn kein Alarm konfiguriert
long getMillisToNextAlarm();

bool isAlarmActive();
uint32_t alarmElapsedMs(); // ms seit Beginn des laufenden Weckers (0 ohne Wecker)
byte getAlarmBrightness(uint16_t durationMinutes); // Helligkeit steigt linear über die Alarmdauer an
#endif // ALARM_H
