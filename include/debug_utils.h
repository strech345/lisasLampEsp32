#ifndef DEBUG_UTILS_H
#define DEBUG_UTILS_H
// Debug-Ausgaben: gibt Meldungen auf die serielle Schnittstelle aus wenn DEBUG definiert ist.
// Meldungen mit Werten über serialPrintf() (printf-Format), feste Texte über serialPrint().

#include <Arduino.h>

// Gibt text auf Serial aus — kompiliert zu No-op wenn DEBUG nicht definiert ist
void serialPrint(const String& text);
// Dasselbe für feste Texte (Literale): ohne temporären String, also ohne Heap-Allokation
void serialPrint(const char* text);

// Formatierte Ausgabe wie printf (Zeilenumbruch wird angehängt). Prüft ZUERST, ob Logs an sind, und
// formatiert erst dann — in einen Puffer auf dem Stack (SERIAL_PRINTF_BUF Byte, Rest wird abgeschnitten).
// Für Meldungen mit Werten statt serialPrint("…" + String(x)): keine String-Verkettung, kein Heap,
// auch nicht bei abgeschalteten Logs. Das Format prüft der Compiler (format-Attribut).
void serialPrintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#define SERIAL_PRINTF_BUF 192

// true, wenn serielle Logs gerade ausgegeben werden (für teure Vorbereitung vor einer Ausgabe)
bool serialLogActive();

// Startet die serielle Ausgabe (einmal am Anfang von setup() aufrufen)
void debugInit();

// Schaltet serielle Logs an/aus und wählt die Schnittstelle (useUsb = USB statt UART RX/TX)
void setSerialLogging(bool enabled, bool useUsb);

#endif // DEBUG_UTILS_H
