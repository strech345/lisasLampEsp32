// Kurzzeit-Alerts — Implementierung
#include "alerts.h"
#include "debug_utils.h"
#include "event_log.h"

static AlertType currentAlert = ALERT_NONE;
static unsigned long alertStartTime = 0;
static unsigned long alertDuration = 0; // 0 = dauerhaft, sonst Millisekunden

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
    char buf[48];
    snprintf(buf, sizeof(buf), "Alert start: %s", alertTypeName(type));
    logEvent(buf);
    currentAlert = type;
    alertStartTime = millis();
    alertDuration = duration;
}

void stopAlert() {
    if (currentAlert != ALERT_NONE) {
        serialPrintf("Stopping alert type: %d", (int)currentAlert);
        char buf[48];
        snprintf(buf, sizeof(buf), "Alert stop: %s", alertTypeName(currentAlert));
        logEvent(buf);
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
