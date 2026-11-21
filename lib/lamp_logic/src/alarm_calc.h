#ifndef ALARM_CALC_H
#define ALARM_CALC_H
// Reine Rechenlogik der Wecker (ohne Arduino, auf dem Rechner testbar: test/native).

#include <stdint.h>
#include <time.h>
#include "lamp_model.h"

// Weiter entfernte Termine spielen für den Deep Sleep keine Rolle; deckelt den Wert (auch gegen Überlauf)
#define ALARM_CALC_MAX_MS (7LL * 24 * 60 * 60 * 1000)

// Millisekunden von (now, nowUsec) bis zum nächsten aktiven Wecker in Ortszeit (TZ muss gesetzt sein);
// -1 = kein Wecker. Wöchentlich: nächster passender Wochentag (heute schon vorbei → nächste Woche),
// einmalig: festes Datum (vorbei → zählt nicht). Sommer-/Winterzeit am Zieltag wird berücksichtigt.
// Ergebnis höchstens ALARM_CALC_MAX_MS.
int64_t msToNextAlarm(const Alarm* alarms, int count, time_t now, long nowUsec);

// true, wenn die Weckzeit hour:minute (Ortszeit, Kalendertag von now) in den letzten graceSec Sekunden
// erreicht wurde: Wanduhr(now − graceSec) < Weckzeit ≤ Wanduhr(now), beides am selben Tag. Gerechnet wird
// in echter Zeit, nicht in Wanduhr-Minuten — so gilt eine Weckzeit in der bei der Sommerzeit-Umstellung
// übersprungenen Stunde (2:00–2:59) mit dem Sprung auf 3:00 als erreicht, statt verloren zu gehen.
bool alarmReachedWithin(time_t now, uint8_t hour, uint8_t minute, int graceSec);

#endif // ALARM_CALC_H
