// Klangerzeuger des Lautsprechers — Implementierung (siehe audio_synth.h)
// Nur Ganzzahl-/Festkomma-Rechnung im Tonpfad; Gleitkomma einmalig beim Füllen der Tabelle und der Phasenschritte.
#include "audio_synth.h"
#include <math.h>

// Eine Sinusschwingung in 256 Schritten, Q15 (Amplitude 32767)
static int16_t SINE[256];
static bool s_sineReady = false;

// --- Sanfter Ton (SOUND_CHIME) ---
// Grundton C5 und Oberton eine Oktave höher (30 %), Anschlag alle 4 s, Abklingen mit Zeitkonstante 1 s.
static const double CHIME_F1 = 523.25;
static const double CHIME_F2 = 1046.5;
static const int32_t CHIME_A1 = 23000; // Anteil Grundton (Q15)
static const int32_t CHIME_A2 = 7000;  // Anteil Oberton (Q15); zusammen ≈ −3 dBFS Spitze
static const uint32_t CHIME_PERIOD = 4 * AUDIO_SAMPLE_RATE; // neu anschlagen nach 4 s
static const int32_t ENV_FULL = 0x7FFFFFFF;                // Hüllkurve voll (Q31)
// Abklingfaktor je Probe als Q31: exp(−1 / (1 s · 24000)). Q15 reicht dafür nicht (der Faktor läge so nah an 1,
// dass er auf 32767/32768 rundet und der Ton nach ≈ 75 ms verklänge) — daher Q31 mit 64-Bit-Produkt.
static const int32_t CHIME_DECAY_Q31 = 2147394171;

// Phasenschritt für eine Frequenz: eine Schwingung = 2^32
static uint32_t phaseInc(double f) {
    return (uint32_t)(f * 4294967296.0 / AUDIO_SAMPLE_RATE);
}

// --- Zufall und Hilfsfunktionen ---

// Nächste Zufallszahl (xorshift32)
static uint32_t nextRandom(SynthState& s) {
    uint32_t x = s.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s.rng = x;
    return x;
}

// Weißes Rauschen ±4096 (gleichverteilt)
static int32_t white4096(SynthState& s) {
    return (int32_t)(nextRandom(s) >> 19) - 4096;
}

// Weißes Rauschen ±32768 (gleichverteilt)
static int32_t whiteFull(SynthState& s) {
    return (int32_t)(nextRandom(s) >> 16) - 32768;
}

// Tiefpass erster Ordnung: y nähert sich x mit Faktor a (Q15, größer = heller)
static int32_t lowpass(int32_t& y, int32_t x, int32_t a) {
    y += (int32_t)(((int64_t)(x - y) * a) >> 15);
    return y;
}

// Anzahl der Null-Bits am Ende (x ≠ 0)
static int trailingZeros(uint32_t x) {
    int n = 0;
    while((x & 1u) == 0) {
        x >>= 1;
        n++;
    }
    return n;
}

// Neue Periode einer Welle: 7–13 s
static void newWavePeriod(SynthState& s, SynthWave& w) {
    const uint32_t samples = 7u * AUDIO_SAMPLE_RATE + nextRandom(s) % (6u * AUDIO_SAMPLE_RATE);
    w.inc = 0xFFFFFFFFu / samples;
}

void synthInit(SynthState& s, uint8_t sound, uint32_t seed) {
    if(!s_sineReady) {
        for(int i = 0; i < 256; i++)
            SINE[i] = (int16_t)lround(32767.0 * sin(2.0 * M_PI * i / 256.0));
        s_sineReady = true;
    }
    s = SynthState{};
    s.sound = sound;
    s.rng = seed != 0 ? seed : 1; // 0 wäre ein Fixpunkt eines Xorshift-Generators
    if(sound == SOUND_CHIME) {
        s.inc1 = phaseInc(CHIME_F1);
        s.inc2 = phaseInc(CHIME_F2);
        s.env = ENV_FULL;
    } else if(sound == SOUND_WAVES) {
        // zwei Wellen mit eigener Periode, B versetzt, damit sie nicht gleichzeitig anschwellen
        for(SynthWave& w : s.waves)
            newWavePeriod(s, w);
        s.waves[1].phase = 0x80000000u;
    }
}

// Begrenzt auf den 16-Bit-Bereich (±32767, symmetrisch)
static int16_t clamp16(int32_t v) {
    if(v > 32767)
        return 32767;
    if(v < -32767)
        return -32767;
    return (int16_t)v;
}

// Eine Probe des Sanften Tons; schreitet Phasen und Hüllkurve fort
static int16_t chimeSample(SynthState& s) {
    if(s.sampleCount >= CHIME_PERIOD) { // neu anschlagen
        s.sampleCount = 0;
        s.env = ENV_FULL;
    }
    const int32_t sin1 = SINE[s.phase1 >> 24]; // Tabellenindex = oberste 8 Bit der Phase
    const int32_t sin2 = SINE[s.phase2 >> 24];
    s.phase1 += s.inc1;
    s.phase2 += s.inc2;
    const int32_t mix = (sin1 * CHIME_A1 + sin2 * CHIME_A2) >> 15; // ±30000
    const int32_t out = (int32_t)(((int64_t)mix * s.env) >> 31);
    s.env = (int32_t)(((int64_t)s.env * CHIME_DECAY_Q31) >> 31);
    s.sampleCount++;
    return clamp16(out);
}

// --- Rauschen (SOUND_PINK_NOISE) ---
// Voss-McCartney: 8 Zeilen weißes Rauschen, Zeile k wird alle 2^(k+1) Proben neu ausgewürfelt (die Zeile mit der
// Nummer der Null-Bits am Ende des Zählers); Summe + weißer Anteil fällt mit ≈ 3 dB je Oktave ab (rosa).
// 9 Quellen à ±4096 → RMS ≈ 7000 (≈ −13 dBFS), Spitzen über ±32767 extrem selten.
static int32_t pinkValue(SynthState& s) {
    s.pinkCount++;
    if(s.pinkCount != 0) {
        const int k = trailingZeros(s.pinkCount);
        if(k < SYNTH_PINK_ROWS) {
            const int32_t v = white4096(s);
            s.pinkSum += v - s.pinkRows[k];
            s.pinkRows[k] = v;
        }
    }
    return s.pinkSum + white4096(s);
}

// --- Wellen (SOUND_WAVES) ---
static const int32_t WAVE_LP_LOW = 600;    // Tiefpass im Tal (dumpf, ≈ 70 Hz)
static const int32_t WAVE_LP_HIGH = 6000;  // Tiefpass am Kamm (hell, ≈ 700 Hz)
static const int32_t WAVE_SPRAY = 4915;    // Anteil Gischt (0,15 · Q15)
static const int32_t WAVE_GAIN = 3;        // Verstärkung der Summe (Pegel siehe Test synth_noise_levels)

// Eine Probe einer Welle: braunes Rauschen, dessen Tiefpass mit der Hüllkurve heller wird, plus Gischt am Kamm
static int32_t waveSample(SynthState& s, SynthWave& w) {
    const uint32_t before = w.phase;
    w.phase += w.inc;
    if(w.phase < before) // Periode zu Ende: neue Länge auswürfeln
        newWavePeriod(s, w);
    // Hüllkurve (1 − cos)/2 aus der Sinustabelle (cos = Sinus um eine Viertelperiode versetzt), dann quadriert
    const int32_t cosv = SINE[(uint8_t)((w.phase >> 24) + 64)];
    int32_t env = (32767 - cosv) >> 1;
    env = (env * env) >> 15;
    // braunes Grundrauschen
    w.brown += whiteFull(s) >> 5;
    w.brown -= w.brown >> 7;
    if(w.brown > 32767)
        w.brown = 32767;
    if(w.brown < -32767)
        w.brown = -32767;
    const int32_t a = WAVE_LP_LOW + (((WAVE_LP_HIGH - WAVE_LP_LOW) * env) >> 15);
    const int32_t low = lowpass(w.low, w.brown, a);
    // Gischt: weißes Rauschen minus Tiefpass (= Hochpass) · env⁴ · 0,15
    const int32_t noise = whiteFull(s);
    const int32_t high = noise - lowpass(w.sprayLp, noise, a);
    const int32_t env4 = (env * env) >> 15;
    const int32_t spray = (int32_t)(((int64_t)high * env4 >> 15) * WAVE_SPRAY >> 15);
    // tief · (0,25 + 0,75 · env) + Gischt
    const int32_t body = (int32_t)(((int64_t)low * (8192 + ((24576 * env) >> 15))) >> 15);
    return body + spray;
}

// --- Regen (SOUND_RAIN) ---
static const int32_t RAIN_LP = 9000;          // Tiefpass über dem Rosa-Rauschen
static const int32_t RAIN_BED = 19661;        // Anteil Rauschteppich (0,6 · Q15)
static const int32_t DROP_START = 20000;      // Anfangslautstärke eines Tropfens (Q15)
static const int32_t DROP_DECAY = 32604;      // je Probe · 0,995 → ≈ 8 ms
static const int32_t DROP_LP = 20000;         // Tiefpass eines Tropfens
static const uint32_t DROP_CHANCE = 960;      // je Probe 1 : 960 → ≈ 25 Tropfen je Sekunde

// Eine Probe Regen: gedämpftes Rosa-Rauschen plus einzelne Tropfen
static int32_t rainSample(SynthState& s) {
    const int32_t bed = (lowpass(s.rainLp, pinkValue(s), RAIN_LP) * RAIN_BED) >> 15;
    if(nextRandom(s) % DROP_CHANCE == 0) {
        for(SynthDrop& d : s.drops) {
            if(d.env == 0) { // freier Platz; sind alle belegt, fällt der Tropfen aus
                d.env = DROP_START;
                d.lp = 0;
                break;
            }
        }
    }
    int32_t drops = 0;
    for(SynthDrop& d : s.drops) {
        if(d.env == 0)
            continue;
        drops += lowpass(d.lp, (int32_t)(((int64_t)whiteFull(s) * d.env) >> 15), DROP_LP);
        d.env = (d.env * DROP_DECAY) >> 15;
        if(d.env < 16)
            d.env = 0;
    }
    return bed + drops;
}

void synthRender(SynthState& s, int16_t* out, int n) {
    for(int i = 0; i < n; i++) {
        switch(s.sound) {
        case SOUND_CHIME:
            out[i] = chimeSample(s);
            break;
        case SOUND_PINK_NOISE:
            out[i] = clamp16(pinkValue(s));
            break;
        case SOUND_WAVES:
            // A + B je 50 %
            out[i] = clamp16(((waveSample(s, s.waves[0]) + waveSample(s, s.waves[1])) >> 1) * WAVE_GAIN);
            break;
        case SOUND_RAIN:
            out[i] = clamp16(rainSample(s));
            break;
        default:
            out[i] = 0;
            break;
        }
    }
}
