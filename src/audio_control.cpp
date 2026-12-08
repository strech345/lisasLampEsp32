// Klang je Lampenmodus — Implementierung (siehe audio_control.h)
// Bestimmt in jedem loop()-Durchlauf den Kontext (Vorrang Wecker > Gute Nacht > Szene) und seinen Klang und schickt
// nur bei einer Änderung Befehle an den Audio-Task:
//   Wecker      → Klang beginnt bei 30 % der eingestellten Lautstärke und ist nach 1 min voll (in dB; beginnt er
//                 später, über den Rest dieser Minute, mindestens 3 s)
//   Gute Nacht  → Klang blendet 2 s ein und dann über die restliche Gute-Nacht-Dauer in dB bis zur Stille aus
//   Szene       → Klang der aktiven Szene, 2 s ein, bei Licht aus 1,5 s aus
//   Wechsel     → alten Klang kurz ausblenden (0,5 s), den neuen starten, sobald der Audio-Task frei ist
// Wird der Ton unterbrochen (Probeton, `audio stop`, OTA), starten Wecker und Szene ihn neu; Gute Nacht nicht (die
// blendet ohnehin bis zur Stille aus). Während des Probetons wartet die Steuerung.
// Ansagen (unabhängig vom Klang, auch wenn keiner gewählt ist): Wecker beginnt → Gruß, Uhrzeit, Wochentag; Wecker läuft
// seit alarmAnnounceMin Minuten → „Aufstehen“ + Uhrzeit; Wecker läuft weiter → alle 15 min die Uhrzeit (entfällt,
// wenn gerade „Aufstehen“ dran ist); Gute Nacht beginnt → Gute-Nacht-Gruß. Bausteine:
// lib/lamp_logic/src/speech_plan.cpp. Ansagen sind so laut wie der Klang; der wird währenddessen abgesenkt (audio.cpp).
#include "audio_control.h"
#include <Arduino.h>
#include "alarm.h"
#include "audio.h"
#include "audio_sounds.h"
#include "debug_utils.h"
#include "good_night.h"
#include "lamp_state.h"
#include "speech_store.h"  // speechUploadRunning
#include "web_commands.h" // isSpeakerTestRunning

#define SCENE_FADE_IN_MS 2000    // Szene / Gute Nacht: einblenden
#define STOP_FADE_MS 1500        // kein Klang mehr (Licht aus, Wecker gestoppt): ausblenden
#define SWITCH_FADE_MS 500       // anderer Klang: alten kurz ausblenden
#define ALARM_RISE_MS 60000      // Wecker: Klang ist nach 1 min voll …
#define ALARM_START_Q15 9830     // … und beginnt bei 30 % der eingestellten Lautstärke
#define ALARM_TIME_EVERY_MS (15u * 60000u) // Wecker: Uhrzeit-Ansage alle 15 min
#define MIN_LONG_FADE_MS 3000    // kürzeste lange Blende (Wecker spät erkannt, Gute Nacht fast vorbei)

enum AudioCtx : uint8_t { CTX_NONE, CTX_SCENE, CTX_ALARM, CTX_GOOD_NIGHT };

static AudioCtx s_ctx = CTX_NONE;      // Soll-Kontext (zuletzt erkannt)
static uint8_t s_wanted = SOUND_OFF;   // Soll-Klang des Kontexts
static uint8_t s_started = SOUND_OFF;  // Klang, den diese Steuerung gestartet hat (läuft oder blendet)
static bool s_needStart = false;       // Soll-Klang muss (neu) gestartet werden, sobald der Task frei ist
static uint32_t s_startedAt = 0;       // millis() beim Start (Gute Nacht: danach langsames Ausblenden)
static bool s_fadeOutSent = false;     // Gute Nacht: langes Ausblenden ist schon unterwegs

#define SPEECH_NONE 0xFF               // keine Ansage wartet
static LampState s_lastBase = LAMP_STATE_DEFAULT; // Grundzustand im letzten Durchlauf (Wecken aus dem Deep Sleep
                                                   // beginnt direkt im Wecker → zählt als Beginn)
static uint8_t s_speechPending = SPEECH_NONE;     // wartende Ansage (SpeechEvent)
static bool s_getupSaid = false;                  // „Aufstehen“ in diesem Wecker schon angesagt
static uint32_t s_timeSaidQuarter = 0;            // Wecker: zuletzt angesagte Viertelstunde (0 = Beginn)

// Name eines Kontexts für das Log
static const char* ctxName(AudioCtx c) {
    switch(c) {
    case CTX_SCENE:
        return "scene";
    case CTX_ALARM:
        return "alarm";
    case CTX_GOOD_NIGHT:
        return "goodnight";
    default:
        return "none";
    }
}

// Soll-Kontext und -Klang aus Einstellungen, Zustand und Konfiguration
static AudioCtx wantedContext(const FullConfig& c, const SystemSettings& s, uint8_t& sound) {
    sound = SOUND_OFF;
    if(!s.speakerOn || s.rdsClockEnabled)
        return CTX_NONE;
    const LampState base = getBaseLampState(); // Hinweise und Hotspot-Animation unterbrechen nicht
    if(base == LAMP_STATE_ALARM) {
        sound = c.alarmSound;
        return sound != SOUND_OFF ? CTX_ALARM : CTX_NONE;
    }
    if(base == LAMP_STATE_GOOD_NIGHT) {
        sound = c.goodNightSound;
        return sound != SOUND_OFF ? CTX_GOOD_NIGHT : CTX_NONE;
    }
    if((base == LAMP_STATE_DEFAULT || base == LAMP_STATE_SYS_WARNING || base == LAMP_STATE_SYS_ERROR)
       && c.brightnessMode > 0) {
        sound = c.sets[c.activeSet < c.setCount ? c.activeSet : 0].sound;
        return sound != SOUND_OFF ? CTX_SCENE : CTX_NONE;
    }
    return CTX_NONE; // Feier-Modus, Sleep, Licht aus
}

// Restzeit (ms) einer Phase der Länge totalMs, von der elapsedMs vorbei sind — mindestens MIN_LONG_FADE_MS
static uint32_t remainingMs(uint32_t totalMs, uint32_t elapsedMs) {
    const uint32_t rest = elapsedMs < totalMs ? totalMs - elapsedMs : 0;
    return rest < MIN_LONG_FADE_MS ? MIN_LONG_FADE_MS : rest;
}

// Ansagen bei Ereignissen: erkennt Wecker-Beginn, „Aufstehen“-Zeitpunkt und Gute-Nacht-Beginn und spricht die
// Ansage, sobald der Lautsprecher frei ist (Probeton, Hochladen, andere Ansage: warten)
static void announceEvents(const FullConfig& c, const SystemSettings& s) {
    const LampState base = getBaseLampState();
    if(base != s_lastBase) {
        if(base == LAMP_STATE_ALARM) {
            s_speechPending = SPEECH_EVENT_ALARM_START;
            s_getupSaid = false;
            s_timeSaidQuarter = 0;
        } else if(base == LAMP_STATE_GOOD_NIGHT) {
            s_speechPending = SPEECH_EVENT_GOOD_NIGHT;
        } else {
            s_speechPending = SPEECH_NONE; // Wecker/Gute Nacht vorbei, bevor die Ansage kam
        }
        s_lastBase = base;
    }
    if(base == LAMP_STATE_ALARM && !s_getupSaid && c.alarmAnnounceMin > 0
       && alarmElapsedMs() >= (uint32_t)c.alarmAnnounceMin * 60000u) {
        s_getupSaid = true;
        s_speechPending = SPEECH_EVENT_ALARM_GETUP;
    }
    // alle 15 min die Uhrzeit, solange der Wecker läuft („Aufstehen“ sagt sie schon mit: dann nicht doppelt)
    if(base == LAMP_STATE_ALARM) {
        const uint32_t quarter = alarmElapsedMs() / ALARM_TIME_EVERY_MS;
        if(quarter > s_timeSaidQuarter) {
            s_timeSaidQuarter = quarter;
            if(s_speechPending == SPEECH_NONE)
                s_speechPending = SPEECH_EVENT_TIME;
        }
    }
    if(s_speechPending == SPEECH_NONE)
        return;
    if(!s.speakerOn || s.rdsClockEnabled || !speechPackValid()) {
        s_speechPending = SPEECH_NONE; // nichts zu sagen (kein Lautsprecher, keine Ansagen)
        return;
    }
    if(isSpeakerTestRunning() || speechUploadRunning() || isSpeechPlaying())
        return; // später noch einmal
    String err;
    if(!speechSay((SpeechEvent)s_speechPending, err))
        serialPrintf("Audio: Ansage %u nicht moeglich: %s", (unsigned)s_speechPending, err.c_str());
    else
        serialPrintf("Audio: Ansage %u", (unsigned)s_speechPending); // für Tests
    s_speechPending = SPEECH_NONE;
}

void audioControlLoop(const FullConfig& config, const SystemSettings& settings) {
    announceEvents(config, settings);
    uint8_t sound;
    const AudioCtx ctx = wantedContext(config, settings, sound);
    if(ctx != s_ctx || sound != s_wanted) {
        serialPrintf("Audio: Kontext %s Klang %u", ctxName(ctx), (unsigned)sound);
        if(ctx == CTX_SCENE)
            serialPrintf("Audio: Szene %u Klang %u", (unsigned)config.activeSet, (unsigned)sound); // für Tests
        s_ctx = ctx;
        s_wanted = sound;
        s_needStart = sound != SOUND_OFF;
        if(s_started != SOUND_OFF) {
            audioStop(sound == SOUND_OFF ? STOP_FADE_MS : SWITCH_FADE_MS, false); // Ansage spricht zu Ende
            s_started = SOUND_OFF;
        }
        return;
    }
    if(isSpeakerTestRunning() || speechUploadRunning())
        return; // Probeton bzw. Hochladen der Ansagen hat Vorrang; danach geht es weiter
    // Ton wurde von außen beendet (Probeton, `audio stop`, OTA): Wecker und Szene starten neu, Gute Nacht nicht
    if(s_started != SOUND_OFF && !isAudioBusy()) {
        s_started = SOUND_OFF;
        s_needStart = s_ctx == CTX_ALARM || s_ctx == CTX_SCENE;
    }
    if(s_needStart) {
        if(isAudioBusy() && audioCurrentSound() != SOUND_OFF)
            return; // alter Ton blendet noch aus oder läuft von Hand (Befehlszeile): warten (reine Ansage: nicht)
        uint32_t fadeIn = SCENE_FADE_IN_MS;
        int32_t from = 0;
        if(s_ctx == CTX_ALARM) {
            fadeIn = remainingMs(ALARM_RISE_MS, alarmElapsedMs());
            from = ALARM_START_Q15;
        }
        if(audioPlay(s_wanted, fadeIn, from)) {
            serialPrintf("Audio: %s einblenden %lu ms", ctxName(s_ctx), (unsigned long)fadeIn);
            s_started = s_wanted;
            s_needStart = false;
            s_startedAt = millis();
            s_fadeOutSent = false;
        }
        return;
    }
    // Gute Nacht: nach dem Einblenden über die restliche Dauer bis zur Stille ausblenden
    if(s_ctx == CTX_GOOD_NIGHT && s_started != SOUND_OFF && !s_fadeOutSent
       && millis() - s_startedAt > SCENE_FADE_IN_MS + 200) {
        const uint32_t outMs = remainingMs((uint32_t)config.goodNightDuration * 60000u, goodNightElapsedMs());
        audioStop(outMs, false);
        serialPrintf("Audio: goodnight ausblenden %lu ms", (unsigned long)outMs);
        s_fadeOutSent = true;
    }
}
