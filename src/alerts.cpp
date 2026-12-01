// Kurzzeit-Alerts — Implementierung
#include "alerts.h"
#include "debug_utils.h"
#include "event_log.h"

static AlertType currentAlert = ALERT_NONE;
static unsigned long alertStartTime = 0;
static unsigned long alertDuration = 0; // 0 = dauerhaft, sonst Millisekunden

// Name des Hinweis-Typs (für die serielle Meldung)
static const char* alertTypeName(AlertType t) {
    switch(t) {
    case ALERT_ERROR:   return "Error";
    case ALERT_WARNING: return "Warning";
    case ALERT_OK:      return "OK";
    default:            return "None";
    }
}

void startAlert(AlertType type, unsigned long duration) {
    if(duration > 0)
        serialPrintf("Starting alert type: %d for %lums", (int)type, (unsigned long)duration);
    else
        serialPrintf("Starting alert type: %d (persistent)", (int)type);
    // Ereignisprotokoll: je Hinweis-Typ ein eigener Eintrag (ALERT_NONE wird nicht protokolliert)
    switch(type) {
    case ALERT_ERROR:   logEventf(Ev::ALERT_START_ERROR, "Alert start: %s", alertTypeName(type)); break;
    case ALERT_WARNING: logEventf(Ev::ALERT_START_WARNING, "Alert start: %s", alertTypeName(type)); break;
    case ALERT_OK:      logEventf(Ev::ALERT_START_OK, "Alert start: %s", alertTypeName(type)); break;
    default: break;
    }
    currentAlert = type;
    alertStartTime = millis();
    alertDuration = duration;
}

void stopAlert() {
    if (currentAlert != ALERT_NONE) {
        serialPrintf("Stopping alert type: %d", (int)currentAlert);
        logEventf(Ev::ALERT_STOP, "Alert stop: %s", alertTypeName(currentAlert));
        currentAlert = ALERT_NONE;
        alertStartTime = 0;
        alertDuration = 0;
    }
}

AlertType getActiveAlertType() {
    return currentAlert;
}

void checkAlertState() {
    if (currentAlert != ALERT_NONE && alertDuration > 0) {
        if (millis() - alertStartTime >= alertDuration) {
            serialPrint("Alert duration expired");
            stopAlert();
        }
    }
}
