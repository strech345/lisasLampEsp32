#ifndef WEB_COMMANDS_H
#define WEB_COMMANDS_H
// Web-Aufträge: Webserver-Handler legen Zustandsänderungen als Auftrag ab, loop() führt sie aus.
// Details: doc/architektur.md (Tasks und Thread-Sicherheit).

#include "types.h"

// Merkt sich die Zeiger auf den globalen Zustand (einmal in setup() aufrufen)
void initWebCommands(LightConfig* light, AlarmConfig* alarms, SystemSettings* systemSettings);

// Legt einen Auftrag ab (aus dem async_tcp-Task); kopiert die Daten, führt nichts aus.
// Passt zu GenericStateUpdateCallback und wird an initRouteHandlers() übergeben.
void queueWebCommand(StateChangeType type, void* data);

// Legt ein Teil-Update als JSON-Text ab (aus dem async_tcp-Task): STATE_CHANGE_CONFIG (/set_config) oder
// STATE_CHANGE_SYSTEM_CONFIG (/set_system_config). Aufträge werden in Reihenfolge in loop() auf den dann
// aktuellen Stand angewendet — kein „letzter gewinnt“, zwei schnelle Teil-Updates gehen beide durch.
// false = Warteschlange voll (Handler antwortet 503) oder kein Speicher.
bool queueJsonCommand(StateChangeType type, const String& body);

// true, solange der Probeton von /speaker_test läuft (3 s) — die Szenen-Steuerung (audio_control) wartet so lange
bool isSpeakerTestRunning();

// Führt abgelegte Aufträge und verzögerte Aktionen (WLAN-Neustart, Neustart) aus — nur aus loop()
void processWebCommands();

#endif // WEB_COMMANDS_H
