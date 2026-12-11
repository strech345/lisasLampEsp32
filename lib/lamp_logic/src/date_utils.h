#ifndef DATE_UTILS_H
#define DATE_UTILS_H
// Datumsprüfung ohne Arduino (auf dem Rechner getestet: test/native).

// Tage im Monat (1–12) unter Berücksichtigung von Schaltjahren; 0 bei ungültigem Monat
int daysInMonth(int year, int month);

// true, wenn das Datum existiert (z. B. 29.02. nur im Schaltjahr, kein 31.04.)
bool isValidDate(int year, int month, int day);

#endif // DATE_UTILS_H
