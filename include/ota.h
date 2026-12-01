#ifndef OTA_H
#define OTA_H
// Update über die Weboberfläche (OTA): POST /update mit dem Update-Paket als multipart-Upload
// (.pio/build/esp32c3/lisas-lamp-update.bin aus ./build.sh all, siehe scripts/make_update.py). Das Paket
// enthält Firmware und Oberfläche aus demselben Build; beide werden in einem Upload geschrieben und per MD5
// geprüft, danach startet die Lampe einmal neu. Zum Debuggen gehen einzelne Teile weiter per
// ?target=firmware|fs (firmware.bin bzw. littlefs.bin) — die Weboberfläche bietet nur das Paket an.
// Nur über den eigenen Hotspot (4.3.2.1) und nur von der eigenen Seite (Origin passt zum Host). Nach Erfolg
// wird der Hotspot nach dem Neustart automatisch wieder eingeschaltet (otaRestartStartsHotspot, Merker im NVS).
// Die Partitionstabelle (min_spiffs.csv) hat zwei App-Partitionen, die alte Firmware bleibt bis
// zum erfolgreichen Abschluss aktiv; scheitert im Paket das Dateisystem, bleibt die alte Firmware gewählt.
// Eine neue Firmware läuft zuerst im Probelauf: Erst nach 60 s stabilem
// Lauf (oder einem geordneten Neustart/Deep Sleep) wird sie bestätigt; stürzt sie vorher ab, startet der
// Bootloader wieder die alte Version (Rollback, im Ereignisprotokoll „OTA: zurückgerollt“).

#include <ESPAsyncWebServer.h>

// Registriert /update am Webserver (in setUpWebserver(), vor onNotFound)
void setUpOta(AsyncWebServer& server);

// Beim Start (nach eventLogBoot): Probelauf einer neuen Firmware bzw. einen erfolgten Rückfall erkennen
void otaBootCheck();

// In loop(): bestätigt eine neue Firmware nach OTA_CONFIRM_AFTER_MS stabilem Lauf
void otaLoop();

// Bestätigt eine neue Firmware sofort (vor geordnetem Neustart und Deep Sleep — sonst würde der Bootloader
// beim nächsten Start zurückrollen, z. B. beim zweiten Teil-Update kurz nach dem ersten)
void otaConfirmIfPending();

// Direkt vor ESP.restart() aus loop(): bestätigt die Firmware und merkt sich nach einem erfolgreichen
// Upload im NVS, dass der Hotspot nach dem Neustart wieder angehen soll
void otaBeforeRestart();

// false, solange ein Oberflächen-Update läuft (LittleFS ist dann ausgehängt) — Datei-Routen antworten 503
bool fsAvailable();

// true (einmalig), wenn dieser Start der Neustart nach einem OTA-Update ist → Hotspot gleich wieder an
bool otaRestartStartsHotspot();

#endif // OTA_H
