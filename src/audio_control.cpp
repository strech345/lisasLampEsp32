// Klang je Lampenmodus — Implementierung (siehe audio_control.h)
// Bestimmt in jedem loop()-Durchlauf den Kontext (Vorrang Wecker > Gute Nacht > Szene) und seinen Klang und schickt
// nur bei einer Änderung Befehle an den Audio-Task:
//   Wecker      → Klang blendet über 70 % der Weckdauer (Rest davon, falls er später beginnt) in dB von Stille bis
//                 zur eingestellten Lautstärke ein — wie das Licht in getAlarmBrightness()
//   Gute Nacht  → Klang blendet 2 s ein und dann über die restliche Gute-Nacht-Dauer in dB bis zur Stille aus
//   Szene       → Klang der aktiven Szene, 2 s ein, bei Licht aus 1,5 s aus
//   Wechsel     → alten Klang kurz ausblenden (0,5 s), den neuen starten, sobald der Audio-Task frei ist
// Wird der Ton unterbrochen (Probeton, `audio stop`, OTA), starten Wecker und Szene ihn neu; Gute Nacht nicht (die
// blendet ohnehin bis zur Stille aus). Während des Probetons wartet die Steuerung.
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
#define ALARM_RISE_PERCENT 70    // Wecker: Klang steigt wie das Licht über 70 % der Dauer
#define MIN_LONG_FADE_MS 3000    // kürzeste lange Blende (Wecker spät erkannt, Gute Nacht fast vorbei)

enum AudioCtx : uint8_t { CTX_NONE, CTX_SCENE, CTX_ALARM, CTX_GOOD_NIGHT };

static AudioCtx s_ctx = CTX_NONE;      // Soll-Kontext (zuletzt erkannt)
static uint8_t s_wanted = SOUND_OFF;   // Soll-Klang des Kontexts
static uint8_t s_started = SOUND_OFF;  // Klang, den diese Steuerung gestartet hat (läuft oder blendet)
static bool s_needStart = false;       // Soll-Klang muss (neu) gestartet werden, sobald der Task frei ist
static uint32_t s_startedAt = 0;       // millis() beim Start (Gute Nacht: danach langsames Ausblenden)
static bool s_fadeOutSent = false;     // Gute Nacht: langes Ausblenden ist schon unterwegs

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

void audioControlLoop(const FullConfig& config, const SystemSettings& settings) {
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
            audioStop(sound == SOUND_OFF ? STOP_FADE_MS : SWITCH_FADE_MS);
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
        if(isAudioBusy())
            return; // alter Ton blendet noch aus oder läuft von Hand (Befehlszeile): warten
        uint32_t fadeIn = SCENE_FADE_IN_MS;
        if(s_ctx == CTX_ALARM) {
            const uint32_t riseMs = (uint32_t)config.alarmDuration * 60000u * ALARM_RISE_PERCENT / 100;
            fadeIn = remainingMs(riseMs, alarmElapsedMs());
        }
        if(audioPlay(s_wanted, fadeIn)) {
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
        audioStop(outMs);
        serialPrintf("Audio: goodnight ausblenden %lu ms", (unsigned long)outMs);
        s_fadeOutSent = true;
    }
}
