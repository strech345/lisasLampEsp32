// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks — Implementierung (siehe tsf_math.h; Kalman-Filter wie in
// test/sim/tsf_gang_sim.py, Klasse Kalman2 mit chosen())
#include "tsf_math.h"
#include <string.h>
#include <math.h>

uint32_t tsfBssidId(const uint8_t* bssid) {
    return ((uint32_t)bssid[3] << 16) | ((uint32_t)bssid[4] << 8) | bssid[5];
}

void tsfSetRef(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs) {
    const uint64_t baseUs = TSF_UNIX_BASE_MS * 1000ULL;
    const uint64_t rel = unixUs > baseUs ? unixUs - baseUs : 0; // vor 2020 kommt nicht vor (Uhr ungültig)
    const uint64_t ms = (rel + 999) / 1000;                     // aufrunden: Rest ≥ 0, Zähler nur vorwärts
    const uint64_t rest = ms * 1000 - rel;                      // 0–999 µs
    const uint64_t tsf = tsfUs + rest;
    e.tsf_us = tsf <= TSF_MAX_US ? tsf : TSF_MAX_US; // größere Zähler nimmt die Erfassung gar nicht erst an
    e.unix_ms = ms;
}

uint64_t tsfUnixUs(const TsfEntry& e) {
    return (TSF_UNIX_BASE_MS + e.unix_ms) * 1000ULL;
}

// --- Kodierung des Filterzustands (TsfEntry, zweite 16 Byte) ---
static const double SD_PHASE_MIN = 1e-6;  // s: kleinste darstellbare Phasen-Unsicherheit (bis ~70 min)
static const double SD_DRIFT_MIN = 1e-12; // kleinste darstellbare Gang-Unsicherheit (0,001 ppb, bis ~4300 ppm)
static const double R_NTP = TSF_KF_SIGMA_S * TSF_KF_SIGMA_S;
static const double Q_PER_S = (TSF_KF_Q_PPM * 1e-6) * (TSF_KF_Q_PPM * 1e-6) / 86400.0;

// Unsicherheit logarithmisch in 16 Bit: Schritt 2^(1/2048) ≈ 0,03 %
static uint16_t encSd(double v, double vmin) {
    if(!(v > vmin))
        return 0;
    const double c = 2048.0 * log2(v / vmin);
    return c >= 65535.0 ? 65535 : (uint16_t)lround(c);
}
static double decSd(uint16_t c, double vmin) {
    return vmin * exp2(c / 2048.0);
}

static double driftOf(const TsfEntry& e) {
    return e.drift_cppb * 1e-11;
}
static void setDrift(TsfEntry& e, double d) {
    const double c = d * 1e11;
    e.drift_cppb = c > 2e9 ? 2000000000 : c < -2e9 ? -2000000000 : (int32_t)llround(c);
}

// Kovarianz P = [[p00, p01], [p01, p11]] lesen/schreiben (Phase in s, Gang dimensionslos)
static void getP(const TsfEntry& e, double& p00, double& p01, double& p11) {
    const double sp = decSd(e.sd_phase, SD_PHASE_MIN), sd = decSd(e.sd_drift, SD_DRIFT_MIN);
    p00 = sp * sp;
    p11 = sd * sd;
    p01 = e.rho / 127.0 * sp * sd;
}
static void setP(TsfEntry& e, double p00, double p01, double p11) {
    const double sp = sqrt(p00 > 0 ? p00 : 0), sd = sqrt(p11 > 0 ? p11 : 0);
    e.sd_phase = encSd(sp, SD_PHASE_MIN);
    e.sd_drift = encSd(sd, SD_DRIFT_MIN);
    double r = (sp > 0 && sd > 0) ? p01 / (sp * sd) : 0;
    r = r > 1 ? 1 : r < -1 ? -1 : r;
    e.rho = (int8_t)lround(r * 127.0);
}

// Prüfzustände zurücksetzen (nach Neuaufsetzen)
static void clearChecks(TsfEntry& e) {
    e.cusum_p = e.cusum_n = 0;
    e.rej_n = 0;
    e.rej_min = 0;
    e.rej_ms = 0;
}

void tsfInitEntry(TsfEntry& e, const uint8_t* bssid, uint64_t tsfUs, uint64_t unixUs, int8_t rssi, uint8_t channel,
                  uint8_t gen) {
    memset(&e, 0, sizeof(e));
    e.bssid_id = tsfBssidId(bssid);
    tsfSetRef(e, tsfUs, unixUs);
    e.rssi = rssi;
    e.channel = channel <= TSF_MAX_CHANNEL ? channel : 0;
    e.gen = gen <= TSF_GEN_MAX ? gen : TSF_GEN_MAX;
    setDrift(e, 0);
    setP(e, R_NTP, 0, (TSF_KF_INIT_SD_PPM * 1e-6) * (TSF_KF_INIT_SD_PPM * 1e-6));
}

bool tsfDriftKnown(const TsfEntry& e) {
    return decSd(e.sd_drift, SD_DRIFT_MIN) < TSF_DRIFT_KNOWN_SD_PPM * 1e-6;
}

bool tsfDriftImplausible(const TsfEntry& e) {
    return fabs(driftOf(e)) > TSF_KF_MAX_PPM * 1e-6;
}

int32_t tsfDriftPpb(const TsfEntry& e) {
    return tsfDriftKnown(e) ? (int32_t)lround(e.drift_cppb / 100.0) : TSF_DRIFT_UNKNOWN;
}

uint32_t tsfDriftSdPpb(const TsfEntry& e) {
    const double v = decSd(e.sd_drift, SD_DRIFT_MIN) * 1e9;
    return v >= 4e9 ? 4000000000u : (uint32_t)lround(v);
}

uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow) {
    const int64_t d = (int64_t)(tsfNow - e.tsf_us);
    // Zählerlauf in echte Zeit: d / (1 + Gang) ≈ d · (1 − Gang); double reicht (Fehler < 1 µs)
    const int64_t real = d - (int64_t)llround((double)d * driftOf(e));
    return tsfUnixUs(e) + (uint64_t)real;
}

uint64_t tsfCounterMismatchUs(const TsfEntry& e, uint64_t tsfUs, uint64_t unixUs) {
    // erwarteter Zähler = Zähler beim Bezug + seither vergangene Zeit (beides kann kleiner sein: Neustart)
    const int64_t expected = (int64_t)e.tsf_us + ((int64_t)unixUs - (int64_t)tsfUnixUs(e));
    const int64_t d = (int64_t)tsfUs - expected;
    return (uint64_t)(d < 0 ? -d : d);
}

// Phase neu auf die Messung setzen (Unsicherheit = NTP), Gang und dessen Unsicherheit behalten
static void resetPhase(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs, double p11) {
    tsfSetRef(e, tsfUs, unixUs);
    setP(e, R_NTP, 0, p11);
    clearChecks(e);
}

uint8_t tsfKalmanStep(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs, float* nis) {
    double p00, p01, p11;
    getP(e, p00, p01, p11);
    if(tsfUs < e.tsf_us) { // Router neu gestartet: gleicher Quarz → Gang bleibt
        resetPhase(e, tsfUs, unixUs, p11);
        return TSF_KF_RESTART;
    }
    const int64_t dcUs = (int64_t)(tsfUs - e.tsf_us);
    const int64_t dtUs = (int64_t)unixUs - (int64_t)tsfUnixUs(e);
    if(dtUs <= 0)
        return TSF_KF_REJECTED; // Uhr nicht weitergelaufen (z. B. derselbe Moment): nichts zu lernen
    const double dt = dtUs * 1e-6;
    const double d = driftOf(e);

    // Vorhersage: φ wächst um d·dt, die Unsicherheit um das Prozessrauschen (Gang-Zufallsweg)
    p00 += 2 * dt * p01 + dt * dt * p11 + Q_PER_S * dt * dt * dt / 3;
    p01 += dt * p11 + Q_PER_S * dt * dt / 2;
    p11 += Q_PER_S * dt;
    const double nu = (dcUs - dtUs) * 1e-6 - d * dt; // Innovation: Messung − Vorhersage der Phase (s)
    const double S = p00 + R_NTP;

    // Ausrutscher: zu weit weg oder unplausibel → verwerfen; die erste Abweichung merken
    const bool implausible = fabs(nu) > TSF_KF_MAX_PPM * 1e-6 * dt + 0.05;
    if(fabs(nu) > TSF_KF_GATE * sqrt(S) || implausible) {
        if(e.rej_n == 0) {
            const int64_t mins = dtUs / 60000000LL;
            const long ms = lround(nu * 1000.0);
            e.rej_min = (uint16_t)(mins > 65535 ? 65535 : mins);
            e.rej_ms = (int16_t)(ms > 32767 ? 32767 : ms < -32767 ? -32767 : ms);
        }
        if(++e.rej_n < TSF_KF_REJECT_RUN)
            return TSF_KF_REJECTED;
        // Dreimal in Folge: Was ist falsch? Gleich gebliebene Abweichung = Phase gesprungen, gewachsene = Gang falsch
        const double t1 = e.rej_min * 60.0, nu1 = e.rej_ms / 1000.0;
        const bool clipped = e.rej_ms == 32767 || e.rej_ms == -32767 || e.rej_min == 65535;
        const double span = dt - t1;
        const double noise = 6 * sqrt(2 * R_NTP);
        if(!clipped && fabs(nu - nu1) < noise + 5e-6 * span) {
            resetPhase(e, tsfUs, unixUs, p11);
            return TSF_KF_PHASE_RESET;
        }
        double dNew = d, pd;
        if(!clipped && span > 3600) {
            dNew = d + (nu - nu1) / span;
            pd = 1e-12 + (noise / span) * (noise / span);
        } else {
            pd = (TSF_KF_INIT_SD_PPM * 1e-6) * (TSF_KF_INIT_SD_PPM * 1e-6);
        }
        if(fabs(dNew) > TSF_KF_MAX_PPM * 1e-6) {
            dNew = 0;
            pd = (TSF_KF_INIT_SD_PPM * 1e-6) * (TSF_KF_INIT_SD_PPM * 1e-6);
        }
        setDrift(e, dNew);
        resetPhase(e, tsfUs, unixUs, pd);
        return TSF_KF_DRIFT_RESET;
    }
    e.rej_n = 0;

    // Gangänderung: CUSUM der normierten Innovationen in beide Richtungen
    uint8_t flags = TSF_KF_UPDATED;
    const double u = nu / sqrt(S);
    double gp = e.cusum_p / 10.0 + u - TSF_KF_CUSUM_K, gn = e.cusum_n / 10.0 - u - TSF_KF_CUSUM_K;
    gp = gp > 0 ? gp : 0;
    gn = gn > 0 ? gn : 0;
    if(gp > TSF_KF_CUSUM_H || gn > TSF_KF_CUSUM_H) {
        p11 += (TSF_KF_OPEN_PPM * 1e-6) * (TSF_KF_OPEN_PPM * 1e-6); // Gang wieder offen: schnell nachführen
        gp = gn = 0;
        flags |= TSF_KF_CHANGE;
    }
    e.cusum_p = (uint8_t)lround(gp * 10 > 255 ? 255 : gp * 10);
    e.cusum_n = (uint8_t)lround(gn * 10 > 255 ? 255 : gn * 10);

    // Update: neue Phase als Bezug (Uhrzeit beim Zählerstand tsfUs), neuer Gang, neue Kovarianz
    const double K0 = p00 / S, K1 = p01 / S;
    const int64_t corrUs = (int64_t)llround((d * dt + K0 * nu) * 1e6); // Phase: Vorhersage + Anteil der Innovation
    const uint64_t refUnix = (uint64_t)((int64_t)tsfUnixUs(e) + dcUs - corrUs);
    setDrift(e, d + K1 * nu);
    const double n00 = (1 - K0) * p00, n01 = (1 - K0) * p01, n11 = p11 - K1 * p01;
    setP(e, n00, n01, n11 > 1e-24 ? n11 : 1e-24);
    tsfSetRef(e, tsfUs, refUnix);
    if(nis)
        *nis = (float)(nu * nu / S);
    return flags;
}

void tsfRebase(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs, uint32_t sdUs, bool forgetDrift) {
    double p00, p01, p11;
    getP(e, p00, p01, p11);
    tsfSetRef(e, tsfUs, unixUs);
    const double sp = sdUs * 1e-6 > TSF_KF_SIGMA_S ? sdUs * 1e-6 : TSF_KF_SIGMA_S;
    if(forgetDrift) {
        setDrift(e, 0);
        p11 = (TSF_KF_INIT_SD_PPM * 1e-6) * (TSF_KF_INIT_SD_PPM * 1e-6);
    }
    setP(e, sp * sp, 0, p11);
    clearChecks(e);
}

uint32_t tsfReachS(const TsfEntry& e, double nisScale) {
    if(!tsfDriftKnown(e))
        return 0;
    double p00, p01, p11;
    getP(e, p00, p01, p11);
    const double k = nisScale > 1 ? nisScale : 1;
    const double lim = (TSF_REACH_ERR_S / 2) * (TSF_REACH_ERR_S / 2); // 2 σ = Grenze
    auto var = [&](double T) { return k * (p00 + 2 * T * p01 + T * T * p11) + Q_PER_S * T * T * T / 3; };
    double lo = 0, hi = 3.15e8; // höchstens ~10 Jahre
    if(var(hi) < lim)
        return (uint32_t)hi;
    if(var(lo) >= lim)
        return 1;
    for(int i = 0; i < 60; i++) {
        const double mid = (lo + hi) / 2;
        (var(mid) < lim ? lo : hi) = mid;
    }
    return (uint32_t)lo;
}

bool tsfSameRouter(uint64_t tsfA, int64_t monoA, uint64_t tsfB, int64_t monoB) {
    const int64_t diff = (int64_t)(tsfA - tsfB) - (monoA - monoB);
    return diff >= -TSF_SAME_ROUTER_US && diff <= TSF_SAME_ROUTER_US;
}

// Ist a als Eintrag eines Routers besser als b? Kleinere Generation, dann bekannter Gang, dann stärkeres Signal
static bool keepFirst(const TsfEntry& a, const TsfEntry& b) {
    if(a.gen != b.gen)
        return a.gen < b.gen;
    const bool da = tsfDriftKnown(a), db = tsfDriftKnown(b);
    if(da != db)
        return da;
    return a.rssi >= b.rssi;
}

uint8_t tsfRemoveDuplicates(TsfEntry* entries, uint8_t count) {
    bool drop[256] = {};
    for(uint8_t i = 0; i < count; i++) {
        if(drop[i])
            continue;
        for(uint8_t j = i + 1; j < count; j++) {
            if(drop[j])
                continue;
            const TsfEntry& a = entries[i];
            const TsfEntry& b = entries[j];
            const uint64_t ua = tsfUnixUs(a), ub = tsfUnixUs(b);
            const uint64_t du = ua > ub ? ua - ub : ub - ua;
            if(du > TSF_SAME_SNAPSHOT_US || !tsfSameRouter(a.tsf_us, (int64_t)ua, b.tsf_us, (int64_t)ub))
                continue;
            if(keepFirst(a, b)) {
                drop[j] = true;
            } else {
                drop[i] = true;
                break;
            }
        }
    }
    uint8_t w = 0;
    for(uint8_t i = 0; i < count; i++)
        if(!drop[i])
            entries[w++] = entries[i];
    return w;
}

uint8_t tsfBeaconChannel(const uint8_t* frame, uint16_t len) {
    // 24 Byte Kopf, dann Zeitstempel (8), Beacon-Intervall (2), Fähigkeiten (2), danach Elemente (ID, Länge, Daten)
    uint16_t pos = 36;
    while(pos + 2 <= len) {
        const uint8_t id = frame[pos], elen = frame[pos + 1];
        if(pos + 2 + elen > len)
            break;
        if(id == 3 && elen == 1) { // DS Parameter Set: aktueller Kanal
            const uint8_t ch = frame[pos + 2];
            return ch >= 1 && ch <= TSF_MAX_CHANNEL ? ch : 0;
        }
        pos += 2 + elen;
    }
    return 0;
}

uint8_t tsfFallbackChannels(const TsfEntry* entries, uint8_t count, uint8_t first, uint8_t last, uint8_t* out,
                            uint8_t* known) {
    uint8_t routers[TSF_MAX_CHANNEL + 1] = {};
    for(uint8_t i = 0; i < count; i++)
        if(entries[i].channel >= 1 && entries[i].channel <= TSF_MAX_CHANNEL)
            routers[entries[i].channel]++;
    uint8_t n = 0;
    // Kanäle mit gespeicherten Routern, die meisten zuerst
    for(;;) {
        uint8_t best = 0;
        for(uint8_t ch = 1; ch <= TSF_MAX_CHANNEL; ch++)
            if(routers[ch] > 0 && (best == 0 || routers[ch] > routers[best]))
                best = ch;
        if(best == 0)
            break;
        out[n++] = best;
        routers[best] = 0;
    }
    *known = n;
    // Übrige Kanäle des erlaubten Bereichs (Router könnte den Kanal gewechselt haben)
    for(uint8_t ch = first; ch <= last && ch <= TSF_MAX_CHANNEL; ch++) {
        bool seen = false;
        for(uint8_t i = 0; i < *known; i++)
            if(out[i] == ch)
                seen = true;
        if(!seen && ch >= 1)
            out[n++] = ch;
    }
    return n;
}
