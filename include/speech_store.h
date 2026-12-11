#pragma once
// Ansage-Paket in der Flash-Partition „audio“: prüfen beim Start, Inhaltsverzeichnis für die Oberfläche, Hochladen
// (POST /upload_speech_pack, stückweise, nie mehr als ein Stück im RAM) und einzelne Variante anhören.
// Format und Prüfung: lib/lamp_logic/src/speech_pack.h; Aufbau: doc/audio.md → „Ansagen“.
#include <Arduino.h>
#include "speech_plan.h"

class AsyncWebServer;

// Einmal in setup(): Partition suchen und das vorhandene Paket prüfen (Ergebnis im Log)
void initSpeechStore();

// Route /upload_speech_pack anmelden (wie /update: Body stückweise, Zugriff nur über den Hotspot oder angemeldet)
void setUpSpeechUpload(AsyncWebServer& server);

// true, solange ein Paket hochgeladen wird — die Szenen-Steuerung (audio_control) wartet so lange
bool speechUploadRunning();

// true, wenn ein gültiges Paket vorliegt
bool speechPackValid();

// Belegte Bytes des gültigen Pakets in der Partition (0 = kein gültiges Paket oder Hochladen läuft); für den Systemmonitor
uint32_t speechPackBytes();

// Anzahl der Varianten einer Kennung im Paket (0 = keine oder kein gültiges Paket)
uint16_t speechVariantCount(const char* id);

// JSON für GET /get_speech: {"total","used","valid","busy","error","known":[{"id","parts"}],
//   "ids":[{"id","parts","clips":[{"n","ms","bytes"}]}]}
// Liest das Verzeichnis stückweise aus dem Flash.
String speechStatusJson();

// Variante n (ab 1) einer Kennung auf der Lampe abspielen; bei "uhrzeit": „Es ist“ + aktuelle Stunde + Minute.
// Nur aus loop(). false + Grund in err, wenn es nicht geht.
bool speechPlay(const char* id, uint16_t n, String& err);

// Ansage zu einem Ereignis (Bausteine aus speech_plan.h) mit zufälliger Variante je Kennung; fehlende Kennungen
// werden übersprungen; eine Aufsteh-Stufe 2/3 ohne eigene Clips nimmt die nächstniedrigere. Läuft ein Klang, wird
// er währenddessen abgesenkt. Nur aus loop(). false + Grund in err.
// getupWithTime = false: bei den Aufsteh-Stufen ohne die Uhrzeit danach (Einstellung getupSayTime)
bool speechSay(SpeechEvent ev, String& err, bool getupWithTime = true);

// Beliebige Bausteine sprechen (Befehlszeile „audio say …“), sonst wie speechSay
bool speechSayParts(const SpeechPart* parts, uint8_t n, String& err);
