// Melodien — Implementierung (siehe audio_melody.h)
// Ein Tokenizer liest den Notentext Zeichen für Zeichen; melodyCheck() läuft damit einmal über den ganzen Text,
// melodyRender() liest beim Spielen immer nur das nächste Ereignis (nichts wird vorab in den RAM übersetzt).
// Klang je Instrument (alle 8 Proben werden die Hüllkurven fortgeschrieben, dazwischen bleiben sie konstant):
//   Spieluhr  Grundton + 2. und 3. Harmonische; die Obertöne klingen schneller ab (0,35 s) als der Grundton (1,2 s)
//   Glocke    2-Operator-FM (Modulator 3,5 × Grundton), Index klingt in 0,45 s ab → heller Anschlag, weicher Nachklang
//   Flöte     Sinus + wenig Oktave, 60 ms Einsatz, hält bis zum Notenende, 80 ms Ausklang
#include "audio_melody.h"
#include "audio_sounds.h"
#include "audio_synth.h"

#define SINE_SHIFT (32 - 11) // Tabelle aus audio_synth (2048 Einträge)

// Phasenschritte der Oktave 8 (C8 … B8, 4186–7902 Hz bei 24 kHz); tiefere Oktaven = halbiert je Oktave
static const uint32_t OCT8_INC[12] = {749115498,  793660223,  840853716,  890853480,  943826385,  999949222,
                                      1059409297, 1122405052, 1189146729, 1259857073, 1334772074, 1414141751};
// Halbtöne der Buchstaben A–G ab C
static const int8_t LETTER_SEMI[7] = {9, 11, 0, 2, 4, 5, 7}; // A B C D E F G

// Abklingfaktoren je 8 Proben (Q31): exp(−8 / (τ · 24000))
static const int32_t MB_FUND_DEC = 2146887208;  // Spieluhr Grundton τ = 1,2 s
static const int32_t MB_OVER_DEC = 2145439399;  // Spieluhr Obertöne τ = 0,35 s
static const int32_t BELL_AMP_DEC = 2147086003; // Glocke Lautstärke τ = 1,8 s
static const int32_t BELL_IDX_DEC = 2145893508; // Glocke Modulationsindex τ = 0,45 s
static const int32_t FLUTE_REL_DEC = 2138554415; // Flöte Ausklang τ = 0,08 s
static const int32_t VOICE_PEAK = 7500 << 15;   // Spitze je Stimme (Q30): 4 Stimmen zusammen < 32767
static const uint16_t CLICK_SAMPLES = 48;       // 2 ms weicher Einsatz (Spieluhr, Glocke) gegen Knacken
static const uint16_t FLUTE_ATTACK = 1440;      // 60 ms Einsatz der Flöte
static const int32_t BELL_INDEX_K = 52153;      // Index 2,5 in Phasen-Einheiten je Q15: 2,5 · 2^32 / 2π / 32767

// --- Tokenizer ---

enum TokType : uint8_t { TOK_END, TOK_NOTE, TOK_REST, TOK_TEMPO, TOK_INSTR, TOK_PAUSE, TOK_ERROR };

struct Token {
    TokType type;
    uint8_t count;      // Töne (Note: 1, Akkord: bis 4)
    uint8_t midi[MELODY_VOICES];
    uint8_t div;        // Länge 1/div
    bool dotted;
    uint16_t value;     // Tempo, Instrument, Pause
    uint16_t at;        // Position (für Fehlermeldungen)
    const char* error;
};

// Lese-Zustand: Position, Grenze und die „wie davor“-Werte
struct Reader {
    const char* t;
    uint16_t max;
    uint16_t pos;
    uint8_t octave;
    uint8_t div;
    bool dotted;
};

// Zeichen an Position p (0 hinter dem Ende)
static char at(const Reader& r, uint16_t p) {
    return p < r.max ? r.t[p] : '\0';
}

// Kleinbuchstabe (nur ASCII)
static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

// Liest eine Zahl ab r.pos; false, wenn keine Ziffer folgt
static bool readNumber(Reader& r, uint16_t& out) {
    if(at(r, r.pos) < '0' || at(r, r.pos) > '9')
        return false;
    uint32_t v = 0;
    while(at(r, r.pos) >= '0' && at(r, r.pos) <= '9') {
        v = v * 10 + (uint32_t)(at(r, r.pos) - '0');
        if(v > 9999)
            v = 9999;
        r.pos++;
    }
    out = (uint16_t)v;
    return true;
}

// Liest eine Note (ohne Länge) ab r.pos → MIDI-Nummer; false + Fehler, wenn keine gültige Note dasteht
static bool readPitch(Reader& r, uint8_t& midi, const char*& err) {
    const char c = lower(at(r, r.pos));
    int semi;
    if(c >= 'a' && c <= 'g')
        semi = LETTER_SEMI[c - 'a'];
    else if(c == 'h')
        semi = 11; // deutsch H = B
    else {
        err = "Note erwartet (A–G)";
        return false;
    }
    r.pos++;
    if(at(r, r.pos) == '#') {
        semi++;
        r.pos++;
    } else if(at(r, r.pos) == 'b') { // direkt hinter dem Buchstaben immer „erniedrigt“ (Noten trennt ein Leerzeichen)
        semi--;
        r.pos++;
    }
    if(at(r, r.pos) >= '0' && at(r, r.pos) <= '9') {
        const uint8_t o = (uint8_t)(at(r, r.pos) - '0');
        r.pos++;
        if(o < 2 || o > 7) {
            err = "Oktave 2–7";
            return false;
        }
        r.octave = o;
    }
    const int m = 12 * (r.octave + 1) + semi;
    if(m < 36 || m > 107) { // C2 … B7
        err = "Ton außerhalb C2–B7";
        return false;
    }
    midi = (uint8_t)m;
    return true;
}

// Liest optional /Länge und Punkt; ohne Angabe gelten die Werte davor
static bool readLength(Reader& r, Token& tok) {
    if(at(r, r.pos) == '/') {
        r.pos++;
        uint16_t d;
        if(!readNumber(r, d) || !(d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32)) {
            tok.error = "Länge /1 /2 /4 /8 /16 oder /32";
            return false;
        }
        r.div = (uint8_t)d;
        r.dotted = false;
        if(at(r, r.pos) == '.') {
            r.dotted = true;
            r.pos++;
        }
    }
    tok.div = r.div;
    tok.dotted = r.dotted;
    return true;
}

// Ist c ein Trennzeichen (Leerzeichen, Zeilenende, Taktstrich)?
static bool isSeparator(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '|' || c == ',';
}

// Vergleicht das Wort ab p (bis zum Trennzeichen) mit w (Kleinbuchstaben); Länge in len
static bool wordIs(const Reader& r, uint16_t p, const char* w, uint16_t& len) {
    uint16_t i = 0;
    while(w[i] != '\0') {
        if(lower(at(r, p + i)) != w[i])
            return false;
        i++;
    }
    const char next = at(r, p + i);
    if(next != '\0' && !isSeparator(next))
        return false;
    len = i;
    return true;
}

// Nächstes Token ab r.pos; bei einem Fehler steht r.pos hinter dem fehlerhaften Wort
static Token nextToken(Reader& r) {
    Token tok = {};
    while(isSeparator(at(r, r.pos)))
        r.pos++;
    tok.at = r.pos;
    const char c = lower(at(r, r.pos));
    if(c == '\0') {
        tok.type = TOK_END;
        return tok;
    }
    // Rest bis zum nächsten Trennzeichen überspringen (nach einem Fehler weiterlesen)
    auto fail = [&](const char* e) {
        tok.type = TOK_ERROR;
        tok.error = e;
        while(at(r, r.pos) != '\0' && !isSeparator(at(r, r.pos)))
            r.pos++;
        return tok;
    };
    if((c == 't' || c == 'i' || c == 'p') && at(r, r.pos + 1) == '=') {
        r.pos += 2;
        if(c == 'i') {
            static const char* const NAMES[] = {"spieluhr", "glocke", "floete", "fl\xc3\xb6te"};
            static const uint8_t KIND[] = {MELODY_MUSICBOX, MELODY_BELL, MELODY_FLUTE, MELODY_FLUTE};
            for(int k = 0; k < 4; k++) {
                uint16_t len;
                if(wordIs(r, r.pos, NAMES[k], len)) {
                    r.pos += len;
                    tok.type = TOK_INSTR;
                    tok.value = KIND[k];
                    return tok;
                }
            }
            return fail("Instrument: spieluhr, glocke oder floete");
        }
        uint16_t v;
        if(!readNumber(r, v))
            return fail(c == 't' ? "Tempo: Zahl 30–240" : "Pause: Zahl 0–60");
        if(c == 't' && (v < 30 || v > 240))
            return fail("Tempo: Zahl 30–240");
        if(c == 'p' && v > 60)
            return fail("Pause: Zahl 0–60");
        tok.type = c == 't' ? TOK_TEMPO : TOK_PAUSE;
        tok.value = v;
        return tok;
    }
    if(c == '.' || c == '-') {
        r.pos++;
        tok.type = TOK_REST;
        if(!readLength(r, tok))
            return fail(tok.error);
        return tok;
    }
    if(c == '[') {
        r.pos++;
        tok.type = TOK_NOTE;
        for(;;) {
            while(isSeparator(at(r, r.pos)) && at(r, r.pos) != '|')
                r.pos++;
            if(at(r, r.pos) == ']') {
                r.pos++;
                break;
            }
            if(at(r, r.pos) == '\0')
                return fail("Akkord ohne ]");
            if(tok.count >= MELODY_VOICES)
                return fail("Akkord: höchstens 4 Töne");
            const char* e = nullptr;
            if(!readPitch(r, tok.midi[tok.count], e))
                return fail(e);
            tok.count++;
        }
        if(tok.count == 0)
            return fail("leerer Akkord");
        if(!readLength(r, tok))
            return fail(tok.error);
        return tok;
    }
    const char* e = nullptr;
    tok.type = TOK_NOTE;
    tok.count = 1;
    if(!readPitch(r, tok.midi[0], e))
        return fail(e);
    if(!readLength(r, tok))
        return fail(tok.error);
    if(at(r, r.pos) != '\0' && !isSeparator(at(r, r.pos)))
        return fail("Leerzeichen zwischen den Noten fehlt");
    return tok;
}

// Proben einer Note der Länge 1/div (punktiert × 1,5) bei whole Proben je ganze Note
static uint32_t noteSamples(uint32_t whole, uint8_t div, bool dotted) {
    const uint32_t s = whole / div;
    return dotted ? s + s / 2 : s;
}

// Proben je ganze Note bei Tempo t (Viertel je Minute)
static uint32_t wholeSamples(uint16_t tempo) {
    return (uint32_t)AUDIO_SAMPLE_RATE * 60u * 4u / tempo;
}

MelodyCheck melodyCheck(const char* text, uint16_t maxLen) {
    MelodyCheck c = {true, 0, nullptr, 0, 0};
    Reader r = {text, maxLen, 0, 4, 4, false};
    uint32_t whole = wholeSamples(90);
    uint64_t samples = 0;
    for(;;) {
        const Token tok = nextToken(r);
        if(tok.type == TOK_END)
            break;
        if(tok.type == TOK_ERROR) {
            c.ok = false;
            c.errorPos = tok.at;
            c.error = tok.error;
            return c;
        }
        if(tok.type == TOK_TEMPO)
            whole = wholeSamples(tok.value);
        if(tok.type == TOK_NOTE || tok.type == TOK_REST)
            samples += noteSamples(whole, tok.div, tok.dotted);
        if(tok.type == TOK_NOTE)
            c.notes++;
    }
    if(c.notes == 0) {
        c.ok = false;
        c.errorPos = r.pos;
        c.error = "keine Noten";
    }
    c.durationMs = (uint32_t)(samples * 1000 / AUDIO_SAMPLE_RATE);
    return c;
}

// --- Spielen ---

// Schlägt einen Ton auf einer freien (sonst der leisesten) Stimme an
static void startVoice(MelodyState& m, uint8_t midi, uint32_t gateSamples) {
    int best = -1;
    int32_t quiet = 0x7FFFFFFF;
    for(int k = 0; k < MELODY_VOICES; k++) {
        const int idx = (m.nextVoice + k) % MELODY_VOICES;
        if(m.v[idx].env == 0) {
            best = idx;
            break;
        }
        if(m.v[idx].env < quiet) {
            quiet = m.v[idx].env;
            best = idx;
        }
    }
    m.nextVoice = (uint8_t)((best + 1) % MELODY_VOICES);
    MelodyVoice& v = m.v[best];
    const uint32_t inc = OCT8_INC[midi % 12] >> (8 - (midi / 12 - 1)); // Oktave = midi / 12 − 1
    v.inc[0] = inc;
    v.instr = m.instr;
    if(m.instr == MELODY_BELL) {
        v.inc[1] = inc * 3 + inc / 2; // Modulator 3,5 × Grundton
        v.inc[2] = 0;
    } else {
        v.inc[1] = inc * 2;
        v.inc[2] = inc * 3;
    }
    // tiefe Töne leiser (kleiner Lautsprecher klirrt): unter C4 (MIDI 60) 60 %
    v.peak = midi < 60 ? VOICE_PEAK / 10 * 6 : VOICE_PEAK;
    v.ph[0] = v.ph[1] = v.ph[2] = 0;
    v.age = 0;
    v.gate = gateSamples;
    if(m.instr == MELODY_FLUTE) {
        v.env = 1; // steigt im Einsatz bis peak
        v.env2 = 0;
    } else {
        v.env = v.peak;
        v.env2 = m.instr == MELODY_BELL ? (1 << 30) : v.peak; // Glocke: Index voll; Spieluhr: Obertöne voll
    }
}

// Liest Ereignisse, bis Zeit vergeht (Note, Pause, Ende); höchstens 64 Tokens je Aufruf
static void step(MelodyState& m) {
    Reader r = {m.text, m.maxLen, m.pos, m.octave, m.div, m.dotted};
    for(int guard = 0; guard < 64 && m.wait == 0; guard++) {
        const Token tok = nextToken(r);
        switch(tok.type) {
        case TOK_END:
            r.pos = 0; // von vorn, nach der Pause (mindestens 0,5 s, auch bei Texten ohne Noten)
            m.wait = m.pause > AUDIO_SAMPLE_RATE / 2 ? m.pause : AUDIO_SAMPLE_RATE / 2;
            break;
        case TOK_TEMPO:
            m.whole = wholeSamples(tok.value);
            break;
        case TOK_INSTR:
            m.instr = (uint8_t)tok.value;
            break;
        case TOK_PAUSE:
            m.pause = (uint32_t)tok.value * AUDIO_SAMPLE_RATE;
            break;
        case TOK_REST:
            m.wait = noteSamples(m.whole, tok.div, tok.dotted);
            break;
        case TOK_NOTE: {
            const uint32_t len = noteSamples(m.whole, tok.div, tok.dotted);
            for(uint8_t k = 0; k < tok.count; k++)
                startVoice(m, tok.midi[k], len - len / 10); // Flöte: 90 % halten, Rest ausklingen
            m.wait = len;
            break;
        }
        case TOK_ERROR:
            break; // überspringen (geprüft wird beim Speichern)
        }
    }
    if(m.wait == 0)
        m.wait = 240; // nur Tempo/Instrument-Angaben ohne Ende: nicht hängen bleiben
    m.pos = r.pos;
    m.octave = r.octave;
    m.div = r.div;
    m.dotted = r.dotted;
}

void melodyInit(MelodyState& m, const char* text, uint16_t maxLen) {
    m = MelodyState{};
    m.text = text;
    m.maxLen = maxLen;
    m.whole = wholeSamples(90);
    m.pause = 3u * AUDIO_SAMPLE_RATE;
    m.instr = MELODY_MUSICBOX;
    m.octave = 4;
    m.div = 4;
    m.wait = AUDIO_SAMPLE_RATE / 4; // erster Ton nach 250 ms (während die Blende beginnt)
}

// Hüllkurven einer Stimme um 8 Proben fortschreiben
static void advanceEnvelope(MelodyVoice& v) {
    if(v.env == 0)
        return;
    switch(v.instr) {
    case MELODY_MUSICBOX:
        v.env = (int32_t)(((int64_t)v.env * MB_FUND_DEC) >> 31);
        v.env2 = (int32_t)(((int64_t)v.env2 * MB_OVER_DEC) >> 31);
        break;
    case MELODY_BELL:
        v.env = (int32_t)(((int64_t)v.env * BELL_AMP_DEC) >> 31);
        v.env2 = (int32_t)(((int64_t)v.env2 * BELL_IDX_DEC) >> 31);
        break;
    default: // Flöte: Einsatz, Halten, Ausklang
        if(v.gate > 0) {
            v.gate = v.gate > 8 ? v.gate - 8 : 0;
            v.env = v.age < FLUTE_ATTACK ? (int32_t)((int64_t)v.peak * v.age / FLUTE_ATTACK) + 1 : v.peak;
            return; // im Einsatz ist env noch klein — nicht als „verklungen“ freigeben
        }
        v.env = (int32_t)(((int64_t)v.env * FLUTE_REL_DEC) >> 31);
        break;
    }
    if(v.env < (1 << 15)) // unter 1/32768 der vollen Lautstärke: Stimme frei
        v.env = 0;
}

// Eine Probe einer Stimme (ohne Hüllkurven-Fortschritt)
static int32_t voiceSample(MelodyVoice& v, const int16_t* sine) {
    int32_t a = v.env >> 15; // Q15
    if(v.age < CLICK_SAMPLES && v.instr != MELODY_FLUTE)
        a = a * v.age / CLICK_SAMPLES;
    if(v.age < 0xFFFF)
        v.age++;
    int32_t s;
    if(v.instr == MELODY_BELL) {
        const int32_t mod = sine[v.ph[1] >> SINE_SHIFT];
        const int32_t idx = v.env2 >> 15; // Q15
        const uint32_t offset = (uint32_t)(((mod * idx) >> 15) * BELL_INDEX_K);
        s = (sine[(v.ph[0] + offset) >> SINE_SHIFT] * a) >> 15;
    } else if(v.instr == MELODY_MUSICBOX) {
        const int32_t over = (sine[v.ph[1] >> SINE_SHIFT] * 11469 + sine[v.ph[2] >> SINE_SHIFT] * 4915) >> 15;
        s = (sine[v.ph[0] >> SINE_SHIFT] * a + over * (v.env2 >> 15)) >> 15;
    } else {
        s = (((sine[v.ph[0] >> SINE_SHIFT] * 29000 + sine[v.ph[1] >> SINE_SHIFT] * 3000) >> 15) * a) >> 15;
    }
    v.ph[0] += v.inc[0];
    v.ph[1] += v.inc[1];
    v.ph[2] += v.inc[2];
    return s;
}

void melodyRender(MelodyState& m, int16_t* out, int n) {
    const int16_t* sine = synthSineTable();
    for(int i = 0; i < n; i++) {
        if(m.wait == 0)
            step(m);
        m.wait--;
        if((++m.tick & 7) == 0)
            for(MelodyVoice& v : m.v)
                advanceEnvelope(v);
        int32_t sum = 0;
        for(MelodyVoice& v : m.v)
            if(v.env != 0)
                sum += voiceSample(v, sine);
        out[i] = (int16_t)(sum > 32767 ? 32767 : (sum < -32767 ? -32767 : sum));
    }
}

// --- Eingebaute Stücke (gemeinfrei; eigene Notensätze, eine Oktave höher für kleine Lautsprecher) ---

// Brahms, Wiegenlied („Guten Abend, gut' Nacht“), op. 49 Nr. 4
static const char MELODY_LULLABY[] =
    "t=76 i=spieluhr p=4 "
    "E5/8 E5/8 | G5/4. E5/8 E5/4 | G5/2 E5/8 G5/8 | C6/4 B5/4. A5/8 | A5/4 G5/2 | D5/8 E5/8 F5/4 D5/4 | "
    "D5/8 E5/8 F5/2 | D5/8 F5/8 B5/8 A5/8 G5/4 | B5/4 C6/2 | C5/8 C5/8 C6/2 A5/8 F5/8 | G5/2 E5/8 C5/8 | "
    "F5/4 G5/4 A5/4 | G5/2 C5/8 C5/8 | C6/2 A5/8 F5/8 | G5/2 E5/8 C5/8 | F5/4 E5/8 D5/8 C5/4 | C5/2.";

// Grieg, Peer Gynt: Morgenstimmung (Anfang)
static const char MELODY_MORNING[] =
    "t=84 i=floete p=3 "
    "G5/8 E5/8 D5/8 C5/8 D5/8 E5/8 | G5/8 E5/8 D5/8 C5/8 D5/8 E5/8 | G5/8 E5/8 G5/8 A5/8 E5/8 A5/8 | "
    "G5/8 E5/8 D5/8 C5/4. | G5/8 E5/8 D5/8 C5/8 D5/8 E5/8 | G5/8 E5/8 D5/8 C5/8 D5/8 E5/8 | "
    "G5/8 E5/8 G5/8 A5/8 E5/8 A5/8 | B5/8 G5/8 E5/8 [C5 E5 G5]/2.";

// Volkslied „Ah ! vous dirai-je, maman“ (Funkel, funkel, kleiner Stern)
static const char MELODY_STAR[] =
    "t=88 i=spieluhr p=4 "
    "C5/4 C5 G5 G5 | A5 A5 G5/2 | F5/4 F5 E5 E5 | D5 D5 C5/2 | G5/4 G5 F5 F5 | E5 E5 D5/2 | "
    "G5/4 G5 F5 F5 | E5 E5 D5/2 | C5/4 C5 G5 G5 | A5 A5 G5/2 | F5/4 F5 E5 E5 | D5 D5 C5/2";

// Beethoven, 9. Sinfonie: Ode an die Freude
static const char MELODY_JOY[] =
    "t=108 i=glocke p=3 "
    "E5/4 E5 F5 G5 | G5 F5 E5 D5 | C5 C5 D5 E5 | E5/4. D5/8 D5/2 | E5/4 E5 F5 G5 | G5 F5 E5 D5 | "
    "C5 C5 D5 E5 | D5/4. C5/8 C5/2";

const char* melodyBuiltin(uint8_t sound) {
    switch(sound) {
    case SOUND_LULLABY:
        return MELODY_LULLABY;
    case SOUND_MORNING:
        return MELODY_MORNING;
    case SOUND_STAR:
        return MELODY_STAR;
    case SOUND_JOY:
        return MELODY_JOY;
    default:
        return nullptr;
    }
}
