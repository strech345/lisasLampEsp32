// Klangerzeuger des Lautsprechers — Implementierung (siehe audio_synth.h)
// Nur Ganzzahl-/Festkomma-Rechnung im Tonpfad; Gleitkomma einmalig beim Füllen der Tabelle und der Phasenschritte.
#include "audio_synth.h"
#include <math.h>

// Eine Sinusschwingung in 2048 Schritten, Q15 (Amplitude 32767). 256 Schritte erzeugten bei klaren hohen Tönen
// (Handpan) hörbare Nebentöne (≈ −48 dB); 2048 → ≈ −66 dB bei gleicher Rechenzeit, 4 KB RAM.
#define SINE_BITS 11
#define SINE_SIZE (1 << SINE_BITS)
#define SINE_AT(phase) SINE[(phase) >> (32 - SINE_BITS)] // Tabellenwert zur 32-Bit-Phase
static int16_t SINE[SINE_SIZE];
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

// --- Handpan (SOUND_HANDPAN) ---
// Tonleiter D-Kurd: Ding D3, dann A3 B♭3 C4 D4 E4 F4 G4 A4. Teiltöne wie bei einer gestimmten Handpan: Grundton,
// Oktave (0,5 Hz verstimmt gedoppelt → leichtes Schweben) und Duodezime; Anteile je Ton in s_panWeight.
#define PAN_NOTES 9
static const double PAN_SCALE_HZ[PAN_NOTES] = {146.83, 220.00, 233.08, 261.63, 293.66, 329.63, 349.23, 392.00, 440.00};
static const double PAN_TAU_S[3] = {2.8, 1.8, 0.9}; // Nachklang Grundton, Oktave, Duodezime
static uint32_t s_panInc[PAN_NOTES][4];             // Phasenschritte je Ton, einmal berechnet
static int32_t s_panWeight[PAN_NOTES][3];           // Anteile Grundton/Oktave/Duodezime je Ton (Q15), einmal berechnet
static int32_t s_panDecay8[3];                      // Abklingfaktor je 8 Proben (Q31)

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

// Tiefpass erster Ordnung: y nähert sich x mit Faktor a (Q15, größer = heller).
// In 32 Bit (der ESP32-C3 rechnet 64-Bit-Produkte in Software, das kostete bei den Wellen ≈ 1,8 ms je Block):
// alle Aufrufe haben a ≤ 16383 und |x|, |y| ≤ 65535 → |x − y| · a < 2^31.
static int32_t lowpass(int32_t& y, int32_t x, int32_t a) {
    y += ((x - y) * a) >> 15;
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

// Zufallszahl im Bereich [lo, lo + span)
static uint32_t randomRange(SynthState& s, uint32_t lo, uint32_t span) {
    return lo + nextRandom(s) % span;
}

// Neue Periode einer Welle: mittlere Länge ±10 %, Stärke 75–100 % — die Phase läuft ohne Sprung weiter
static void newWavePeriod(SynthState& s, SynthWave& w) {
    const uint32_t spread = w.baseSamples / 5; // ±10 %
    w.inc = 0xFFFFFFFFu / randomRange(s, w.baseSamples - spread / 2, spread);
    w.amp = (int32_t)randomRange(s, 24576, 8192);
}

// Nächster Donner nach lo … lo + span Sekunden: Spitze 45–100 %, Anschwellen 0,6–1,8 s, Abklingen 2,5–5 s
static void scheduleThunder(SynthState& s, uint32_t loSec, uint32_t spanSec) {
    SynthThunder& t = s.thunder;
    t.wait = randomRange(s, loSec * AUDIO_SAMPLE_RATE, spanSec * AUDIO_SAMPLE_RATE);
    t.target = (int64_t)randomRange(s, 966367641u, 1181116006u); // 0,45 … 1,0 · 2^31
    t.attack = t.target / (int64_t)randomRange(s, AUDIO_SAMPLE_RATE * 6 / 10, AUDIO_SAMPLE_RATE * 12 / 10);
}

void synthPrepareTables() {
    if(s_sineReady)
        return;
    for(int i = 0; i < SINE_SIZE; i++)
        SINE[i] = (int16_t)lround(32767.0 * sin(2.0 * M_PI * i / SINE_SIZE));
    for(int n = 0; n < PAN_NOTES; n++) {
        const double f = PAN_SCALE_HZ[n];
        s_panInc[n][0] = phaseInc(f);
        s_panInc[n][1] = phaseInc(2.0 * f);
        s_panInc[n][2] = phaseInc(2.0 * f + 0.5);
        s_panInc[n][3] = phaseInc(3.0 * f);
        // Kleine Lautsprecher klirren bei tiefen reinen Tönen (gehört: D3–C4 verzerrt, C5 sauber). Deshalb den
        // Grundton unter ≈ 400 Hz zurücknehmen (Ding 147 Hz → 15 %) und die Oktave dafür betonen — das Ohr
        // ergänzt den Grundton aus Oktave und Duodezime (Residualton), die Tonhöhe bleibt.
        double fund = (f - 110.0) / 280.0;
        fund = fund < 0.15 ? 0.15 : (fund > 1.0 ? 1.0 : fund);
        s_panWeight[n][0] = (int32_t)(32767.0 * fund);
        s_panWeight[n][1] = (int32_t)(32767.0 * (0.6 + 0.35 * (1.0 - fund)));
        s_panWeight[n][2] = (int32_t)(32767.0 * 0.18);
    }
    for(int k = 0; k < 3; k++)
        s_panDecay8[k] = (int32_t)(2147483647.0 * exp(-8.0 / (PAN_TAU_S[k] * AUDIO_SAMPLE_RATE)));
    s_sineReady = true;
}

static void initModal(SynthState& s); // weiter unten (angeschlagene Instrumente)

void synthInit(SynthState& s, uint8_t sound, uint32_t seed) {
    synthPrepareTables(); // nur beim ersten Mal teuer (≈ 100 ms Gleitkomma), deshalb schon in initAudio()
    s = SynthState{};
    s.sound = sound;
    s.rng = seed != 0 ? seed : 1; // 0 wäre ein Fixpunkt eines Xorshift-Generators
    if(sound == SOUND_CHIME) {
        s.inc1 = phaseInc(CHIME_F1);
        s.inc2 = phaseInc(CHIME_F2);
        s.env = ENV_FULL;
    } else if(sound == SOUND_WAVES) {
        // Hauptwelle ≈ 10 s, dazu eine schwächere Nebenwelle ≈ 14 s für Abwechslung (beide ±10 %)
        s.waves[0].baseSamples = 10u * AUDIO_SAMPLE_RATE;
        s.waves[1].baseSamples = 14u * AUDIO_SAMPLE_RATE;
        for(SynthWave& w : s.waves)
            newWavePeriod(s, w);
        s.waves[0].phase = 0x40000000u; // Start im Anschwellen, nicht im Tal
        s.waves[1].phase = 0xA0000000u;
    } else if(sound == SOUND_STORM) {
        // Abklingen 2,5 … 5 s je Donner: einmal hier mit Gleitkomma (nur beim Start, nicht im Tonpfad)
        const double tau = 2.5 + 2.5 * (nextRandom(s) % 1000) / 1000.0;
        s.thunder.decayQ31 = (int32_t)(2147483647.0 * exp(-1.0 / (tau * AUDIO_SAMPLE_RATE)));
        scheduleThunder(s, 2, 3); // erster Donner nach 2–5 s, damit man ihn beim Probehören (20 s) hört
    } else if(sound == SOUND_HANDPAN) {
        s.pan.beat = AUDIO_SAMPLE_RATE * 60 / randomRange(s, 60, 13); // 60–72 Schläge je Minute
        s.pan.wait = AUDIO_SAMPLE_RATE / 2;                           // erster Ton nach 0,5 s
        s.pan.note = (uint8_t)randomRange(s, 3, 3);
    } else if(sound == SOUND_WIND) {
        s.wind.gust = 9830; // Start mit leichtem Wind (0,3)
        s.wind.gustTarget = 9830;
    } else if(sound == SOUND_BOWL || sound == SOUND_KALIMBA || sound == SOUND_CHIMES) {
        initModal(s);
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
    const int32_t sin1 = SINE_AT(s.phase1); // Tabellenindex = oberste Bits der Phase
    const int32_t sin2 = SINE_AT(s.phase2);
    s.phase1 += s.inc1;
    s.phase2 += s.inc2;
    const int32_t mix = (sin1 * CHIME_A1 + sin2 * CHIME_A2) >> 15; // ±30000
    const int32_t out = (int32_t)(((int64_t)mix * s.env) >> 31);
    s.env = (int32_t)(((int64_t)s.env * CHIME_DECAY_Q31) >> 31);
    s.sampleCount++;
    return clamp16(out);
}

// --- Rosa Rauschen (Grundlage für Regen) ---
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
// Gleichmäßiger Puls wie Brandung: Die Hüllkurve (1 − cos)/2 hebt nur an, die Lautstärke fällt im Tal nie unter
// 40 % (immer leises Rauschen), am Kamm wird das Rauschen heller und etwas Gischt kommt dazu.
static const int32_t WAVE_FLOOR = 13107;   // Lautstärke im Tal (0,4 · Q15)
static const int32_t WAVE_LP_LOW = 1500;   // Tiefpass im Tal (≈ 175 Hz, dumpf, auf kleinen Lautsprechern hörbar)
static const int32_t WAVE_LP_HIGH = 7000;  // Tiefpass am Kamm (≈ 850 Hz)
static const int32_t WAVE_SPRAY = 2621;    // Anteil Gischt (0,08 · Q15, sanft)
static const int32_t WAVE_MAIN = 24576;    // Anteil Hauptwelle (0,75)
static const int32_t WAVE_SIDE = 11469;    // Anteil Nebenwelle (0,35)
static const int32_t WAVE_GAIN_X4 = 11;    // Verstärkung der Summe 11/4 (Pegel siehe Test synth_noise_levels)

// Sinustabelle mit linearer Zwischenrechnung (glatte Hüllkurve auch bei 10 s Periode)
static int32_t sineSmooth(uint32_t phase) {
    const uint32_t i = phase >> (32 - SINE_BITS);
    const int32_t a = SINE[i];
    const int32_t b = SINE[(i + 1) & (SINE_SIZE - 1)];
    const int32_t frac = (int32_t)((phase >> (16 - SINE_BITS)) & 0xFFFF); // nächste 16 Bit der Phase
    return a + (((b - a) * frac) >> 16); // |b − a| ≤ 101 → passt in 32 Bit
}

// Eine Probe einer Welle: braunes Rauschen, das mit der Hüllkurve lauter und heller wird, plus etwas Gischt
static int32_t waveSample(SynthState& s, SynthWave& w) {
    const uint32_t before = w.phase;
    w.phase += w.inc;
    if(w.phase < before) // Periode zu Ende: nächste Welle leicht anders (Phase läuft ohne Sprung weiter)
        newWavePeriod(s, w);
    // Hüllkurve (1 − cos)/2 · Stärke dieser Welle; cos = Sinus um eine Viertelperiode versetzt
    const int32_t env = (((32767 - sineSmooth(w.phase + 0x40000000u)) >> 1) * w.amp) >> 15;
    // braunes Grundrauschen
    w.brown += whiteFull(s) >> 5;
    w.brown -= w.brown >> 7;
    if(w.brown > 32767)
        w.brown = 32767;
    if(w.brown < -32767)
        w.brown = -32767;
    const int32_t a = WAVE_LP_LOW + (((WAVE_LP_HIGH - WAVE_LP_LOW) * env) >> 15);
    const int32_t low = lowpass(w.low2, lowpass(w.low, w.brown, a), a);
    // Gischt: weißes Rauschen minus Tiefpass (= Hochpass) · env³ · 0,08 — nur nahe am Kamm
    const int32_t noise = whiteFull(s);
    const int32_t high = noise - lowpass(w.sprayLp, noise, a);
    const int32_t env3 = (((env * env) >> 15) * env) >> 15;
    const int32_t spray = ((((high >> 1) * env3) >> 14) * WAVE_SPRAY) >> 15; // high ±65536 → halbiert, passt in 32 Bit
    // tief · (0,4 + 0,6 · env) + Gischt
    const int32_t body = (low * (WAVE_FLOOR + (((32767 - WAVE_FLOOR) * env) >> 15))) >> 15;
    return body + spray;
}

// --- Regen (SOUND_RAIN) ---
// Gleichmäßiger, gedämpfter Regen: dunkles Rosa-Rauschen als Teppich plus vereinzelte, weiche Tropfen
// unterschiedlicher Stärke (keine scharfen Klicks).
static const int32_t RAIN_LP = 5000;          // Tiefpass über dem Rosa-Rauschen (≈ 600 Hz, gedämpft)
static const int32_t RAIN_BED = 26214;        // Anteil Rauschteppich (0,8 · Q15)
static const int32_t DROP_MAX = 7000;         // Anfangslautstärke eines Tropfens höchstens (Q15), zufällig 30–100 %
static const int32_t DROP_DECAY = 32440;      // je Probe · 0,99 → ≈ 4 ms
static const int32_t DROP_LP = 7000;          // Tiefpass eines Tropfens (weich)
static const uint32_t DROP_CHANCE = 1600;     // je Probe 1 : 1600 → ≈ 15 Tropfen je Sekunde
static const int32_t RAIN_GAIN_NUM = 3;       // Verstärkung der Summe 3/2 (Pegel siehe Test synth_noise_levels)

// Eine Probe Regen: gedämpftes Rosa-Rauschen plus einzelne Tropfen
static int32_t rainSample(SynthState& s) {
    const int32_t bed = (lowpass(s.rainLp2, lowpass(s.rainLp, pinkValue(s), RAIN_LP), RAIN_LP) * RAIN_BED) >> 15;
    if(nextRandom(s) % DROP_CHANCE == 0) {
        for(SynthDrop& d : s.drops) {
            if(d.env == 0) { // freier Platz; sind alle belegt, fällt der Tropfen aus
                d.env = (int32_t)randomRange(s, DROP_MAX * 3 / 10, DROP_MAX * 7 / 10);
                d.lp = 0;
                break;
            }
        }
    }
    int32_t drops = 0;
    for(SynthDrop& d : s.drops) {
        if(d.env == 0)
            continue;
        drops += lowpass(d.lp, (whiteFull(s) * d.env) >> 15, DROP_LP);
        d.env = (d.env * DROP_DECAY) >> 15;
        if(d.env < 16)
            d.env = 0;
    }
    return ((bed + drops) * RAIN_GAIN_NUM) >> 1;
}

// --- Gewitter (SOUND_STORM) ---
// Regen wie oben plus Donnergrollen alle 15–40 s: rollendes Rauschen, das über ≈ 1 s anschwillt und über einige
// Sekunden abklingt — kein Knall, damit es zum Einschlafen taugt. Das Grollen liegt bei ≈ 150–450 Hz: ein kleiner
// Lautsprecher gibt tiefer fast nichts wieder (mit 140 Hz Tiefpass war der Donner auf der Lampe kaum zu hören).
static const int32_t THUNDER_LP = 3860;   // Tiefpass des Grollens (≈ 450 Hz, zweimal)
static const int32_t THUNDER_HP = 1550;   // abgezogener Tiefpass → Hochpass ≈ 180 Hz (zweimal)
static const int32_t THUNDER_GAIN = 48;   // Lautstärke des Grollens: über 250 Hz ≈ 2,5–3 × Regen-Pegel (+8–10 dB)
static const int32_t RAIN_DUCK = 13107;    // Regen bei vollem Donner um 40 % leiser (Q15)
static const int32_t STORM_KNEE = 22000;   // ab hier weich begrenzt (siehe stormSample)
static const int32_t ROLL_LP = 40;        // sehr langsamer Tiefpass für das Rollen (≈ 5 Hz)

// Eine Probe Gewitter
static int32_t stormSample(SynthState& s) {
    SynthThunder& t = s.thunder;
    int32_t rumble = 0;
    int32_t rain = rainSample(s);
    if(t.wait > 0) {
        if(--t.wait == 0)
            t.env = 0; // Donner beginnt
    } else {
        if(t.attack > 0) { // anschwellen
            t.env += t.attack;
            if(t.env >= t.target) {
                t.env = t.target;
                t.attack = 0;
            }
        } else { // abklingen
            t.env = (t.env * t.decayQ31) >> 31;
            if(t.env < (1 << 24)) // −37 dB, nicht mehr zu hören: nächster Donner nach 15–40 s
                scheduleThunder(s, 15, 25);
        }
        t.brown += whiteFull(s) >> 5;
        t.brown -= t.brown >> 7;
        const int32_t low = lowpass(t.lp2, lowpass(t.lp1, t.brown, THUNDER_LP), THUNDER_LP);
        const int32_t mid = low - lowpass(t.hp, low, THUNDER_HP);
        const int32_t deep = mid - lowpass(t.hp2, mid, THUNDER_HP); // zweimal: Tiefbass deutlich weg
        // Rollen: Lautstärke schwankt langsam zwischen ≈ 50 und 100 %
        const int32_t roll = 16384 + (lowpass(t.roll, whiteFull(s), ROLL_LP) >> 1) * 4;
        const int32_t r = roll < 8192 ? 8192 : (roll > 32767 ? 32767 : roll);
        rumble = (int32_t)(((((int64_t)deep * (int32_t)(t.env >> 16)) >> 15) * r) >> 15) * THUNDER_GAIN;
        // Regen unter dem Donner leiser (bis RAIN_DUCK weniger): Platz zum Übersteuern, Donner tritt hervor
        rain -= (int32_t)(((int64_t)rain * (int32_t)(t.env >> 16) * RAIN_DUCK) >> 30);
    }
    // Weiche Begrenzung statt hart abschneiden: über ±STORM_KNEE nur noch ein Viertel (Donnerspitzen)
    int32_t v = rain + rumble;
    if(v > STORM_KNEE)
        v = STORM_KNEE + ((v - STORM_KNEE) >> 2);
    else if(v < -STORM_KNEE)
        v = -STORM_KNEE + ((v + STORM_KNEE) >> 2);
    return v;
}

// Handpan: Lautstärke eines Tons höchstens; Anteile Grundton, Oktave, Duodezime
static const int32_t PAN_AMP_MAX = 8500;
// Weicher Einsatz 15 ms: die harte Spitze am Tonanfang brachte die (eingerissene) Membran zum Scheppern
static const uint16_t PAN_ATTACK = AUDIO_SAMPLE_RATE * 15 / 1000;
// Hochpass ≈ 200 Hz (erster Ordnung, a = exp(−2π · 200 / 24000) als Q15): tiefe Töne bewegen die Membran am weitesten
// und lassen kleine Lautsprecher klirren; hörbar bleibt die Tonhöhe über Oktave und Duodezime
static const int32_t PAN_HP_A = 31097;

// Höchstens so viele Töne klingen nach; ein weiterer schickt den leisesten in ein kurzes Ausblenden. Vorher wurde er
// hart überschrieben — bei fast jedem Anschlag riss so ein noch hörbarer Ton ab (bis −17 dBFS, gemessen 07.12.2026),
// das klang auf jedem Lautsprecher als Klirren.
static const int PAN_SUSTAIN_MAX = 6;
static const uint16_t PAN_RELEASE = AUDIO_SAMPLE_RATE / 100; // 10 ms Ausblenden einer verdrängten Stimme

// Ist die Stimme frei (verklungen, blendet nicht aus)?
static bool panVoiceFree(const SynthPanVoice& v) {
    return v.env[0] == 0 && v.env[1] == 0 && v.env[2] == 0 && v.release == 0;
}

// Schlägt einen Ton an (Stärke Q31) auf einer freien Stimme; ist keine frei, auf der leisesten ausblendenden (im
// Notfall der leisesten überhaupt). Danach blendet die leiseste nachklingende aus, wenn es mehr als 6 sind.
static void strikePan(SynthHandpan& p, uint8_t note, int32_t strength) {
    SynthPanVoice* v = nullptr;
    for(SynthPanVoice& x : p.voices)
        if(panVoiceFree(x)) {
            v = &x;
            break;
        }
    if(v == nullptr)
        for(SynthPanVoice& x : p.voices)
            if(x.release > 0 && (v == nullptr || x.release < v->release))
                v = &x; // am weitesten ausgeblendet
    if(v == nullptr) {
        v = &p.voices[0];
        for(SynthPanVoice& x : p.voices)
            if(x.env[0] < v->env[0])
                v = &x;
    }
    v->release = 0;
    for(int i = 0; i < 4; i++) {
        v->inc[i] = s_panInc[note][i];
        v->phase[i] = 0; // alle Teiltöne beginnen beim Nulldurchgang: kein Knacken
    }
    for(int k = 0; k < 3; k++) {
        v->env[k] = (int32_t)(((int64_t)strength * s_panWeight[note][k]) >> 15);
        v->amp[k] = 0;
    }
    v->attack = 0;
    // zu viele nachklingende Töne: den leisesten (nicht den neuen) ausblenden
    int sustaining = 0;
    SynthPanVoice* quiet = nullptr;
    for(SynthPanVoice& x : p.voices) {
        if(panVoiceFree(x) || x.release > 0)
            continue;
        sustaining++;
        if(&x != v && (quiet == nullptr || x.amp[0] + x.amp[1] + x.amp[2] < quiet->amp[0] + quiet->amp[1] + quiet->amp[2]))
            quiet = &x;
    }
    if(sustaining > PAN_SUSTAIN_MAX && quiet != nullptr)
        quiet->release = PAN_RELEASE;
}

// Nächster Ton der Melodie: meist ein Schritt, manchmal zwei, selten ein Sprung; der Ding (Ton 0) nur am
// Phrasenanfang. Phrasen aus 4–8 Tönen, dazwischen 2–4 Schläge Pause; ab und zu ein Achtel oder ein Zweiklang.
static void playPanNote(SynthState& s) {
    SynthHandpan& p = s.pan;
    if(p.left == 0) { // Pause zu Ende: neue Phrase, manchmal mit dem Ding darunter
        p.left = (uint8_t)randomRange(s, 4, 5);
        if(nextRandom(s) % 3 == 0)
            strikePan(p, 0, (int32_t)randomRange(s, 751619277u, 322122547u)); // 0,35 … 0,5
    }
    const uint32_t r = nextRandom(s) % 10;
    int step = r < 6 ? 1 : (r < 9 ? 2 : (int)randomRange(s, 3, 3));
    if(nextRandom(s) & 1)
        step = -step;
    int next = p.note + step;
    if(next < 1 || next >= PAN_NOTES) // an den Rändern umkehren
        next = p.note - step;
    if(next < 1)
        next = 1;
    if(next >= PAN_NOTES)
        next = PAN_NOTES - 1;
    p.note = (uint8_t)next;
    strikePan(p, p.note, (int32_t)randomRange(s, 1288490188u, 858993459u)); // 0,6 … 1,0
    if(nextRandom(s) % 6 == 0 && p.note >= 3) // Zweiklang mit der Terz darunter, leiser
        strikePan(p, (uint8_t)(p.note - 2), (int32_t)randomRange(s, 858993459u, 429496730u));
    p.left--;
    const uint32_t humanize = randomRange(s, 0, p.beat / 25 + 1); // nicht ganz maschinengenau
    if(p.left == 0)
        p.wait = p.beat * randomRange(s, 2, 3) + humanize; // Pause nach der Phrase
    else
        p.wait = (nextRandom(s) % 4 == 0 ? p.beat / 2 : p.beat) + humanize;
}

// Eine Probe Handpan
static int32_t handpanSample(SynthState& s) {
    SynthHandpan& p = s.pan;
    if(p.wait > 0)
        p.wait--;
    else
        playPanNote(s);
    const bool update = (p.tick++ & 7) == 0; // Hüllkurven nur alle 8 Proben fortschreiben (64-Bit-Rechnung)
    int32_t sum = 0;
    for(SynthPanVoice& v : p.voices) {
        if(panVoiceFree(v))
            continue;
        if(update) {
            for(int k = 0; k < 3; k++) {
                v.env[k] = (int32_t)(((int64_t)v.env[k] * s_panDecay8[k]) >> 31);
                if(v.env[k] < (1 << 16))
                    v.env[k] = 0;
                v.amp[k] = (int32_t)(((int64_t)v.env[k] * PAN_AMP_MAX) >> 31);
            }
        }
        int32_t att = v.attack < PAN_ATTACK ? (v.attack++ * 32767) / PAN_ATTACK : 32767;
        if(v.release > 0) { // verdrängt: linear ausblenden, danach frei
            att = (att * (int32_t)v.release / PAN_RELEASE);
            if(--v.release == 0)
                v.env[0] = v.env[1] = v.env[2] = 0;
        }
        const int32_t fund = SINE_AT(v.phase[0]);
        const int32_t oct = (SINE_AT(v.phase[1]) + SINE_AT(v.phase[2])) >> 1;
        const int32_t twelfth = SINE_AT(v.phase[3]);
        for(int i = 0; i < 4; i++)
            v.phase[i] += v.inc[i];
        const int32_t mix = ((fund * v.amp[0]) >> 15) + ((oct * v.amp[1]) >> 15) + ((twelfth * v.amp[2]) >> 15);
        sum += (mix * att) >> 15;
    }
    // Hochpass: y = a · (y_alt + x − x_alt)
    p.hpOut = (int32_t)(((int64_t)PAN_HP_A * (p.hpOut + sum - p.hpIn)) >> 15);
    p.hpIn = sum;
    return p.hpOut;
}

// --- Wind in Blättern (SOUND_WIND) ---
// Böen: alle 2–7 s ein neues Ziel (20–100 %), sanft angesteuert. Wind = Rosa-Rauschen durch einen Tiefpass, der in
// Böen heller wird. Blätter = Hochpass-Rauschen, schnell flatternd, stark von der Böe abhängig (rascheln nur im Wind).
static const int32_t GUST_LP = 6;          // Glättung der Böen (≈ 0,7 Hz, langsames An- und Abschwellen)
static const int32_t WIND_LP_CALM = 1500;  // Tiefpass bei Flaute (≈ 175 Hz)
static const int32_t WIND_LP_GUST = 6500;  // Tiefpass in der Böe (≈ 800 Hz)
static const int32_t LEAF_HP = 9000;       // Tiefpass, der vom Rauschen abgezogen wird (Hochpass ≈ 1 kHz)
static const int32_t LEAF_SOFT = 14000;    // Tiefpass über den Blättern (nimmt das Zischen)
static const int32_t FLUTTER_LP = 300;     // Flattern der Blätter (≈ 35 Hz)
static const int32_t LEAF_LEVEL = 16384;   // Anteil Blätter (0,5)

// Eine Probe Wind in Blättern
static int32_t windSample(SynthState& s) {
    SynthWind& w = s.wind;
    if(w.gustWait == 0) {
        w.gustTarget = (int32_t)randomRange(s, 6554, 26214); // 20–100 %
        w.gustWait = randomRange(s, 2u * AUDIO_SAMPLE_RATE, 5u * AUDIO_SAMPLE_RATE);
    } else {
        w.gustWait--;
    }
    w.gust += ((w.gustTarget - w.gust) * GUST_LP) >> 15;
    if(w.gust < 1)
        w.gust = 1;
    const int32_t g = w.gust;              // 0 … 32767
    const int32_t g2 = (g * g) >> 15;
    // Wind: Rosa-Rauschen, in der Böe heller und lauter, nie ganz still (≥ 30 %)
    const int32_t a = WIND_LP_CALM + (((WIND_LP_GUST - WIND_LP_CALM) * g) >> 15);
    const int32_t body = lowpass(w.bodyLp2, lowpass(w.bodyLp, pinkValue(s), a), a);
    const int32_t bodyLevel = 9830 + ((22937 * g) >> 15);
    // Blätter: Hochpass-Rauschen, weich gefiltert, mit schnellem Flattern; Stärke ≈ Böe²
    const int32_t noise = whiteFull(s) >> 1;
    const int32_t leaves = lowpass(w.leafSoft, noise - lowpass(w.leafLp, noise, LEAF_HP), LEAF_SOFT);
    int32_t flut = lowpass(w.flutter, whiteFull(s), FLUTTER_LP) * 6;
    if(flut < 0)
        flut = -flut;
    if(flut > 32767)
        flut = 32767;
    const int32_t leafLevel = (((g2 * flut) >> 15) * LEAF_LEVEL) >> 15;
    return ((body * bodyLevel) >> 15) * 2 + ((leaves * leafLevel) >> 15) * 3;
}

// --- Angeschlagene Instrumente: Klangschale, Kalimba, Windspiel ---
// Gemeinsame „Modal“-Stimme: bis zu 4 Sinus-Teiltöne mit festen Frequenzverhältnissen (bei Schalen und Röhren nicht
// ganzzahlig — das macht den metallischen Klang), jeder klingt mit eigener Zeitkonstante ab. Höchstens 6 Stimmen;
// ist keine frei, blendet die leiseste in 10 ms aus (kein Abreißen, siehe Handpan).

// Ein Instrument: Teiltonverhältnisse, Anteile und Nachklang je Teilton, Einsatz, Ausgangspegel
struct ModalInstrument {
    double ratio[SYNTH_MODE_PARTIALS];
    double weight[SYNTH_MODE_PARTIALS];
    double tauS[SYNTH_MODE_PARTIALS];
    uint16_t attackMs;
    int32_t gainQ15; // Pegel der Summe
};
// Klangschale: Grundton doppelt mit 0,8 Hz Abstand (Schwebung, „Wabern“), dann 2,76 und 5,04 × Grundton
// (gemessene Teiltöne tibetischer Schalen liegen etwa so), langer Nachklang, weicher Filzschlägel
static const ModalInstrument BOWL = {{1.0, 1.0, 2.76, 5.04}, {0.55, 0.45, 0.35, 0.12}, {14.0, 14.0, 6.0, 2.5}, 25, 15000};
static const double BOWL_BEAT_HZ = 0.8;
// Kalimba: Grundton, Zinken-Oberton ≈ 5,6 × (kurz, gibt den „Pling“), etwas 3 × für Wärme
static const ModalInstrument KALIMBA = {{1.0, 5.6, 3.0, 0.0}, {1.0, 0.22, 0.06, 0.0}, {1.3, 0.07, 0.4, 0.0}, 2, 9000};
// Windspiel-Röhre (frei schwingender Stab): 1 : 2,76 : 5,40 : 8,93
static const ModalInstrument CHIME = {{1.0, 2.76, 5.40, 8.93}, {1.0, 0.5, 0.25, 0.1}, {5.0, 2.5, 1.2, 0.6}, 1, 7400};

static const double BOWL_HZ[2] = {220.0, 329.6};                   // zwei Schalen (A3, E4)
static const double KALIMBA_HZ[8] = {523.3, 587.3, 659.3, 784.0, 880.0, 1046.5, 1174.7, 1318.5}; // C-Pentatonik
static const double CHIME_HZ[5] = {587.3, 659.3, 784.0, 880.0, 987.8}; // D E G A H (Pentatonik)

// Instrument zur Klang-Nummer
static const ModalInstrument& modalInstrument(uint8_t sound) {
    return sound == SOUND_BOWL ? BOWL : (sound == SOUND_KALIMBA ? KALIMBA : CHIME);
}

// Ist die Stimme frei?
static bool modeVoiceFree(const SynthModeVoice& v) {
    return v.release == 0 && v.env[0] == 0 && v.env[1] == 0 && v.env[2] == 0 && v.env[3] == 0;
}

// Schlägt einen Ton mit Grundfrequenz f und Stärke (0 … 1) an; Frequenzen und Anteile aus dem Instrument
static void strikeModal(SynthState& s, double f, double strength) {
    SynthModal& m = s.modal;
    const ModalInstrument& ins = modalInstrument(s.sound);
    SynthModeVoice* v = nullptr;
    for(SynthModeVoice& x : m.v)
        if(modeVoiceFree(x)) {
            v = &x;
            break;
        }
    if(v == nullptr) { // keine frei: die leiseste übernehmen, die übrigen bleiben; die leiseste blendet aus
        SynthModeVoice* q = &m.v[0];
        for(SynthModeVoice& x : m.v)
            if(x.release == 0 && x.env[0] < q->env[0])
                q = &x;
        // freie Stimme gibt es nicht: die am weitesten ausgeblendete nehmen, sonst die leiseste hart
        for(SynthModeVoice& x : m.v)
            if(x.release > 0 && (v == nullptr || x.release < v->release))
                v = &x;
        if(v == nullptr)
            v = q;
        else if(q != v)
            q->release = AUDIO_SAMPLE_RATE / 100;
    }
    for(int k = 0; k < SYNTH_MODE_PARTIALS; k++) {
        double fk = f * ins.ratio[k];
        if(s.sound == SOUND_BOWL && k == 1)
            fk = f + BOWL_BEAT_HZ;
        const bool ok = ins.weight[k] > 0 && fk < AUDIO_SAMPLE_RATE * 0.45; // über ≈ 10,8 kHz weglassen
        v->inc[k] = ok ? phaseInc(fk) : 0;
        v->phase[k] = 0;
        v->env[k] = ok ? (int32_t)(2147483647.0 * strength * ins.weight[k]) : 0;
    }
    v->attack = 0;
    v->release = 0;
}

// Kalimba: nächster Ton der Melodie (meist schrittweise in der Pentatonik, Phrasen 3–7 Töne, dann Pause)
static void playKalimbaNote(SynthState& s) {
    SynthModal& m = s.modal;
    if(m.left == 0)
        m.left = (uint8_t)randomRange(s, 3, 5);
    const uint32_t r = nextRandom(s) % 10;
    int step = r < 6 ? 1 : (r < 9 ? 2 : 3);
    if(nextRandom(s) & 1)
        step = -step;
    int next = m.note + step;
    if(next < 0 || next >= 8)
        next = m.note - step;
    next = next < 0 ? 0 : (next > 7 ? 7 : next);
    m.note = (uint8_t)next;
    const double strength = 0.55 + 0.45 * (nextRandom(s) % 1000) / 1000.0;
    strikeModal(s, KALIMBA_HZ[m.note], strength);
    m.pluck = (int32_t)(9000 * strength); // kurzes Zupfgeräusch
    if(nextRandom(s) % 5 == 0 && m.note >= 2) // Zweiklang mit dem Ton zwei Stufen darunter
        strikeModal(s, KALIMBA_HZ[m.note - 2], strength * 0.6);
    m.left--;
    const uint32_t humanize = randomRange(s, 0, m.beat / 20 + 1);
    if(m.left == 0)
        m.wait = m.beat * randomRange(s, 3, 3) + humanize;
    else
        m.wait = (nextRandom(s) % 4 == 0 ? m.beat / 2 : m.beat) + humanize;
}

// Windspiel: Böen steuern, wie oft die Röhren anschlagen — ruhig: bei Flaute etwa alle 15–20 s eine Röhre, in der
// Böe höchstens ≈ 0,7 je Sekunde, nie schneller als alle 0,8 s (vorher bis 3 je Sekunde: „zu viel, zu schnell“)
static const uint32_t CHIME_MIN_GAP = AUDIO_SAMPLE_RATE * 8 / 10;
static void playChime(SynthState& s) {
    SynthModal& m = s.modal;
    const int32_t g = m.gust; // 0 … 32767
    // Anschläge je Sekunde ≈ 0,06 + 0,6 · Böe² → Wartezeit zufällig um den Mittelwert, mindestens 0,8 s
    const double rate = 0.06 + 0.6 * ((double)g / 32767.0) * ((double)g / 32767.0);
    const uint32_t mean = (uint32_t)(AUDIO_SAMPLE_RATE / rate);
    m.wait = randomRange(s, mean / 2, mean + 1);
    if(m.wait < CHIME_MIN_GAP)
        m.wait = CHIME_MIN_GAP;
    uint8_t tube = (uint8_t)(nextRandom(s) % 5);
    if(tube == m.note)
        tube = (uint8_t)((tube + 1 + nextRandom(s) % 4) % 5);
    m.note = tube;
    const double strength = (0.25 + 0.75 * g / 32767.0) * (0.5 + 0.5 * (nextRandom(s) % 1000) / 1000.0);
    strikeModal(s, CHIME_HZ[tube], strength);
}

// Klangschale: alle 12–20 s eine der beiden Schalen, mal kräftiger, mal zarter
static void playBowl(SynthState& s) {
    SynthModal& m = s.modal;
    m.note = (uint8_t)(nextRandom(s) % 3 == 0 ? 1 : 0); // meist die tiefe Schale
    strikeModal(s, BOWL_HZ[m.note], 0.6 + 0.4 * (nextRandom(s) % 1000) / 1000.0);
    m.wait = randomRange(s, 12 * AUDIO_SAMPLE_RATE, 8 * AUDIO_SAMPLE_RATE);
}

// Anfangszustand der angeschlagenen Instrumente (Gleitkomma nur hier, vor dem I²S-Start)
static void initModal(SynthState& s) {
    SynthModal& m = s.modal;
    const ModalInstrument& ins = modalInstrument(s.sound);
    for(int k = 0; k < SYNTH_MODE_PARTIALS; k++)
        m.decay8[k] = ins.tauS[k] > 0 ? (int32_t)(2147483647.0 * exp(-8.0 / (ins.tauS[k] * AUDIO_SAMPLE_RATE))) : 0;
    m.attackLen = (uint16_t)(AUDIO_SAMPLE_RATE * ins.attackMs / 1000 + 1);
    m.beat = AUDIO_SAMPLE_RATE * 60 / randomRange(s, 66, 10); // Kalimba: 66–75 Schläge je Minute
    m.wait = AUDIO_SAMPLE_RATE / 2;                            // erster Anschlag nach 0,5 s
    m.note = (uint8_t)randomRange(s, 2, 3);
    m.gust = m.gustTarget = 13000;
}

// Eine Probe eines angeschlagenen Instruments
static int32_t modalSample(SynthState& s) {
    SynthModal& m = s.modal;
    if(s.sound == SOUND_CHIMES) { // Böen langsam ansteuern (wie Wind im Baum)
        if(m.gustWait == 0) {
            m.gustTarget = (int32_t)randomRange(s, 3000, 29767);
            m.gustWait = randomRange(s, 8 * AUDIO_SAMPLE_RATE, 12 * AUDIO_SAMPLE_RATE); // gemächlich: 8–20 s
        } else {
            m.gustWait--;
        }
        if((m.tick & 63) == 0)
            m.gust += (m.gustTarget - m.gust) >> 6;
    }
    if(m.wait > 0)
        m.wait--;
    else if(s.sound == SOUND_KALIMBA)
        playKalimbaNote(s);
    else if(s.sound == SOUND_BOWL)
        playBowl(s);
    else
        playChime(s);
    const bool update = (m.tick++ & 7) == 0;
    int32_t sum = 0;
    for(SynthModeVoice& v : m.v) {
        if(modeVoiceFree(v))
            continue;
        int32_t att = v.attack < m.attackLen ? (int32_t)v.attack++ * 32767 / m.attackLen : 32767;
        if(v.release > 0) {
            att = att * (int32_t)v.release / (AUDIO_SAMPLE_RATE / 100);
            if(--v.release == 0)
                v.env[0] = v.env[1] = v.env[2] = v.env[3] = 0;
        }
        int32_t mix = 0;
        for(int k = 0; k < SYNTH_MODE_PARTIALS; k++) {
            if(v.env[k] == 0)
                continue;
            if(update) {
                v.env[k] = (int32_t)(((int64_t)v.env[k] * m.decay8[k]) >> 31);
                if(v.env[k] < (1 << 16))
                    v.env[k] = 0;
            }
            mix += (SINE_AT(v.phase[k]) * (v.env[k] >> 16)) >> 15;
            v.phase[k] += v.inc[k];
        }
        sum += (mix * att) >> 15;
    }
    if(s.sound == SOUND_KALIMBA && m.pluck > 0) { // Zupfgeräusch: weißes Rauschen, Tiefpass, ≈ 4 ms
        sum += lowpass(m.pluckLp, (whiteFull(s) * m.pluck) >> 15, 9000);
        m.pluck -= m.pluck >> 6;
        if(m.pluck < 16)
            m.pluck = 0;
    }
    return (sum * modalInstrument(s.sound).gainQ15) >> 15;
}

void synthRender(SynthState& s, int16_t* out, int n) {
    for(int i = 0; i < n; i++) {
        switch(s.sound) {
        case SOUND_CHIME:
            out[i] = chimeSample(s);
            break;
        case SOUND_WAVES: {
            // Hauptwelle 75 %, Nebenwelle 35 %
            const int32_t a = (waveSample(s, s.waves[0]) * WAVE_MAIN) >> 15;
            const int32_t b = (waveSample(s, s.waves[1]) * WAVE_SIDE) >> 15;
            out[i] = clamp16(((a + b) * WAVE_GAIN_X4) >> 2);
            break;
        }
        case SOUND_RAIN:
            out[i] = clamp16(rainSample(s));
            break;
        case SOUND_STORM:
            out[i] = clamp16(stormSample(s));
            break;
        case SOUND_HANDPAN:
            out[i] = clamp16(handpanSample(s));
            break;
        case SOUND_WIND:
            out[i] = clamp16(windSample(s));
            break;
        case SOUND_BOWL:
        case SOUND_KALIMBA:
        case SOUND_CHIMES:
            out[i] = clamp16(modalSample(s));
            break;
        default:
            out[i] = 0;
            break;
        }
    }
}
