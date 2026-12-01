// Klang je Szene — Implementierung (siehe audio_control.h)
// Merkt sich, welchen Klang sie zuletzt gestartet hat, und vergleicht in jedem loop()-Durchlauf mit dem Soll:
//   Soll aus            → ausblenden (1,5 s)
//   anderer Klang       → erst ausblenden (0,5 s), sobald der Audio-Task frei ist, den neuen einblenden (2 s)
//   gleicher Klang, aber der Audio-Task ist still (Probeton, `audio stop`, OTA) → neu starten
// Läuft der Probeton (/speaker_test), wartet die Steuerung, bis er vorbei ist.
#include "audio_control.h"
#include "audio.h"
#include "audio_sounds.h"
#include "debug_utils.h"
#include "lamp_state.h"
#include "web_commands.h" // isSpeakerTestRunning

#define SCENE_FADE_IN_MS 2000  // Klang der Szene einblenden
#define SCENE_FADE_OUT_MS 1500 // Licht aus / Szene ohne Klang: ausblenden
#define SCENE_SWITCH_MS 500    // Szenenwechsel auf einen anderen Klang: alten kurz ausblenden

static uint8_t s_started = SOUND_OFF; // Klang, den diese Steuerung gestartet hat (läuft oder blendet ein)
static uint8_t s_lastWanted = 0xFF;   // zuletzt geloggtes Soll (0xFF = noch keins)

// Soll-Klang aus Einstellungen, Zustand und aktiver Szene
static uint8_t wantedSound(const FullConfig& c, const SystemSettings& s) {
    if(!s.speakerOn || s.rdsClockEnabled || c.brightnessMode == 0)
        return SOUND_OFF;
    const LampState base = getBaseLampState();
    if(base != LAMP_STATE_DEFAULT && base != LAMP_STATE_SYS_WARNING && base != LAMP_STATE_SYS_ERROR)
        return SOUND_OFF; // Wecker, Gute Nacht, Party, Sleep: Klänge dafür kommen mit Paket 3
    const uint8_t set = c.activeSet < c.setCount ? c.activeSet : 0;
    const uint8_t sound = c.sets[set].sound;
    return sound < SOUND_COUNT ? sound : SOUND_OFF;
}

void audioControlLoop(const FullConfig& config, const SystemSettings& settings) {
    const uint8_t wanted = wantedSound(config, settings);
    if(wanted != s_lastWanted) {
        serialPrintf("Audio: Szene %u Klang %u", (unsigned)config.activeSet, (unsigned)wanted);
        s_lastWanted = wanted;
    }
    if(isSpeakerTestRunning())
        return; // Probeton hat Vorrang; danach geht es mit dem Szenen-Klang weiter
    if(wanted == SOUND_OFF) {
        if(s_started != SOUND_OFF) {
            audioStop(SCENE_FADE_OUT_MS);
            s_started = SOUND_OFF;
        }
        return;
    }
    if(s_started != SOUND_OFF && s_started != wanted) {
        audioStop(SCENE_SWITCH_MS); // erst den alten ausblenden, der neue startet, sobald der Task frei ist
        s_started = SOUND_OFF;
        return;
    }
    if(s_started == wanted && isAudioBusy())
        return; // läuft
    if(isAudioBusy())
        return; // anderer Ton blendet noch aus oder läuft von Hand (Befehlszeile): warten
    if(audioPlay(wanted, SCENE_FADE_IN_MS))
        s_started = wanted;
}
