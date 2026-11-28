// Lautsprecher — Implementierung (siehe audio.h)
// Ein eigener FreeRTOS-Task rechnet 10-ms-Blöcke (240 Proben) und schreibt sie per I²S an den MAX98357A.
// i2s_channel_write() blockiert, bis im DMA-Puffer Platz ist — das gibt den Takt vor. Der DMA-Vorrat (8 × 240
// Frames = 80 ms) überbrückt kurze Blockaden anderer Tasks (NVS-Schreiben, WLAN). I²S, Puffer und Pins gibt es nur,
// solange ein Ton läuft; danach sind G5–G7 Ausgang LOW (ohne Takte bleibt der Verstärker stumm).
#include "audio.h"
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <driver/gpio.h>
#include <esp_random.h>
#include "audio_synth.h"
#include "debug_utils.h"
#include "pins.h"

#define AUDIO_FRAMES 240          // Proben je Block = 10 ms bei 24 kHz
#define AUDIO_DMA_DESC 8          // DMA-Puffer à AUDIO_FRAMES → 80 ms Vorrat
#define AUDIO_STOP_SILENCE_BLOCKS 10 // 100 ms Stille vor dem Abschalten (kein Knacken durch abgeschnittene Welle)
#define AUDIO_TASK_STACK 3072
#define AUDIO_TASK_PRIO 4         // über loop() (1), unter WLAN/lwIP
#define AUDIO_QUEUE_LEN 4
// Feste Lautstärke bis P1.4: Stufe 3 = −16 dB → 32768 · 10^(−16/20) ≈ 5193 (Q15)
#define AUDIO_FIXED_GAIN_Q15 5193

enum AudioCmdType : uint8_t { AUDIO_CMD_PLAY, AUDIO_CMD_STOP };
struct AudioCmd {
    uint8_t type;   // AudioCmdType
    uint8_t sound;  // nur PLAY
    uint16_t fadeMs; // Ein-/Ausblenden (ab P1.4)
};

static const SystemSettings* s_settings = nullptr;
static QueueHandle_t s_queue = nullptr;
static i2s_chan_handle_t s_tx = nullptr;
static int16_t* s_buf = nullptr;            // Stereo-Block (L, R, L, R …), nur während eines Tons angelegt
static volatile bool s_running = false;     // I²S läuft (Ton oder Ausklingen)
static volatile uint8_t s_sound = SOUND_OFF;
static volatile uint32_t s_underruns = 0;
static bool s_hwmLogged = false;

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
    s_buf = (int16_t*)malloc(AUDIO_FRAMES * 2 * sizeof(int16_t));
    if(s_buf == nullptr)
        return false;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = AUDIO_DMA_DESC;
    cc.dma_frame_num = AUDIO_FRAMES;
    cc.auto_clear = true; // bei Unterlauf Nullen senden statt den alten Block zu wiederholen
    if(i2s_new_channel(&cc, &s_tx, nullptr) != ESP_OK) {
        free(s_buf);
        s_buf = nullptr;
        s_tx = nullptr;
        return false;
    }
    i2s_std_config_t sc = {};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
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
        s_buf = nullptr;
        return false;
    }
    // Alle DMA-Puffer mit Stille füllen, bevor die Takte laufen (sonst zählte der Start als Unterlauf)
    memset(s_buf, 0, AUDIO_FRAMES * 2 * sizeof(int16_t));
    size_t loaded = AUDIO_FRAMES * 2 * sizeof(int16_t);
    for(int i = 0; i < AUDIO_DMA_DESC && loaded == AUDIO_FRAMES * 2 * sizeof(int16_t); i++)
        i2s_channel_preload_data(s_tx, s_buf, AUDIO_FRAMES * 2 * sizeof(int16_t), &loaded);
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
    s_buf = nullptr;
    pinsLow();
}

// Schreibt einen Block: Mono-Proben stehen in der ersten Hälfte von s_buf, werden mit der Lautstärke multipliziert
// und rückwärts zu Stereo (L = R) auseinandergezogen — rückwärts, damit keine noch ungelesene Probe überschrieben wird
static void writeBlock(int32_t gainQ15) {
    for(int i = AUDIO_FRAMES - 1; i >= 0; i--) {
        const int16_t v = (int16_t)(((int32_t)s_buf[i] * gainQ15) >> 15);
        s_buf[2 * i] = v;
        s_buf[2 * i + 1] = v;
    }
    size_t written = 0;
    i2s_channel_write(s_tx, s_buf, AUDIO_FRAMES * 2 * sizeof(int16_t), &written, portMAX_DELAY);
}

// Spielt einen Klang, bis STOP kommt (ein neues PLAY wechselt den Klang ohne Pause)
static void playLoop(uint8_t sound) {
    if(!startI2s()) {
        serialPrint("Audio: I2S-Start fehlgeschlagen");
        s_running = false;
        return;
    }
    SynthState st;
    synthInit(st, sound, esp_random());
    s_sound = sound;
    serialPrintf("Audio: start sound=%u", (unsigned)sound);
    for(;;) {
        AudioCmd cmd;
        bool stop = false;
        while(xQueueReceive(s_queue, &cmd, 0) == pdTRUE) {
            if(cmd.type == AUDIO_CMD_STOP) {
                stop = true;
                break;
            }
            synthInit(st, cmd.sound, esp_random()); // anderer Klang: gleich weiter
            s_sound = cmd.sound;
            serialPrintf("Audio: start sound=%u", (unsigned)cmd.sound);
        }
        if(stop)
            break;
        synthRender(st, s_buf, AUDIO_FRAMES);
        writeBlock(AUDIO_FIXED_GAIN_Q15);
    }
    // 100 ms Stille, damit der letzte Block vollständig ausgespielt ist, dann aus
    for(int i = 0; i < AUDIO_STOP_SILENCE_BLOCKS; i++) {
        memset(s_buf, 0, AUDIO_FRAMES * sizeof(int16_t));
        writeBlock(0);
    }
    stopI2s();
    s_sound = SOUND_OFF;
    s_running = false;
    serialPrint("Audio: stop");
    if(!s_hwmLogged) { // einmal: wie viel Stack der Task wirklich braucht (Größe AUDIO_TASK_STACK)
        s_hwmLogged = true;
        serialPrintf("Audio: Stack frei %u von %u Byte", (unsigned)uxTaskGetStackHighWaterMark(nullptr),
                     (unsigned)AUDIO_TASK_STACK);
    }
}

// Audio-Task: wartet auf PLAY und spielt dann bis STOP; STOP ohne laufenden Ton wird ignoriert
static void audioTask(void*) {
    for(;;) {
        AudioCmd cmd;
        if(xQueueReceive(s_queue, &cmd, portMAX_DELAY) != pdTRUE)
            continue;
        if(cmd.type == AUDIO_CMD_PLAY)
            playLoop(cmd.sound);
        else if(uxQueueMessagesWaiting(s_queue) == 0)
            s_running = false; // STOP ohne Ton (z. B. OTA-Start): nichts zu tun
    }
}

void initAudio(const SystemSettings* settings) {
    s_settings = settings;
    // Nach Deep Sleep: Hold der Pins lösen (gesetzt in audioPrepareDeepSleep, nur bei eingeschaltetem Lautsprecher)
    if(settings->speakerOn) {
        gpio_hold_dis((gpio_num_t)PIN_I2S_BCLK);
        gpio_hold_dis((gpio_num_t)PIN_I2S_LRC);
        gpio_hold_dis((gpio_num_t)PIN_I2S_DIN);
        pinsLow();
    }
    s_queue = xQueueCreate(AUDIO_QUEUE_LEN, sizeof(AudioCmd));
    if(s_queue == nullptr || xTaskCreate(audioTask, "audio", AUDIO_TASK_STACK, nullptr, AUDIO_TASK_PRIO, nullptr) != pdPASS)
        serialPrint("Audio: Task konnte nicht starten");
}

bool audioPlay(uint8_t sound, uint16_t fadeInMs) {
    if(s_queue == nullptr || s_settings == nullptr || s_settings->rdsClockEnabled)
        return false; // RDS an: die Pins gehören dem RDS-Modul
    if(sound == SOUND_OFF || sound >= SOUND_COUNT)
        return false;
    AudioCmd cmd = {AUDIO_CMD_PLAY, sound, fadeInMs};
    s_running = true; // sofort „beschäftigt“, auch bevor der Task den Befehl abholt (kein Deep Sleep dazwischen)
    if(xQueueSend(s_queue, &cmd, 0) != pdTRUE)
        return false;
    return true;
}

void audioStop(uint16_t fadeOutMs) {
    if(s_queue == nullptr || !s_running)
        return;
    AudioCmd cmd = {AUDIO_CMD_STOP, SOUND_OFF, fadeOutMs};
    xQueueSend(s_queue, &cmd, 0);
}

bool isAudioBusy() {
    return s_running;
}

uint8_t audioCurrentSound() {
    return s_sound;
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
