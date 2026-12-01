#ifndef EVENT_LOG_H
#define EVENT_LOG_H
// Ereignisprotokoll: speichert bis zu 200 Einträge als Typ (Ev, siehe event_types.h) mit Zeitabstand in
// Minuten — 3 Byte je Eintrag, zusammen ca. 0,6 KB. Der Puffer liegt im RTC-Speicher (RTC_NOINIT) und
// übersteht Neustart, Absturz, Watchdog und Deep Sleep; nach Stromausfall oder Firmware-Wechsel
// (rtc_persist) ist er leer. Die Zeit ist RELATIV zu jetzt und nie unbekannt: gemessen wird mit dem
// RTC-Zähler (esp_rtc_get_time_us(), läuft über Neustart und Deep Sleep, unabhängig von der Uhrzeit).
// Die Rechenlogik steht in lib/lamp_logic/src/event_ring.{h,cpp}.
// Zahlenwerte, SSIDs, Versionen usw. erscheinen nur im seriellen Log (logEventf).
// Thread-sicher per FreeRTOS-Mutex, abrufbar als gestreamtes JSON über die Web-API.
// Jeder Eintrag hat eine fortlaufende Nummer (seq, ab 1): Die UI holt mit
// GET /get_event_log?since=<seq> nur die neuen Einträge.

#include <Arduino.h>
#include "event_types.h"

class AsyncWebServerRequest;

// Als Erstes in setup() aufrufen (nach rtcPersistInit, vor jedem logEvent): prüft den RTC-Puffer
// (ungültig → leeren; bei Firmware-Wechsel danach Ev::LOG_FW_CHANGED) und trägt den Neustart-Grund ein
// (resetType, z. B. Ev::RESET_PANIC).
void eventLogBoot(Ev resetType);

// Schreibt einen Eintrag (Typ + Zeit) in den Ringpuffer
void logEvent(Ev type);

// Wie logEvent, gibt zusätzlich den mit printf-Format erzeugten Text NUR seriell aus (Werte wie Abweichung,
// SSID oder Version, die nicht im Protokoll gespeichert werden)
void logEventf(Ev type, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// Nummer des neuesten Eintrags (0 = noch keiner)
uint32_t eventLogNewestSeq();

// Beantwortet GET /get_event_log[?since=<seq>] als gestreamtes JSON (neueste zuerst):
// {"next":<nächste Nummer>,"lastSeq":<neueste Nummer>,"entries":[{"seq":N,"ago":<Minuten vor jetzt|null>,
// "ev":<Typnummer>,"gap":true}]}
// "ago" = Alter des Eintrags bei Beginn der Antwort (für alle Einträge dieselbe Basis); null nur im
// Notfall (Zähler zurückgesetzt). "gap" nur, wenn vor diesem Eintrag eine unbekannte Zeitlücke liegt. Nur Einträge mit seq > since; Zeitsprung-Einträge werden nicht geliefert.
// Läuft im Webserver-Task; der Ringpuffer wird eintragsweise unter dem Mutex gelesen.
void sendEventLog(AsyncWebServerRequest* request, uint32_t since);

// Ereignisprotokoll an/aus (bestehende Einträge bleiben)
void setEventLogEnabled(bool enabled);

#endif // EVENT_LOG_H
