// Captive-Portal-Setup — Implementierung
// POST-Bodies werden über _tempObject gepuffert weil ESPAsyncWebServer sie stückweise liefert.
// App-Routen, /events und /update: über den eigenen Hotspot immer, über das Heimnetz (die Lampe ist dort
// verbunden, solange der Hotspot läuft) nur mit gültigem Token bzw. ohne Hotspot-Passwort (auth.h, sonst 401).
// Seite, Bilder und /login sind offen (Route::open). Captive-Portal-Weiterleitungen sind frei.
// Alle POST-Routen: nur Content-Type application/json (sonst 415), Origin muss zum Host passen
// (sonst 403, CSRF-Schutz), Body maximal 4096 Bytes (sonst 413).
#include "captive_portal.h"
#include "speech_store.h"
#include <Arduino.h>
#include "route_handlers.h"
#include "debug_utils.h"
#include "wifi_controller.h"
#include "events.h"
#include "ota.h"
#include "auth.h"

// Zählt eine Anfrage als Bedienung (verlängert die Hotspot-Laufzeit). Ausgenommen sind automatische
// Abfragen der geöffneten Weboberfläche (Polling): Die UI kennzeichnet sie mit dem Header
// "X-Background" (svelte-ui/src/lib/api.js) — sonst liefe der Hotspot ewig, solange irgendwo ein Tab
// offen ist, und die Lampe käme nie in den Deep Sleep. Captive-Portal-Prüfungen der Handys laufen nicht
// über die App-Routen und zählen daher ebenfalls nicht.
static void markActivity(AsyncWebServerRequest* request) {
    if(request->hasHeader("X-Background"))
        return;
    noteWebActivity();
}

// Maximale Größe eines POST-Bodys: MAX_BODY_SIZE (types.h)

static IPAddress s_apIP; // Hotspot-Adresse (aus setUpWebserver)

bool requestFromHotspot(AsyncWebServerRequest* request) {
    AsyncClient* c = request->client();
    return c != nullptr && c->localIP() == s_apIP;
}

// Prüft den Zugriff: über das Heimnetz nur, solange der Hotspot läuft (sonst 403); offene Routen und Anfragen
// über den Hotspot immer, über das Heimnetz nur angemeldet
// (sonst 401 mit "status":"auth" — die Oberfläche zeigt dann die Anmeldung). Anfragen über das Heimnetz
// zählen als Gerät (noteHomeRequest: die Sitzung bleibt an, solange jemand die Seite im Heimnetz offen hat);
// angemeldete schließen den Hotspot, wenn niemand daran hängt (noteHomeAuthorizedUse).
// Gibt false zurück, wenn abgelehnt.
static bool checkAccess(AsyncWebServerRequest* request, bool open) {
    bool viaHotspot = requestFromHotspot(request);
    if(!homeAccessOpen(request)) {
        // Heimnetz ohne laufenden Hotspot (nur Zeitabgleich): gar nichts beantworten, auch keine Seite
        request->send(403, "application/json",
                      "{\"status\":\"error\",\"message\":\"Nur erreichbar, solange der Hotspot läuft.\"}");
        return false;
    }
    if(!viaHotspot && !open && !requestAuthorized(request)) {
        serialPrintf("Anfrage ohne Anmeldung abgelehnt: %s", request->url().c_str());
        request->send(401, "application/json", "{\"status\":\"auth\",\"message\":\"Anmeldung nötig.\"}");
        return false;
    }
    if(!viaHotspot) {
        noteHomeRequest();
        if(!open)
            noteHomeAuthorizedUse(); // angemeldet bedient: der Hotspot wird nicht mehr gebraucht (wifi_controller)
    }
    return true;
}

bool originMatchesHost(AsyncWebServerRequest* request) {
    if(!request->hasHeader("Origin"))
        return true;
    String origin = request->header("Origin");
    int schemeEnd = origin.indexOf("://");
    String originHost = (schemeEnd >= 0) ? origin.substring(schemeEnd + 3) : origin;
    originHost.toLowerCase();
    String host = request->host();
    host.toLowerCase();
    return originHost == host;
}

// Prüft Zugriff, Content-Type und Origin eines POST-Requests. Sendet bei Fehler die Antwort (401/415/403)
// und gibt false zurück.
static bool checkPostHeaders(AsyncWebServerRequest* request, bool open) {
    if(!checkAccess(request, open))
        return false;
    // Content-Type: nur JSON (ein Zusatz wie "; charset=utf-8" ist erlaubt)
    String ct = request->contentType();
    ct.toLowerCase();
    if(!ct.startsWith("application/json")) {
        request->send(415, "application/json",
                      "{\"status\":\"error\",\"message\":\"Nur Content-Type application/json erlaubt.\"}");
        return false;
    }
    // Origin (falls vorhanden) muss dem Host-Header entsprechen -> Schutz vor Cross-Site-Requests
    if(!originMatchesHost(request)) {
        request->send(403, "application/json",
                      "{\"status\":\"error\",\"message\":\"Origin passt nicht zum Host.\"}");
        return false;
    }
    return true;
}

void setUpDNSServer(DNSServer& dnsServer, const IPAddress& localIP) {
    dnsServer.setTTL(3600);
    // NoError statt NXDOMAIN: Betriebssysteme erkennen Captive Portals nur wenn der DNS-Server "antwortet"
    dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
}

void setUpWebserver(AsyncWebServer& server, const IPAddress& localIP, const std::vector<Route>& routes) {
    s_apIP = localIP;
    const String localIPURL = String("http://") + localIP.toString();

    // --- Captive-Portal-Routen ---
    // Jedes Betriebssystem prüft nach der WLAN-Verbindung eine bestimmte URL.
    // Diese Antworten lösen den "Anmelden"-Dialog aus.

    // iOS/macOS: "Success" im Antworttext verhindert den Portal-Popup
    server.on("/connecttest.txt", [](AsyncWebServerRequest* request) {
        request->redirect("http://logout.net");
    }); // Windows 11
    server.on("/wpad.dat", [](AsyncWebServerRequest* request) {
        request->send(404);
    }); // 404 verhindert wiederholte Anfragen von Windows 10

    server.on("/generate_204", [localIPURL](AsyncWebServerRequest* request) {
        request->redirect(localIPURL);
    }); // Android
    server.on("/gen_204", [localIPURL](AsyncWebServerRequest* request) {
        request->redirect(localIPURL);
    }); // Android (alternativ)
    server.on("/redirect",
              [localIPURL](AsyncWebServerRequest* request) { request->redirect(localIPURL); }); // Microsoft
    server.on("/hotspot-detect.html",
              [localIPURL](AsyncWebServerRequest* request) { request->redirect(localIPURL); }); // Apple
    server.on("/canonical.html", [localIPURL](AsyncWebServerRequest* request) {
        request->redirect(localIPURL);
    }); // Firefox
    server.on("/success.txt",
              [localIPURL](AsyncWebServerRequest* request) { request->send(200); }); // Firefox
    server.on("/ncsi.txt",
              [localIPURL](AsyncWebServerRequest* request) { request->redirect(localIPURL); }); // Windows

    server.on("/favicon.ico", [](AsyncWebServerRequest* request) { request->send(404); });

    // --- Anwendungsrouten registrieren ---
    for(const auto& r : routes) {
        if(r.method == HTTP_POST) {
            // POST: Body wird in _tempObject gepuffert, weil ESPAsyncWebServer ihn
            // stückweise liefert; bei leerem Body (Content‑Length == 0) muss der
            // Handler bereits im Request‑Callback aufgerufen werden, sonst bekommt
            // der Client nie eine Antwort.
            server.on(
                r.uri, static_cast<WebRequestMethod>(r.method),
                // Request‑Callback – wird sofort ausgeführt, wenn kein Body kommt
                [r](AsyncWebServerRequest* request) {
                    if(request->contentLength() == 0 && checkPostHeaders(request, r.open)) {
                        markActivity(request);
                        r.handler(request, String(""));
                    }
                },
                NULL,
                // Body‑Callback – wird nur bei vorhandenem Body aufgerufen
                [r](AsyncWebServerRequest* request, uint8_t* data, size_t len, size_t index, size_t total) {
                    if(index == 0) {
                        // Header- und Größenprüfung einmalig beim ersten Datenblock
                        if(total > MAX_BODY_SIZE) {
                            char msg[96];
                            snprintf(msg, sizeof(msg),
                                     "{\"status\":\"error\",\"message\":\"Anfrage zu groß (max. %d Bytes).\"}",
                                     MAX_BODY_SIZE);
                            request->send(413, "application/json", msg);
                            return;
                        }
                        if(!checkPostHeaders(request, r.open)) {
                            return;
                        }
                        // malloc statt new: die Bibliothek gibt _tempObject mit free() frei
                        request->_tempObject = malloc(total + 1);
                        if(request->_tempObject == nullptr) {
                            request->send(500, "text/plain", "Buffer Allocation Failed");
                            return;
                        }
                    }

                    uint8_t* buf = (uint8_t*)request->_tempObject;
                    if(buf == nullptr) {
                        return; // Anfrage wurde bereits abgelehnt → restliche Datenblöcke ignorieren
                    }
                    if(index + len > total) { // defensiv: niemals über den Puffer hinaus schreiben
                        free(buf);
                        request->_tempObject = nullptr;
                        return;
                    }
                    memcpy(buf + index, data, len);

                    if(index + len == total) {
                        buf[total] = '\0';
                        String body;
                        body.concat((const char*)buf, total);
                        free(buf);
                        request->_tempObject = nullptr;
                        markActivity(request);
                        r.handler(request, body);
                    }
                });
        } else {
            server.on(r.uri, static_cast<WebRequestMethod>(r.method), [r](AsyncWebServerRequest* request) {
                if(!checkAccess(request, r.open))
                    return;
                markActivity(request);
                r.handler(request, String(""));
            });
        }
    }

    // Push-Nachrichten an die Weboberfläche (/events, Server-Sent Events)
    setUpEvents(server);
    // Update über die Weboberfläche (/update, multipart-Upload)
    setUpOta(server);
    // Ansage-Paket hochladen (/upload_speech_pack, Body stückweise in die Partition „audio“)
    setUpSpeechUpload(server);

    // Alle unbekannten URLs zum Portal weiterleiten — nur am Hotspot (Captive Portal); im Heimnetz 404
    server.onNotFound([localIPURL](AsyncWebServerRequest* request) {
        if(!requestFromHotspot(request)) {
            request->send(404);
            return;
        }
        request->redirect(localIPURL);
        serialPrintf("onnotfound [Host: %s][URL: %s] -> redirect to %s", request->host().c_str(), request->url().c_str(),
                     localIPURL.c_str());
    });
}
