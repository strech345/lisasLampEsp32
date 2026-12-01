// Plausibilisierung der Lampen-Konfiguration — Implementierung (siehe config_sanitize.h)
#include "config_sanitize.h"
#include <string.h>
#include "audio_sounds.h"
#include "date_utils.h"

// Setzt v auf def, wenn es außerhalb [lo, hi] liegt; merkt die Änderung in changed
template<typename T>
static void clampTo(T& v, long lo, long hi, T def, bool& changed) {
    if((long)v < lo || (long)v > hi) {
        v = def;
        changed = true;
    }
}

// true, wenn der Wecker-Platz unmögliche Werte enthält
static bool alarmBroken(const Alarm& a) {
    if(a.day > 7 || a.hour > 23 || a.minute > 59)
        return true;
    if(a.once && (a.onceYear < 2020 || a.onceYear > 2099 || !isValidDate(a.onceYear, a.onceMonth, a.onceDay)))
        return true;
    return false;
}

bool sanitizeFullConfig(FullConfig& c) {
    bool changed = false;

    // Szenen: mindestens eine, höchstens MAX_LIGHT_SETS
    if(c.setCount == 0) {
        c.setCount = 1;
        c.sets[0].colorMode = 1;     // Neutralweiß
        c.sets[0].animationMode = 0; // statisch
        c.sets[0].sound = SOUND_OFF;
        c.sets[0].color = {255, 255, 255};
        changed = true;
    }
    clampTo<uint8_t>(c.setCount, 1, MAX_LIGHT_SETS, MAX_LIGHT_SETS, changed);
    for(uint8_t i = 0; i < c.setCount; i++) {
        clampTo<uint8_t>(c.sets[i].colorMode, 0, 4, 1, changed);
        uint8_t anim = c.sets[i].animationMode; // Bitfelder: über Zwischenwerte prüfen
        clampTo<uint8_t>(anim, 0, 2, 0, changed);
        c.sets[i].animationMode = anim;
        uint8_t sound = c.sets[i].sound;
        clampTo<uint8_t>(sound, 0, SOUND_COUNT - 1, SOUND_OFF, changed);
        c.sets[i].sound = sound;
    }
    clampTo<uint8_t>(c.activeSet, 0, c.setCount - 1, 0, changed);
    clampTo<uint8_t>(c.brightnessMode, 0, 7, 7, changed);

    // Wecker: kaputter Platz → leer (lieber kein Wecker als einer zur falschen Zeit)
    for(int i = 0; i < MAX_ALARMS; i++) {
        if(alarmBroken(c.alarms[i])) {
            memset(&c.alarms[i], 0, sizeof(Alarm));
            changed = true;
        }
    }

    clampTo<uint16_t>(c.goodNightDuration, 1, 1440, 30, changed);
    clampTo<uint16_t>(c.alarmDuration, 1, 1440, 30, changed);
    clampTo<uint16_t>(c.animationSpeed, 10, 65535, 200, changed);
    uint8_t snd = c.alarmSound; // Bitfelder: über Zwischenwerte prüfen
    clampTo<uint8_t>(snd, 0, SOUND_COUNT - 1, SOUND_OFF, changed);
    c.alarmSound = snd;
    snd = c.goodNightSound;
    clampTo<uint8_t>(snd, 0, SOUND_COUNT - 1, SOUND_OFF, changed);
    c.goodNightSound = snd;
    clampTo<uint8_t>(c.alarmAnnounceMin, 0, 60, 0, changed);
    if(c.melody[MELODY_TEXT_MAX - 1] != '\0') { // Text muss mit 0 enden (sonst läse der Spieler darüber hinaus)
        c.melody[MELODY_TEXT_MAX - 1] = '\0';
        changed = true;
    }
    return changed;
}
