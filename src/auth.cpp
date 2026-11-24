// Anmeldung für den Zugriff über das Heimnetz — Implementierung (siehe auth.h)
// Token und Passwort liegen als Kopie unter einem Mutex: geprüft wird im async_tcp-Task, geändert in loop().
// Das NVS (Token + SHA-256 des Hotspot-Passworts, store.cpp) wird nur aus loop()/setup() geschrieben.
#include "auth.h"
#include <ESPAsyncWebServer.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/sha256.h>
#include "auth_logic.h"
#include "captive_portal.h"
#include "debug_utils.h"
#include "event_log.h"
#include "store.h"
#include "types.h"

#define AUTH_TOKEN_BYTES 16 // 128 Bit Zufall → 32 Hex-Zeichen
#define AUTH_HEADER "X-Lamp-Token"

static StaticSemaphore_t s_mutexBuf;
static SemaphoreHandle_t s_mutex = xSemaphoreCreateMutexStatic(&s_mutexBuf);
static char s_token[AUTH_TOKEN_BYTES * 2 + 1] = "";
static char s_password[PWD_MAX_LEN + 1] = "";
static LoginGuard s_guard = {};
static bool s_ready = false; // initAuth() gelaufen (vorher ist niemand angemeldet)

// SHA-256 des Passworts (nur zum Erkennen einer Änderung, auch über Neustarts hinweg)
static void hashPassword(const char* pw, uint8_t out[32]) {
    mbedtls_sha256((const unsigned char*)pw, strlen(pw), out, 0);
}

// Token zum Passwort bereitstellen: gespeichertes nehmen, wenn es zu diesem Passwort gehört, sonst neu
static void applyPassword(const char* apPassword) {
    uint8_t hash[32];
    hashPassword(apPassword, hash);
    char token[sizeof(s_token)];
    uint8_t storedHash[32];
    bool have = loadAuthToken(token, sizeof(token), storedHash);
    if(!have || memcmp(hash, storedHash, sizeof(hash)) != 0) {
        uint8_t rnd[AUTH_TOKEN_BYTES];
        esp_fill_random(rnd, sizeof(rnd));
        bytesToHex(rnd, sizeof(rnd), token, sizeof(token));
        saveAuthToken(token, hash);
        if(have)
            logEventf(Ev::AUTH_TOKEN_NEW, "Auth token new");
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    strlcpy(s_token, token, sizeof(s_token));
    strlcpy(s_password, apPassword, sizeof(s_password));
    s_guard = {};
    s_ready = true;
    xSemaphoreGive(s_mutex);
}

void initAuth(const char* apPassword) {
    applyPassword(apPassword);
}

void authPasswordChanged(const char* apPassword) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = s_ready && strcmp(s_password, apPassword) == 0;
    xSemaphoreGive(s_mutex);
    if(!same)
        applyPassword(apPassword);
}

bool authLoginRequired() {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool required = s_password[0] != '\0';
    xSemaphoreGive(s_mutex);
    return required;
}

// Hotspot läuft? (esp_wifi_get_mode ist aus jedem Task erlaubt)
static bool hotspotRunning() {
    wifi_mode_t m = WIFI_MODE_NULL;
    return esp_wifi_get_mode(&m) == ESP_OK && (m == WIFI_MODE_AP || m == WIFI_MODE_APSTA);
}

bool homeAccessOpen(AsyncWebServerRequest* request) {
    return requestFromHotspot(request) || hotspotRunning();
}

bool requestAuthorized(AsyncWebServerRequest* request) {
    if(requestFromHotspot(request))
        return true;
    if(!hotspotRunning())
        return false; // Heimnetz nur zum Zeitabgleich verbunden: keine Bedienung
    String given;
    if(request->hasHeader(AUTH_HEADER))
        given = request->header(AUTH_HEADER);
    else if(request->hasParam("token"))
        given = request->getParam("token")->value();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool ok = s_ready && (s_password[0] == '\0' || (!given.isEmpty() && constTimeEquals(s_token, given.c_str())));
    xSemaphoreGive(s_mutex);
    return ok;
}

// Protokolliert wird jeder Erfolg und Fehlversuch, die Sperre nur bei ihrem Beginn (Versuche während der
// Sperre füllten sonst das Protokoll)
LoginResult authLogin(const char* password, char* tokenOut, size_t tokenLen) {
    LoginResult r;
    Ev ev = Ev::NONE;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const uint32_t now = millis();
    if(!s_ready) {
        r = LoginResult::WRONG;
    } else if(loginLocked(s_guard, now)) {
        r = LoginResult::LOCKED;
    } else if(constTimeEquals(s_password, password)) {
        loginSucceeded(s_guard);
        strlcpy(tokenOut, s_token, tokenLen);
        r = LoginResult::OK;
        ev = Ev::LOGIN_OK;
    } else if(loginFailed(s_guard, now)) {
        r = LoginResult::LOCKED;
        ev = Ev::LOGIN_LOCKED;
    } else {
        r = LoginResult::WRONG;
        ev = Ev::LOGIN_FAILED;
    }
    xSemaphoreGive(s_mutex);
    if(ev != Ev::NONE)
        logEventf(ev, "Login: %d", (int)ev);
    return r;
}
