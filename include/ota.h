#ifndef OTA_H
#define OTA_H
// Update über die Weboberfläche (OTA): POST /update?target=firmware|fs mit der Datei als multipart-Upload
// (firmware.bin bzw. littlefs.bin aus .pio/build/esp32c3/). Nur über den eigenen Hotspot (4.3.2.1) und
// nur von der eigenen Seite (Origin passt zum Host). Nach Erfolg startet die Lampe neu; der Hotspot wird
// danach automatisch wieder eingeschaltet (otaRestartStartsHotspot), damit gleich das zweite Teil-Update
// folgen kann. Die Partitionstabelle (min_spiffs.csv) hat zwei App-Partitionen, die alte Firmware bleibt bis
// zum erfolgreichen Abschluss aktiv.

#include <ESPAsyncWebServer.h>

// Registriert /update am Webserver (in setUpWebserver(), vor onNotFound)
void setUpOta(AsyncWebServer& server);

// true (einmalig), wenn dieser Start der Neustart nach einem OTA-Update ist → Hotspot gleich wieder an
bool otaRestartStartsHotspot();

#endif // OTA_H
