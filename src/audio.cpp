// Lautsprecher — Implementierung (siehe audio.h)
// Ein eigener FreeRTOS-Task rechnet 10-ms-Blöcke (240 Proben) und schreibt sie per I²S an den MAX98357A.
// i2s_channel_write() blockiert, bis im DMA-Puffer Platz ist — das gibt den Takt vor. Der DMA-Vorrat (8 × 240
// Frames = 80 ms) überbrückt kurze Blockaden anderer Tasks (NVS-Schreiben, WLAN). I²S, Puffer und Pins gibt es nur,
// solange ein Ton läuft; danach sind G5–G7 Ausgang LOW (ohne Takte bleibt der Verstärker stumm).
#include "audio.h"
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <driver/gpio.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/stream_buffer.h>
#include "audio_gain.h"
#include "audio_synth.h"
#include "audio_upsample.h"
#include "debug_utils.h"
#include "pins.h"
// Prototyp P4.1: Opus-Testclip, nur wenn der Header erzeugt wurde (scripts/make_opus_test_clip.py, nicht im Repo)
#include <opus.h> // Clips aus dem Ansage-Paket (und Prototyp P4.1)
#if __has_include("opus_test_clip.h")
#include "opus_test_clip.h"
#define AUDIO_HAS_OPUS_TEST 1
#endif

#define AUDIO_FRAMES 240          // Proben je Block = 10 ms bei 24 kHz
#define AUDIO_DMA_DESC 8          // DMA-Puffer à AUDIO_FRAMES → 80 ms Vorrat
#define AUDIO_STOP_SILENCE_BLOCKS 10 // 100 ms Stille vor dem Abschalten (kein Knacken durch abgeschnittene Welle)
#define AUDIO_TASK_STACK 5120 // 596 Byte frei bei 3072 (01.12.2026), 1364 bei 4096 (08.12.2026); + Klangschale/Kalimba/Windspiel (≈ 350 Byte) im SynthState
// Über dem Webserver (async_tcp: 10) und loop() (1), unter lwIP (18) und WLAN (23). Mit 4 lag er unter async_tcp:
// Bei ≈ 36 HTTP-Abfragen/s über den Hotspot kam er länger als den DMA-Vorrat (80 ms) nicht dran → 9 Unterläufe
// in 12 s (test_ton, 01.12.2026). Er schläft fast immer in i2s_channel_write (≈ 6 % CPU), höher kostet nichts.
#define AUDIO_TASK_PRIO 11
#define AUDIO_QUEUE_LEN 4
#define AUDIO_MIN_FADE_MS 10       // kürzeste Blende (1 Block): kein Knacken beim Ein-/Ausschalten
#define AUDIO_LEVEL_CHANGE_MS 300  // neue Lautstärke während eines Tons: Übergang
#define AUDIO_DB_FADE_MS 2000      // längere Blenden gleichmäßig in dB (Wecker, Gute Nacht), kürzere linear
#define AUDIO_BLOCK_LOG_BLOCKS 6000 // längste Rechenzeit je Block einmal pro Minute loggen (6000 × 10 ms)
// Ansage-Bereich im Flash (partitions.csv, Typ data, eigener Subtyp 0x40): nimmt das Ansage-Paket auf (P4.3)
#define AUDIO_PACK_PARTITION_LABEL "audio"
#define AUDIO_PACK_PARTITION_SUBTYPE ((esp_partition_subtype_t)0x40)

// Opus-Prototyp (P4.1): eigener Task nur für die Dauer der Ansage — der Decoder legt seine Zwischenwerte als
// VLAs auf den Stack (-DVAR_ARRAYS), der dauerhafte Audio-Task bleibt klein. Messwerte: Plan P4.1.
#define OPUS_TASK_STACK 16384 // gemessen: 10,1 KB (20 ms, Sprache) bis 12,9 KB (60 ms, Musikmodus) → 3 KB Reserve
#define OPUS_MAX_FRAME 1440 // Proben je Paket höchstens (60 ms bei 24 kHz)

enum AudioCmdType : uint8_t { AUDIO_CMD_PLAY, AUDIO_CMD_STOP, AUDIO_CMD_OPUS_TEST, AUDIO_CMD_CLIPS };

// Clips aus der Partition „audio“ (Ansagen): Ein eigener Task (großer Stack für den Opus-Decoder) dekodiert sie in
// einen Stream-Puffer; der Audio-Task mischt sie dort in seine Blöcke — über einen laufenden Klang (abgesenkt) oder
// über Stille. So läuft der Hintergrund während einer Ansage weiter.
#define AUDIO_CLIP_BUFFER_MAX 16384 // RAM für die Opus-Pakete einer Ansage höchstens (längere werden gekürzt)
#define AUDIO_CLIP_GAP_MS 80        // Pause zwischen zwei Bausteinen
#define AUDIO_CLIP_STREAM_BYTES (AUDIO_FRAMES * 2 * 10) // 100 ms dekodierte Proben Vorrat
#define AUDIO_DUCK_Q15 8231         // Hintergrund während der Ansage: −12 dB
#define AUDIO_DUCK_MS 300           // Absenken und Zurückkommen
struct ClipJob {
    AudioClipRange ranges[AUDIO_CLIP_MAX];
    uint8_t count;
};
static ClipJob s_clipJob;                 // geschrieben in audioPlayClips (nur wenn nichts ansteht), gelesen im Task
static volatile bool s_clipPending = false; // Auftrag wartet auf den Audio-Task
static volatile bool s_clipActive = false;  // Ansage läuft (Decoder-Task oder Rest im Puffer)
static volatile bool s_clipDecoded = false; // Decoder-Task ist fertig (Puffer darf danach weg)
static volatile bool s_clipAbort = false;   // Ansage abbrechen (audioStop mit alsoSpeech)
static StreamBufferHandle_t s_clipStream = nullptr;
static int16_t s_clipBlock[AUDIO_FRAMES];   // Ansage-Proben des aktuellen Blocks (nur Audio-Task)
struct AudioCmd {
    uint8_t type;   // AudioCmdType
    uint8_t sound;  // PLAY: Klang; STOP: 1 = laufende Ansage auch abbrechen
    uint32_t fadeMs; // Ein-/Ausblenden (mindestens AUDIO_MIN_FADE_MS; über AUDIO_DB_FADE_MS in dB)
    int32_t fromQ15; // PLAY: Einblenden beginnt bei diesem Anteil der Lautstärke (0 = Stille)
};

static const SystemSettings* s_settings = nullptr;
static QueueHandle_t s_queue = nullptr;
static i2s_chan_handle_t s_tx = nullptr;
static int16_t* s_buf = nullptr;            // Mono-Block (Klang bzw. Opus, 16 Bit), nur während eines Tons angelegt
// Ausgabe an den Verstärker in 32 Bit je Kanal (L, R, L, R …): Die Lautstärke wird erst hier verrechnet. In 16 Bit
// blieben bei leiser Einstellung nur wenige Bit übrig — ausklingende Töne (Handpan) klangen körnig/klirrend
// (Störabstand in leisen Stellen ≈ 45 dB bei Stufe 5, ≈ 10 dB bei Stufe 1; gemessen am Rechner 07.12.2026).
// Abtastrate zum Verstärker: 48 kHz. Der MAX98357A unterstützt 24 kHz laut Datenblatt NICHT (nur 8, 16, 32, 44,1,
// 48, 88,2, 96 kHz) — mit 24 kHz klangen tonale Klänge (Handpan) verzerrt und scheppernd. Gerechnet wird weiter mit
// 24 kHz, writeBlock verdoppelt (lib/lamp_logic/src/audio_upsample.cpp).
#define AUDIO_OUT_RATE (AUDIO_SAMPLE_RATE * 2)
#define AUDIO_OUT_FRAMES (AUDIO_FRAMES * 2) // Ausgangsproben je 10-ms-Block
static int32_t* s_out = nullptr;
#define AUDIO_OUT_BYTES (AUDIO_OUT_FRAMES * 2 * sizeof(int32_t))
static int32_t s_mix[AUDIO_FRAMES]; // Block nach Lautstärke und Ansage, 24 kHz, Q30 (nur Audio-/Opus-Task)
static Upsampler s_upsampler;       // Verlauf des Hochrechnens über Blockgrenzen
static volatile bool s_running = false;     // I²S läuft (Ton oder Ausklingen)
static volatile uint8_t s_sound = SOUND_OFF;
static volatile uint32_t s_underruns = 0;
static bool s_hwmLogged = false;
static const esp_partition_t* s_packPart = nullptr; // Ansage-Bereich, nullptr = fehlt (alte Partitionstabelle)

// DMA-Puffer lief leer, bevor neue Proben kamen (Interrupt: nur zählen)
static bool IRAM_ATTR onSendQueueOverflow(i2s_chan_handle_t, i2s_event_data_t*, void*) {
    s_underruns = s_underruns + 1;
    return false; // kein Task aufgeweckt
}

// Setzt G5–G7 auf Ausgang LOW: ohne Takt ist der MAX98357A stumm, kein Rauschen auf offenen Leitungen
static void pinsLow() {
    const uint8_t pins[] = {PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DIN};
    for(uint8_t p : pins) {
        pinMode(p, OUTPUT);
        digitalWrite(p, LOW);
    }
}

// Legt Puffer und I²S-Kanal an, lädt Stille vor (kein Unterlauf beim Start) und startet die Takte
static bool startI2s() {
    s_buf = (int16_t*)malloc(AUDIO_FRAMES * sizeof(int16_t));
    s_out = (int32_t*)malloc(AUDIO_OUT_BYTES);
    if(s_buf == nullptr || s_out == nullptr) {
        free(s_buf);
        free(s_out);
        s_buf = nullptr;
        s_out = nullptr;
        return false;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = AUDIO_DMA_DESC;
    cc.dma_frame_num = AUDIO_OUT_FRAMES;
    cc.auto_clear = true; // bei Unterlauf Nullen senden statt den alten Block zu wiederholen
    if(i2s_new_channel(&cc, &s_tx, nullptr) != ESP_OK) {
        free(s_buf);
        free(s_out);
        s_buf = nullptr;
        s_out = nullptr;
        s_tx = nullptr;
        return false;
    }
    i2s_std_config_t sc = {};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_OUT_RATE);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    sc.gpio_cfg.bclk = (gpio_num_t)PIN_I2S_BCLK;
    sc.gpio_cfg.ws = (gpio_num_t)PIN_I2S_LRC;
    sc.gpio_cfg.dout = (gpio_num_t)PIN_I2S_DIN;
    sc.gpio_cfg.din = I2S_GPIO_UNUSED;
    i2s_event_callbacks_t cbs = {};
    cbs.on_send_q_ovf = onSendQueueOverflow;
    if(i2s_channel_init_std_mode(s_tx, &sc) != ESP_OK || i2s_channel_register_event_callback(s_tx, &cbs, nullptr) != ESP_OK) {
        i2s_del_channel(s_tx);
        s_tx = nullptr;
        free(s_buf);
        free(s_out);
        s_buf = nullptr;
        s_out = nullptr;
        return false;
    }
    // Alle DMA-Puffer mit Stille füllen, bevor die Takte laufen (sonst zählte der Start als Unterlauf)
    memset(s_out, 0, AUDIO_OUT_BYTES);
    s_upsampler = Upsampler{}; // Verlauf: Stille
    size_t loaded = AUDIO_OUT_BYTES;
    for(int i = 0; i < AUDIO_DMA_DESC && loaded == AUDIO_OUT_BYTES; i++)
        i2s_channel_preload_data(s_tx, s_out, AUDIO_OUT_BYTES, &loaded);
    i2s_channel_enable(s_tx);
    return true;
}

// Schaltet I²S ab, gibt Kanal und Puffer frei und legt die Pins auf LOW
static void stopI2s() {
    if(s_tx != nullptr) {
        i2s_channel_disable(s_tx);
        i2s_del_channel(s_tx);
        s_tx = nullptr;
    }
    free(s_buf);
    free(s_out);
    s_buf = nullptr;
    s_out = nullptr;
    pinsLow();
}

// Soll-Lautstärke für Klang und Ansagen (Q15, mit Grenze), geschrieben von audioSetLevel (loop), gelesen im
// Audio-Task; 32-Bit-Zugriffe sind auf dem ESP32-C3 unteilbar
static volatile int32_t s_soundLevel = 0;
static volatile int32_t s_voiceLevel = 0;
static volatile bool s_voiceFixed = false; // Ansage ohne die Blende des Klangs (Rückmeldung, audioSetLevel)

void audioSetLevel(int32_t soundQ15, int32_t voiceQ15, bool voiceFixed) {
    s_soundLevel = soundQ15;
    s_voiceLevel = voiceQ15;
    s_voiceFixed = voiceFixed;
}

// Millisekunden → Proben (mindestens AUDIO_MIN_FADE_MS)
static uint32_t fadeSamples(uint32_t ms) {
    if(ms < AUDIO_MIN_FADE_MS)
        ms = AUDIO_MIN_FADE_MS;
    return (uint32_t)(((uint64_t)ms * AUDIO_SAMPLE_RATE) / 1000);
}

// Blende über ms starten: kurz linear, lang (Wecker, Gute Nacht) gleichmäßig in dB
static void startFade(Fade& f, int32_t from, int32_t to, uint32_t ms) {
    if(ms > AUDIO_DB_FADE_MS)
        fadeStartDb(f, from, to, fadeSamples(ms));
    else
        fadeStart(f, from, to, fadeSamples(ms));
}

// Schreibt einen Block: die Mono-Proben in s_buf (16 Bit) werden mit der Verstärkung multipliziert (innerhalb des
// Blocks linear von gainStart nach gainEnd, Q15 — kein „Zippern“ bei Blenden), die Ansage-Proben (clip, darf nullptr
// sein) mit clipGain dazugemischt, auf 48 kHz verdoppelt und als 32-Bit-Stereo (L = R) nach s_out geschrieben. Das
// Produkt 16 Bit · Q15 passt ohne Rundung in 31 Bit — so geht bei leiser Lautstärke keine Auflösung verloren.
static void writeBlock(int32_t gainStart, int32_t gainEnd, const int16_t* clip = nullptr, int32_t clipGain = 0) {
    const int32_t diff = gainEnd - gainStart;
    const int32_t LIMIT = 0x3FFFFFFF; // ±2^30: nach dem Verdoppeln voller 32-Bit-Bereich
    for(int i = 0; i < AUDIO_FRAMES; i++) {
        const int32_t g = gainStart + diff * i / AUDIO_FRAMES;
        int32_t v = (int32_t)s_buf[i] * g; // Q30
        if(clip != nullptr) {
            const int32_t c = (int32_t)clip[i] * clipGain;
            v = (v > 0 && c > LIMIT - v) ? LIMIT : ((v < 0 && c < -LIMIT - v) ? -LIMIT : v + c); // ohne Überlauf
        }
        s_mix[i] = v > LIMIT ? LIMIT : (v < -LIMIT ? -LIMIT : v);
    }
    // 24 → 48 kHz in die erste Hälfte von s_out, dann rückwärts zu Stereo auseinanderziehen (rückwärts, damit keine
    // noch ungelesene Probe überschrieben wird); · 2 → voller 32-Bit-Bereich
    upsample2(s_upsampler, s_mix, AUDIO_FRAMES, s_out);
    for(int i = AUDIO_OUT_FRAMES - 1; i >= 0; i--) {
        const int32_t v = s_out[i] * 2;
        s_out[2 * i] = v;
        s_out[2 * i + 1] = v;
    }
    size_t written = 0;
    i2s_channel_write(s_tx, s_out, AUDIO_OUT_BYTES, &written, portMAX_DELAY);
}

static void startClips(); // weiter unten (Decoder-Task der Ansagen)

// Holt die Ansage-Proben für einen Block nach s_clipBlock (fehlende = Stille). Liefert false, wenn keine Ansage
// (mehr) läuft — dann ist der Puffer freigegeben und s_clipActive false.
static bool takeClipBlock() {
    if(!s_clipActive)
        return false;
    size_t got = 0;
    if(!s_clipAbort)
        got = xStreamBufferReceive(s_clipStream, s_clipBlock, sizeof(s_clipBlock), 0);
    else
        while(xStreamBufferReceive(s_clipStream, s_clipBlock, sizeof(s_clipBlock), 0) > 0) {
        } // abbrechen: Rest verwerfen, damit der Decoder-Task nicht beim Senden hängt
    if(got < sizeof(s_clipBlock))
        memset((uint8_t*)s_clipBlock + got, 0, sizeof(s_clipBlock) - got);
    // Ende: Decoder fertig und alles abgespielt
    if(s_clipDecoded && (s_clipAbort || (got == 0 && xStreamBufferIsEmpty(s_clipStream)))) {
        vStreamBufferDelete(s_clipStream);
        s_clipStream = nullptr;
        s_clipActive = false;
        s_clipAbort = false;
        serialPrint("Audio: Ansage zu Ende");
        return false;
    }
    return true;
}

// Spielt einen Klang, bis STOP kommt und ausgeblendet ist (ein neues PLAY wechselt den Klang ohne Pause), und mischt
// Ansagen dazu. sound = SOUND_OFF: nur Ansage (Stille als Hintergrund), endet mit ihr.
// Verstärkung = Lautstärke (Verlauf `level`, gleitet bei Änderung über 300 ms) · Blende (`env`, Ein-/Ausblenden) ·
// Absenkung während einer Ansage (`duck`). Die Ansage bekommt Ansage-Lautstärke (`voice`, gleitet ebenso) · Blende
// (ohne Klang oder bei einer Rückmelde-Ansage, s_voiceFixed: nur die Ansage-Lautstärke).
static void playLoop(uint8_t sound, uint32_t fadeInMs, int32_t fromQ15) {
    uint32_t seenUnderruns = s_underruns; // Unterläufe einzeln loggen (mit Zeitpunkt, zum Eingrenzen der Ursache)
    SynthState st;
    synthInit(st, sound, esp_random()); // vor dem I²S-Start: alles, was Zeit kostet, bevor der DMA-Vorrat läuft
    if(!startI2s()) {
        serialPrint("Audio: I2S-Start fehlgeschlagen");
        s_clipPending = false;
        return;
    }
    s_sound = sound;
    Fade level, voice, env, duck;
    const int32_t startLevel = s_soundLevel;
    fadeStart(level, startLevel, startLevel, 0);
    fadeStart(voice, s_voiceLevel, s_voiceLevel, 0);
    int32_t loggedLevel = startLevel; // zuletzt geloggte Lautstärke (Kurven ändern sie laufend: nur größere Sprünge)
    startFade(env, fromQ15, GAIN_FULL_Q15, fadeInMs);
    fadeStart(duck, GAIN_FULL_Q15, GAIN_FULL_Q15, 0);
    bool stopping = sound == SOUND_OFF; // reine Ansage: kein Hintergrund, der ausgeblendet werden müsste
    bool ducked = false;
    uint32_t blocks = 0, blockMaxUs = 0; // Rechenzeit je Block (Klang + Verstärkung), Grenze laut Plan 2 ms
    int64_t lastWrite = esp_timer_get_time(); // Ende des letzten i2s_channel_write (Lücke = Task kam nicht dran)
    if(sound != SOUND_OFF)
        serialPrintf("Audio: start sound=%u level=%d", (unsigned)sound, (int)startLevel);
    for(;;) {
        AudioCmd cmd;
        while(xQueueReceive(s_queue, &cmd, 0) == pdTRUE) {
            if(cmd.type == AUDIO_CMD_STOP) {
                if(cmd.sound != 0 && s_clipActive)
                    s_clipAbort = true;
                // erstes STOP, oder ein kürzeres während eines langen Ausblendens (Gute Nacht → Licht aus)
                if(!stopping || fadeSamples(cmd.fadeMs) < env.total - env.done) {
                    stopping = true;
                    startFade(env, fadeValue(env), 0, cmd.fadeMs);
                }
            } else if(cmd.type == AUDIO_CMD_CLIPS) {
                // Auftrag liegt in s_clipJob; gestartet wird unten
            } else if(cmd.type == AUDIO_CMD_PLAY) { // anderer Klang: neu einblenden, gleich weiter
                synthInit(st, cmd.sound, esp_random());
                s_sound = cmd.sound;
                stopping = false;
                startFade(env, cmd.fromQ15, GAIN_FULL_Q15, cmd.fadeMs);
                serialPrintf("Audio: start sound=%u", (unsigned)cmd.sound);
            }
        }
        if(s_clipPending && !s_clipActive)
            startClips();
        const int32_t target = s_soundLevel;
        if(target != level.to) {
            fadeStart(level, fadeValue(level), target, fadeSamples(AUDIO_LEVEL_CHANGE_MS));
            const int32_t d = target - loggedLevel;
            if((d < 0 ? -d : d) * 8 > loggedLevel || (target == 0) != (loggedLevel == 0)) { // ≥ 1 dB oder still
                serialPrintf("Audio: level %d", (int)target);
                loggedLevel = target;
            }
        }
        const int32_t voiceTarget = s_voiceLevel;
        if(voiceTarget != voice.to)
            fadeStart(voice, fadeValue(voice), voiceTarget, fadeSamples(AUDIO_LEVEL_CHANGE_MS));
        // Hintergrund während einer Ansage absenken, danach zurück
        if(s_clipActive != ducked) {
            ducked = s_clipActive;
            fadeStart(duck, fadeValue(duck), ducked ? AUDIO_DUCK_Q15 : GAIN_FULL_Q15, fadeSamples(AUDIO_DUCK_MS));
        }
        const int32_t lv = fadeValue(level);
        const int32_t vv = fadeNext(voice, AUDIO_FRAMES); // Ansage: ein Wert je Block genügt
        const int32_t envNow = fadeValue(env); // für die Ansage: so laut wie der Klang (vor der Absenkung)
        const int32_t gStart = (((lv * fadeValue(env)) >> 15) * fadeValue(duck)) >> 15;
        const int32_t gEnd = (((fadeNext(level, AUDIO_FRAMES) * fadeNext(env, AUDIO_FRAMES)) >> 15)
                              * fadeNext(duck, AUDIO_FRAMES)) >> 15;
        const bool bgDone = stopping && fadeDone(env); // Hintergrund ist still (oder gab es nie)
        if(bgDone && s_sound != SOUND_OFF)
            s_sound = SOUND_OFF; // frei für einen neuen Klang, auch wenn die Ansage noch spricht
        const int64_t t0 = esp_timer_get_time();
        if(bgDone)
            memset(s_buf, 0, AUDIO_FRAMES * sizeof(int16_t));
        else
            synthRender(st, s_buf, AUDIO_FRAMES);
        const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
        blockMaxUs = us > blockMaxUs ? us : blockMaxUs;
        if(++blocks >= AUDIO_BLOCK_LOG_BLOCKS) {
            serialPrintf("Audio: Block max %u us in 60 s, Unterlaeufe %u", (unsigned)blockMaxUs, (unsigned)s_underruns);
            blocks = 0;
            blockMaxUs = 0;
        }
        const bool clip = takeClipBlock();
        const int64_t beforeWrite = esp_timer_get_time();
        const int32_t clipGain = (s_sound == SOUND_OFF || s_voiceFixed) ? vv : (vv * envNow) >> 15;
        writeBlock(gStart, gEnd, clip ? s_clipBlock : nullptr, clipGain);
        // Normal liegen ≈ 10 ms zwischen zwei Schreibvorgängen (der Write blockiert, bis Platz ist). Viel mehr
        // heißt: Der Task kam nicht dran (andere Tasks mit höherer Priorität, Flash-Zugriff) — ab 80 ms läuft der
        // DMA-Vorrat leer. Beides loggen, damit sich Aussetzer einer Ursache zuordnen lassen.
        const uint32_t gapMs = (uint32_t)((beforeWrite - lastWrite) / 1000); // erster Block: seit synthInit
        lastWrite = esp_timer_get_time();
        if(gapMs > 40)
            serialPrintf("Audio: %u ms nicht drangekommen", (unsigned)gapMs);
        if(s_underruns != seenUnderruns) {
            serialPrintf("Audio: Unterlauf (%u seit Start)", (unsigned)s_underruns);
            seenUnderruns = s_underruns;
        }
        if(bgDone && !s_clipActive && !s_clipPending)
            break;
    }
    // 100 ms Stille, damit der letzte Block vollständig ausgespielt ist, dann aus
    for(int i = 0; i < AUDIO_STOP_SILENCE_BLOCKS; i++) {
        memset(s_buf, 0, AUDIO_FRAMES * sizeof(int16_t));
        writeBlock(0, 0);
    }
    stopI2s();
    s_sound = SOUND_OFF;
    serialPrint("Audio: stop");
    if(!s_hwmLogged) { // einmal: wie viel Stack der Task wirklich braucht (Größe AUDIO_TASK_STACK)
        s_hwmLogged = true;
        serialPrintf("Audio: Stack frei %u von %u Byte", (unsigned)uxTaskGetStackHighWaterMark(nullptr),
                     (unsigned)AUDIO_TASK_STACK);
    }
}

#ifdef AUDIO_HAS_OPUS_TEST
static TaskHandle_t s_audioTaskHandle = nullptr;

// Opus-Prototyp (P4.1): dekodiert den eingebauten Testclip Paket für Paket und spielt ihn ab. Misst Rechenzeit je
// Paket, kleinsten freien Heap und Stack-Bedarf und loggt sie am Ende. STOP aus der Queue bricht ab.
static void opusTestTask(void*) {
    const int64_t tStart = esp_timer_get_time();
    const uint32_t underrunsBefore = s_underruns;
    uint32_t heapMin = ESP.getFreeHeap();
    const int decSize = opus_decoder_get_size(1);
    OpusDecoder* dec = (OpusDecoder*)malloc(decSize);
    if(dec == nullptr || opus_decoder_init(dec, AUDIO_SAMPLE_RATE, 1) != OPUS_OK || !startI2s()) {
        serialPrintf("Audio: Opus-Start fehlgeschlagen (Decoder %d Byte)", decSize);
        free(dec);
        xTaskNotifyGive(s_audioTaskHandle);
        vTaskDelete(nullptr);
        return;
    }
    s_sound = SOUND_OFF;
    serialPrintf("Audio: Opus-Test start (%d Pakete, Decoder %d Byte)", OPUS_TEST_PACKETS, decSize);
    int16_t pcm[OPUS_MAX_FRAME];
    const int32_t gain = s_voiceLevel; // Prototyp: Ansage-Lautstärke, ohne Blende
    int skip = OPUS_TEST_PRESKIP_48K / 2; // pre-skip ist in 48-kHz-Proben angegeben, wir dekodieren mit 24 kHz
    int fill = 0;                          // Proben, die schon in s_buf (erste Hälfte, mono) stehen
    uint32_t offset = 0;
    int64_t decSum = 0, decMax = 0;
    int errors = 0;
    for(int p = 0; p < OPUS_TEST_PACKETS; p++) {
        AudioCmd cmd;
        if(xQueuePeek(s_queue, &cmd, 0) == pdTRUE && cmd.type == AUDIO_CMD_STOP) {
            xQueueReceive(s_queue, &cmd, 0);
            break;
        }
        const int64_t t0 = esp_timer_get_time();
        const int n = opus_decode(dec, OPUS_TEST_DATA + offset, OPUS_TEST_LENS[p], pcm, OPUS_MAX_FRAME, 0);
        const int64_t dt = esp_timer_get_time() - t0;
        offset += OPUS_TEST_LENS[p];
        decSum += dt;
        if(dt > decMax)
            decMax = dt;
        const uint32_t heapNow = ESP.getFreeHeap();
        if(heapNow < heapMin)
            heapMin = heapNow;
        if(n < 0) {
            errors++;
            continue;
        }
        // Dekodierte Proben in 10-ms-Blöcke (AUDIO_FRAMES) füllen und ausgeben; pre-skip am Anfang verwerfen
        for(int i = 0; i < n; i++) {
            if(skip > 0) {
                skip--;
                continue;
            }
            s_buf[fill++] = pcm[i];
            if(fill == AUDIO_FRAMES) {
                writeBlock(gain, gain);
                fill = 0;
            }
        }
    }
    if(fill > 0) { // Rest des letzten Blocks mit Stille auffüllen
        memset(s_buf + fill, 0, (AUDIO_FRAMES - fill) * sizeof(int16_t));
        writeBlock(gain, gain);
    }
    for(int i = 0; i < AUDIO_STOP_SILENCE_BLOCKS; i++) {
        memset(s_buf, 0, AUDIO_FRAMES * sizeof(int16_t));
        writeBlock(0, 0);
    }
    stopI2s();
    free(dec);
    serialPrintf("Audio: Opus-Test fertig in %u ms: Dekodieren je Paket avg %u us, max %u us; Fehler %d; "
                 "Unterlaeufe %u; Heap frei min %u; Stack frei %u von %u",
                 (unsigned)((esp_timer_get_time() - tStart) / 1000), (unsigned)(decSum / OPUS_TEST_PACKETS),
                 (unsigned)decMax, errors, (unsigned)(s_underruns - underrunsBefore), (unsigned)heapMin,
                 (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)OPUS_TASK_STACK);
    xTaskNotifyGive(s_audioTaskHandle);
    vTaskDelete(nullptr);
}

// Startet den Opus-Test-Task und wartet, bis er fertig ist (I²S gehört solange ihm)
static void runOpusTest() {
    s_audioTaskHandle = xTaskGetCurrentTaskHandle();
    if(xTaskCreate(opusTestTask, "opus", OPUS_TASK_STACK, nullptr, AUDIO_TASK_PRIO, nullptr) != pdPASS) {
        serialPrint("Audio: Opus-Task konnte nicht starten (zu wenig Speicher)");
        return;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}
#endif

// Schreibt n Proben in den Stream-Puffer der Ansage; wartet, solange er voll ist. false bei Abbruch.
static bool clipSend(const int16_t* pcm, int n) {
    const uint8_t* p = (const uint8_t*)pcm;
    size_t left = (size_t)n * sizeof(int16_t);
    while(left > 0) {
        if(s_clipAbort)
            return false;
        const size_t sent = xStreamBufferSend(s_clipStream, p, left, pdMS_TO_TICKS(50));
        p += sent;
        left -= sent;
    }
    return true;
}

// Decoder-Task einer Ansage: Opus-Pakete aller Bausteine in EINEN Puffer laden (höchstens 16 KB, kein Flash-Zugriff
// während der Wiedergabe), dekodieren, mit dem Faktor des Bausteins verstärken und in den Stream-Puffer schreiben;
// zwischen den Bausteinen 80 ms Stille. Eigener Task mit großem Stack (der Decoder legt Zwischenwerte als VLAs auf
// den Stack), danach alles frei.
static void clipTask(void*) {
    const ClipJob job = s_clipJob;
    uint32_t total = 0;
    uint8_t used = 0;
    for(uint8_t i = 0; i < job.count; i++) {
        if(total + job.ranges[i].length > AUDIO_CLIP_BUFFER_MAX) {
            serialPrintf("Audio: Ansage gekuerzt (%u von %u Bausteinen, Puffer %u Byte)", (unsigned)used,
                         (unsigned)job.count, (unsigned)AUDIO_CLIP_BUFFER_MAX);
            break;
        }
        total += job.ranges[i].length;
        used++;
    }
    uint8_t* data = total > 0 ? (uint8_t*)malloc(total) : nullptr;
    const int decSize = opus_decoder_get_size(1);
    OpusDecoder* dec = (OpusDecoder*)malloc(decSize);
    bool ok = data != nullptr && dec != nullptr && s_packPart != nullptr
              && opus_decoder_init(dec, AUDIO_SAMPLE_RATE, 1) == OPUS_OK;
    uint32_t pos = 0;
    for(uint8_t i = 0; ok && i < used; i++) {
        ok = esp_partition_read(s_packPart, job.ranges[i].offset, data + pos, job.ranges[i].length) == ESP_OK;
        pos += job.ranges[i].length;
    }
    if(!ok)
        serialPrintf("Audio: Ansage-Start fehlgeschlagen (Puffer %u, Decoder %d Byte, Heap %u)", (unsigned)total,
                     decSize, (unsigned)ESP.getFreeHeap());
    else
        serialPrintf("Audio: Ansage %u Bausteine, %u Byte", (unsigned)used, (unsigned)total);
    int16_t pcm[OPUS_MAX_FRAME];
    uint32_t ramp = 0;  // Proben seit Beginn (erste 10 ms einblenden: kein Knacken)
    uint8_t part = 0;
    pos = 0;
    while(ok && pos + 2 <= total && !s_clipAbort) {
        const uint16_t len = (uint16_t)(data[pos] | (data[pos + 1] << 8));
        pos += 2;
        if(len == 0) { // Ende eines Bausteins: Pause vor dem nächsten (in Stücken, pcm fasst nur 60 ms)
            if(++part >= used)
                break;
            memset(pcm, 0, sizeof(pcm));
            int gap = AUDIO_SAMPLE_RATE * AUDIO_CLIP_GAP_MS / 1000;
            while(gap > 0 && ok) {
                const int n = gap < OPUS_MAX_FRAME ? gap : OPUS_MAX_FRAME;
                ok = clipSend(pcm, n);
                gap -= n;
            }
            continue;
        }
        if(pos + len > total)
            break;
        const int n = opus_decode(dec, data + pos, len, pcm, OPUS_MAX_FRAME, 0);
        pos += len;
        if(n <= 0)
            continue;
        const int32_t vq = job.ranges[part].volumeQ12;
        for(int i = 0; i < n; i++) {
            int32_t v = ((int32_t)pcm[i] * vq) >> 12;
            if(ramp < AUDIO_FRAMES)
                v = v * (int32_t)ramp++ / AUDIO_FRAMES;
            pcm[i] = (int16_t)(v > 32767 ? 32767 : (v < -32767 ? -32767 : v));
        }
        ok = clipSend(pcm, n);
    }
    free(data);
    free(dec);
    serialPrintf("Audio: Ansage dekodiert%s, Stack frei %u", s_clipAbort ? " (abgebrochen)" : "",
                 (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    s_clipDecoded = true;
    vTaskDelete(nullptr);
}

// Startet die wartende Ansage (Aufruf nur aus dem Audio-Task): Stream-Puffer und Decoder-Task anlegen
static void startClips() {
    s_clipPending = false;
    s_clipAbort = false;
    s_clipDecoded = false;
    s_clipStream = xStreamBufferCreate(AUDIO_CLIP_STREAM_BYTES, 1);
    if(s_clipStream == nullptr) {
        serialPrint("Audio: Ansage-Puffer fehlt (zu wenig Speicher)");
        return;
    }
    s_clipActive = true;
    if(xTaskCreate(clipTask, "clip", OPUS_TASK_STACK, nullptr, AUDIO_TASK_PRIO, nullptr) != pdPASS) {
        serialPrint("Audio: Clip-Task konnte nicht starten (zu wenig Speicher)");
        s_clipDecoded = true; // nichts kommt: takeClipBlock gibt den Puffer frei
    }
}

// Audio-Task: wartet auf PLAY (Klang) oder CLIPS (Ansage ohne Klang) und spielt, bis beides vorbei ist; STOP ohne
// laufenden Ton wird ignoriert
static void audioTask(void*) {
    for(;;) {
        AudioCmd cmd;
        if(xQueueReceive(s_queue, &cmd, portMAX_DELAY) != pdTRUE)
            continue;
#ifdef AUDIO_HAS_OPUS_TEST
        if(cmd.type == AUDIO_CMD_OPUS_TEST) {
            runOpusTest();
            if(uxQueueMessagesWaiting(s_queue) == 0)
                s_running = false;
            continue;
        }
#endif
        if(cmd.type == AUDIO_CMD_PLAY)
            playLoop(cmd.sound, cmd.fadeMs, cmd.fromQ15);
        else if(cmd.type == AUDIO_CMD_CLIPS && s_clipPending)
            playLoop(SOUND_OFF, 0, 0);
        if(uxQueueMessagesWaiting(s_queue) == 0 && !s_clipPending)
            s_running = false; // sonst wartet schon der nächste Befehl (audioPlay hat s_running gesetzt)
    }
}

void initAudio(const SystemSettings* settings) {
    s_settings = settings;
    // Lautstärke bis zum ersten audioSetLevel: die der Szenen
    s_soundLevel = levelQ15(settings->volume, settings->speaker4Ohm, settings->speakerPower);
    s_voiceLevel = limitQ15(voiceGainQ15(volumeQ15(settings->volume), settings->voiceBoost), settings->speaker4Ohm,
                            settings->speakerPower);
    // Nach Deep Sleep: Hold der Pins lösen (gesetzt in audioPrepareDeepSleep, nur bei eingeschaltetem Lautsprecher)
    if(settings->speakerOn) {
        gpio_hold_dis((gpio_num_t)PIN_I2S_BCLK);
        gpio_hold_dis((gpio_num_t)PIN_I2S_LRC);
        gpio_hold_dis((gpio_num_t)PIN_I2S_DIN);
        pinsLow();
    }
    // Ansage-Bereich suchen (nur die Beschreibung aus der Partitionstabelle, kein RAM für den Inhalt)
    s_packPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, AUDIO_PACK_PARTITION_SUBTYPE, AUDIO_PACK_PARTITION_LABEL);
    if(s_packPart != nullptr)
        serialPrintf("Audio: Ansage-Bereich %u KB ab 0x%x", (unsigned)(s_packPart->size / 1024), (unsigned)s_packPart->address);
    else
        serialPrint("Audio: kein Ansage-Bereich (Partitionstabelle ohne 'audio' — per USB mit Loeschen neu aufspielen)");
    // Tabellen der Klangerzeuger jetzt füllen (≈ 100 ms): beim ersten Ton nach dem Start lief sonst I²S schon, und
    // der DMA-Vorrat (80 ms) lief leer — 7 Unterläufe bei jedem ersten Ton nach dem Booten (gemessen 01.12.2026)
    const int64_t t0 = esp_timer_get_time();
    synthPrepareTables();
    serialPrintf("Audio: Tabellen in %u ms", (unsigned)((esp_timer_get_time() - t0) / 1000));
    s_queue = xQueueCreate(AUDIO_QUEUE_LEN, sizeof(AudioCmd));
    if(s_queue == nullptr || xTaskCreate(audioTask, "audio", AUDIO_TASK_STACK, nullptr, AUDIO_TASK_PRIO, nullptr) != pdPASS)
        serialPrint("Audio: Task konnte nicht starten");
}

bool audioPlay(uint8_t sound, uint32_t fadeInMs, int32_t fromQ15) {
    if(s_queue == nullptr || s_settings == nullptr || s_settings->rdsClockEnabled)
        return false; // RDS an: die Pins gehören dem RDS-Modul
    if(sound == SOUND_OFF || (sound >= SOUND_COUNT && sound != SOUND_CHIME))
        return false;
    AudioCmd cmd = {AUDIO_CMD_PLAY, sound, fadeInMs, fromQ15};
    s_running = true; // sofort „beschäftigt“, auch bevor der Task den Befehl abholt (kein Deep Sleep dazwischen)
    if(xQueueSend(s_queue, &cmd, 0) != pdTRUE)
        return false;
    return true;
}

bool audioPlayClips(const AudioClipRange* ranges, uint8_t count) {
    if(s_queue == nullptr || s_settings == nullptr || s_settings->rdsClockEnabled || s_packPart == nullptr)
        return false;
    if(count == 0 || count > AUDIO_CLIP_MAX || s_clipPending || s_clipActive)
        return false;
    for(uint8_t i = 0; i < count; i++)
        s_clipJob.ranges[i] = ranges[i];
    s_clipJob.count = count;
    s_clipPending = true;
    AudioCmd cmd = {AUDIO_CMD_CLIPS, SOUND_OFF, 0};
    s_running = true;
    if(xQueueSend(s_queue, &cmd, 0) != pdTRUE) {
        s_clipPending = false;
        return false;
    }
    return true;
}

bool isSpeechPlaying() {
    return s_clipPending || s_clipActive;
}

bool audioOpusTest() {
#ifdef AUDIO_HAS_OPUS_TEST
    if(s_queue == nullptr || s_settings == nullptr || s_settings->rdsClockEnabled || s_running)
        return false; // RDS an oder schon ein Ton: Prototyp spielt nur allein
    AudioCmd cmd = {AUDIO_CMD_OPUS_TEST, SOUND_OFF, 0};
    s_running = true;
    if(xQueueSend(s_queue, &cmd, 0) != pdTRUE) {
        s_running = false;
        return false;
    }
    return true;
#else
    return false;
#endif
}

void audioStop(uint32_t fadeOutMs, bool alsoSpeech) {
    if(s_queue == nullptr || !s_running)
        return;
    AudioCmd cmd = {AUDIO_CMD_STOP, (uint8_t)(alsoSpeech ? 1 : 0), fadeOutMs};
    xQueueSend(s_queue, &cmd, 0);
}

bool isAudioBusy() {
    return s_running;
}

uint8_t audioCurrentSound() {
    return s_sound;
}

uint32_t audioPackPartitionSize() {
    return s_packPart != nullptr ? s_packPart->size : 0;
}

uint32_t audioUnderruns() {
    return s_underruns;
}

void audioPrepareDeepSleep() {
    if(s_settings == nullptr || !s_settings->speakerOn)
        return;
    audioStop(0);
    for(int i = 0; i < 50 && s_running; i++) // höchstens 500 ms auf das Ausklingen warten
        delay(10);
    const uint8_t pins[] = {PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DIN};
    for(uint8_t p : pins) {
        pinMode(p, OUTPUT);
        digitalWrite(p, LOW);
        gpio_hold_en((gpio_num_t)p); // Pegel im Deep Sleep einfrieren (gilt mit gpio_deep_sleep_hold_en)
    }
}
