// Klang je Lampenmodus — Implementierung (siehe audio_control.h)
// Bestimmt in jedem loop()-Durchlauf den Kontext (Vorrang Wecker > Gute Nacht > Szene) und seinen Klang und schickt
// nur bei einer Änderung Befehle an den Audio-Task:
//   Wecker      → Klang 2 s ein, Lautstärke nach alarmCurve über die Weckdauer
//   Gute Nacht  → Klang 2 s ein, Lautstärke nach goodNightCurve über die Gute-Nacht-Dauer (Ende 0 = bis zur Stille)
//   Szene       → Klang der aktiven Szene mit volume, 2 s ein, bei Licht aus 1,5 s aus
//   Wechsel     → alten Klang kurz ausblenden (0,5 s), den neuen starten, sobald der Audio-Task frei ist
// Die Lautstärke (Klang und Ansagen, Ansagen um voiceBoost angehoben) setzt jeder Durchlauf neu (audioSetLevel),
// auch ohne Klang — so folgen auch Ansagen im Wecker und bei Gute Nacht der Kurve.
// Wird der Ton unterbrochen (Probeton, `audio stop`, OTA), startet die Steuerung ihn neu. Während des Probetons
// wartet sie.
// Ansagen (unabhängig vom Klang, auch wenn keiner gewählt ist): Wecker beginnt → keine Ansage; mit getupEnabled bei getupPct
// (Standard 25 / 50 / 75 % der Weckdauer) „Aufstehen“ Stufe 1, 2, 3, mit getupSayTime danach die Uhrzeit
// (speechGetupLevel); Wecker läuft weiter → alle 15 min
// die Uhrzeit (entfällt, wenn gerade „Aufstehen“ dran ist); Gute Nacht beginnt → Gute-Nacht-Gruß. Bausteine:
// lib/lamp_logic/src/speech_plan.cpp. Ansagen sind so laut wie der Klang; der wird währenddessen abgesenkt (audio.cpp).
// Ausnahme: Der Gute-Nacht-Gruß ist Rückmeldung auf das Starten — er kommt mit der Lautstärke der Szenen (volume),
// unabhängig von der Gute-Nacht-Kurve und vom Einblenden des Klangs (sonst wäre er anfangs fast stumm).
#include "audio_control.h"
#include <Arduino.h>
#include "alarm.h"
#include "audio.h"
#include "audio_gain.h"
#include "audio_sounds.h"
#include "debug_utils.h"
#include "good_night.h"
#include "lamp_state.h"
#include "speech_store.h"  // speechUploadRunning
#include "web_commands.h" // isSpeakerTestRunning

#define FADE_IN_MS 2000          // Klang einblenden (Lautstärke selbst: Szene bzw. Kurve)
#define STOP_FADE_MS 1500        // kein Klang mehr (Licht aus, Wecker gestoppt): ausblenden
#define SWITCH_FADE_MS 500       // anderer Klang: alten kurz ausblenden
#define ALARM_TIME_EVERY_MS (15u * 60000u) // Wecker: Uhrzeit-Ansage alle 15 min
#define GOOD_NIGHT_END_FADE_MS 5000u      // Gute Nacht: in den letzten 5 s auf Stille, unabhängig von der Kurve

enum AudioCtx : uint8_t { CTX_NONE, CTX_SCENE, CTX_ALARM, CTX_GOOD_NIGHT };

static AudioCtx s_ctx = CTX_NONE;      // Soll-Kontext (zuletzt erkannt)
static uint8_t s_wanted = SOUND_OFF;   // Soll-Klang des Kontexts
static uint8_t s_started = SOUND_OFF;  // Klang, den diese Steuerung gestartet hat (läuft oder blendet)
static bool s_needStart = false;       // Soll-Klang muss (neu) gestartet werden, sobald der Task frei ist

#define SPEECH_NONE 0xFF               // keine Ansage wartet
static LampState s_lastBase = LAMP_STATE_DEFAULT; // Grundzustand im letzten Durchlauf (Wecken aus dem Deep Sleep
                                                   // beginnt direkt im Wecker → zählt als Beginn)
static uint8_t s_speechPending = SPEECH_NONE;     // wartende Ansage (SpeechEvent)
static uint8_t s_getupSaid = 0;                   // höchste in diesem Wecker angesagte Aufsteh-Stufe (0 = keine)
static uint32_t s_timeSaidQuarter = 0;            // Wecker: zuletzt angesagte Viertelstunde (0 = Beginn)
static LampState s_levelBase = LAMP_STATE_DEFAULT; // Grundzustand beim letzten updateLevels()
static bool s_holdLevel = false;  // Wecker/Gute Nacht vorbei, ihr Klang blendet noch aus: Lautstärke festhalten
static int32_t s_heldSound = 0, s_heldVoice = 0; // zuletzt gesetzte Lautstärke (Q15, mit Grenze)
static bool s_feedbackSpeech = false;             // laufende Ansage ist Rückmeldung (Gute-Nacht-Gruß): feste
                                                  // Lautstärke statt Kurve und Einblenden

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
static AudioCtx wantedContext(const LightConfig& c, const SystemSettings& s, uint8_t& sound) {
    sound = SOUND_OFF;
    if(!s.speakerOn || s.rdsClockEnabled)
        return CTX_NONE;
    const LampState base = getBaseLampState(); // Hinweise und Hotspot-Animation unterbrechen nicht
    if(base == LAMP_STATE_ALARM) {
        sound = s.alarmScene.sound;
        return sound != SOUND_OFF ? CTX_ALARM : CTX_NONE;
    }
    if(base == LAMP_STATE_GOOD_NIGHT) {
        sound = s.goodNightScene.sound;
        return sound != SOUND_OFF ? CTX_GOOD_NIGHT : CTX_NONE;
    }
    if((base == LAMP_STATE_DEFAULT || base == LAMP_STATE_SYS_WARNING || base == LAMP_STATE_SYS_ERROR)
       && c.brightnessMode > 0) {
        sound = c.sets[c.activeSet < c.setCount ? c.activeSet : 0].sound;
        return sound != SOUND_OFF ? CTX_SCENE : CTX_NONE;
    }
    return CTX_NONE; // Feier-Modus, Sleep, Licht aus
}

// Soll-Lautstärke nach dem Grundzustand (Vorschau aus dem Diagramm hat Vorrang): Wecker und Gute Nacht nach ihrer
// Kurve (Zeit seit Beginn / Dauer), sonst
// die der Szenen; Ansagen um voiceBoost angehoben; beides mal Grenze des Lautsprechers. Eine Rückmelde-Ansage
// (s_feedbackSpeech) bekommt die Lautstärke der Szenen, unabhängig von Kurve und Einblenden.
// Gute Nacht klingt in den letzten GOOD_NIGHT_END_FADE_MS auf Stille aus (auch wenn die Kurve nicht bei 0 endet):
// Wenn die Lampe schläft, ist der Ton sicher aus.
// Endet Wecker oder Gute Nacht (Zeit um, Stopp, Testlauf abgebrochen), bleibt die Lautstärke auf dem letzten Wert,
// bis ihr Klang ausgeblendet ist oder der nächste Klang startet — sonst sprang sie auf die Szenen-Lautstärke, und
// der ausblendende Klang wurde zum Schluss laut. Danach (z. B. nach dem Aufwachen) gilt wieder volume.
static int8_t s_previewLevel = -1; // Vorschau-Stufe beim Ziehen im Diagramm (-1 = keine)

void audioControlPreviewLevel(int8_t level) {
    s_previewLevel = level;
}

static void updateLevels(const LightConfig& c, const SystemSettings& s) {
    const LampState base = getBaseLampState();
    if(base != s_levelBase) {
        // Wecker/Gute Nacht vorbei: Lautstärke festhalten, solange ihr Klang ausblendet
        if(s_levelBase == LAMP_STATE_ALARM || s_levelBase == LAMP_STATE_GOOD_NIGHT)
            s_holdLevel = base != LAMP_STATE_ALARM && base != LAMP_STATE_GOOD_NIGHT;
        else
            s_holdLevel = false;
        s_levelBase = base;
    }
    if(s_holdLevel && !isAudioBusy())
        s_holdLevel = false; // ausgeblendet: wieder die Lautstärke des Zustands
    if(s_holdLevel && s_previewLevel < 0) {
        audioSetLevel(s_heldSound, s_heldVoice);
        return;
    }
    int32_t g;
    if(s_previewLevel >= 0) {
        g = curveStepGainQ15((uint8_t)s_previewLevel); // Vorschau hat Vorrang
    } else if(base == LAMP_STATE_ALARM) {
        const LevelCurve curve = s.alarmCurve;
        g = curveGainQ15(curve, alarmElapsedMs(), (uint32_t)alarmDurationMin(s.alarmDuration) * 60000u);
    } else if(base == LAMP_STATE_GOOD_NIGHT) {
        const LevelCurve curve = s.goodNightCurve;
        const uint32_t total = (uint32_t)goodNightDurationMin(s.goodNightDuration) * 60000u;
        const uint32_t el = goodNightElapsedMs();
        g = curveGainQ15(curve, el, total);
        const uint32_t left = el < total ? total - el : 0;
        if(left < GOOD_NIGHT_END_FADE_MS) // zum Schluss linear auf Stille
            g = (int32_t)((int64_t)g * left / GOOD_NIGHT_END_FADE_MS);
    } else {
        g = volumeQ15(s.volume);
    }
    if(s_feedbackSpeech && !isSpeechPlaying())
        s_feedbackSpeech = false; // Gruß ist zu Ende: Ansagen folgen wieder der Kurve
    const int32_t v = s_feedbackSpeech ? volumeQ15(s.volume) : g;
    s_heldSound = limitQ15(g, s.speaker4Ohm, s.speakerPower);
    s_heldVoice = limitQ15(voiceGainQ15(v, s.voiceBoost), s.speaker4Ohm, s.speakerPower);
    audioSetLevel(s_heldSound, s_heldVoice, s_feedbackSpeech);
}

// Ansagen bei Ereignissen: erkennt Wecker-Beginn (setzt nur die Zähler zurück, keine Ansage), „Aufstehen“-Zeitpunkt
// und Gute-Nacht-Beginn und spricht die
// Ansage, sobald der Lautsprecher frei ist (Probeton, Hochladen, andere Ansage: warten)
static void announceEvents(const LightConfig& c, const SystemSettings& s) {
    const LampState base = getBaseLampState();
    if(base != s_lastBase) {
        if(base == LAMP_STATE_ALARM) {
            s_speechPending = SPEECH_NONE; // Wecker beginnt still, erst „Aufstehen“ und die Uhrzeit sprechen
            s_getupSaid = 0;
            s_timeSaidQuarter = 0;
        } else if(base == LAMP_STATE_GOOD_NIGHT) {
            s_speechPending = SPEECH_EVENT_GOOD_NIGHT;
        } else {
            s_speechPending = SPEECH_NONE; // Wecker/Gute Nacht vorbei, bevor die Ansage kam
        }
        s_lastBase = base;
    }
    if(base == LAMP_STATE_ALARM && s.getupEnabled) { // Aufsteh-Ansagen abschaltbar (Einstellungen → Wecker)
        const uint8_t level = speechGetupLevel(alarmElapsedMs(), (uint32_t)alarmDurationMin(s.alarmDuration) * 60000u, s.getupPct);
        if(level > s_getupSaid) { // neue Stufe erreicht (übersprungene Stufen entfallen)
            s_getupSaid = level;
            s_speechPending = speechGetupEvent(level);
        }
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
    if(!speechSay((SpeechEvent)s_speechPending, err, s.getupSayTime)) {
        serialPrintf("Audio: Ansage %u nicht moeglich: %s", (unsigned)s_speechPending, err.c_str());
    } else {
        serialPrintf("Audio: Ansage %u", (unsigned)s_speechPending); // für Tests
        s_feedbackSpeech = s_speechPending == SPEECH_EVENT_GOOD_NIGHT; // Rückmeldung auf das Starten
    }
    s_speechPending = SPEECH_NONE;
}

void audioControlLoop(const LightConfig& config, const SystemSettings& settings) {
    announceEvents(config, settings); // zuerst: ein eben gestarteter Gruß bekommt sofort seine Lautstärke
    updateLevels(config, settings);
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
    // Ton wurde von außen beendet (Probeton, `audio stop`, OTA): neu starten
    if(s_started != SOUND_OFF && !isAudioBusy()) {
        s_started = SOUND_OFF;
        s_needStart = s_ctx != CTX_NONE;
    }
    if(s_needStart) {
        if(isAudioBusy() && audioCurrentSound() != SOUND_OFF)
            return; // alter Ton blendet noch aus oder läuft von Hand (Befehlszeile): warten (reine Ansage: nicht)
        s_holdLevel = false; // neuer Klang blendet von Stille ein: ab jetzt seine Lautstärke
        updateLevels(config, settings);
        if(audioPlay(s_wanted, FADE_IN_MS, 0)) {
            serialPrintf("Audio: %s einblenden %lu ms", ctxName(s_ctx), (unsigned long)FADE_IN_MS);
            s_started = s_wanted;
            s_needStart = false;
        }
    }
}
