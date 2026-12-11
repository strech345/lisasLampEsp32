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
// Testlauf (Einstellungen → Töne): Wecker sofort starten, Dauer 1 min statt der eingestellten; Ende wie ein echter
#define TEST_RUN_MINUTES 1
void startTestAlarm();
bool isTestAlarm(); // true, solange der Testlauf-Wecker läuft
// Dauer des laufenden Weckers in Minuten: im Testlauf TEST_RUN_MINUTES, sonst `configured`
uint16_t alarmDurationMin(uint16_t configured);
uint32_t alarmElapsedMs(); // ms seit Beginn des laufenden Weckers (0 ohne Wecker)
// Helligkeit 0–7 des laufenden Weckers nach der Kurve alarmLightCurve über die Weckdauer (0 ohne Wecker)
uint16_t getAlarmBrightness(const LevelCurve& curve, uint16_t durationMinutes); // feine Stufe (· 256)
#endif // ALARM_H
