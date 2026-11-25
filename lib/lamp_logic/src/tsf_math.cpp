// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks — Implementierung (siehe tsf_math.h)
#include "tsf_math.h"
#include <string.h>
#include <algorithm>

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

void tsfInitEntry(TsfEntry& e, const uint8_t* bssid, uint64_t tsfUs, uint64_t unixUs, int8_t rssi, uint8_t channel,
                  uint8_t gen) {
    memset(&e, 0, sizeof(e));
    e.bssid_id = tsfBssidId(bssid);
    tsfSetRef(e, tsfUs, unixUs);
    e.rssi = rssi;
    e.channel = channel <= TSF_MAX_CHANNEL ? channel : 0;
    e.gen = gen <= TSF_GEN_MAX ? gen : TSF_GEN_MAX;
    e.rate_span = 0; // Messpunkt = dieser Bezug
    e.rate_dev_us = 0;
    tsfClearDrift(e);
}

int32_t tsfDriftPpb(const TsfEntry& e) {
    return e.drift == TSF_DRIFT16_UNKNOWN ? TSF_DRIFT_UNKNOWN : (int32_t)e.drift * TSF_DRIFT_STEP_PPB;
}

// ppb → gespeicherte Einheit, kaufmännisch gerundet (Wertebereich ±327 ppm reicht für ±200 ppm)
static int16_t toStep(int64_t ppb) {
    const int64_t half = TSF_DRIFT_STEP_PPB / 2;
    return (int16_t)(ppb >= 0 ? (ppb + half) / TSF_DRIFT_STEP_PPB : -((-ppb + half) / TSF_DRIFT_STEP_PPB));
}

void tsfSetDriftPpb(TsfEntry& e, int32_t ppb) {
    e.drift = ppb == TSF_DRIFT_UNKNOWN ? TSF_DRIFT16_UNKNOWN : toStep(ppb);
}

int32_t tsfHistPpb(const TsfEntry& e, uint8_t i) {
    if(i >= TSF_DRIFT_HIST || e.drift_hist[i] == TSF_DRIFT16_UNKNOWN)
        return TSF_DRIFT_UNKNOWN;
    return (int32_t)e.drift_hist[i] * TSF_DRIFT_STEP_PPB;
}

void tsfClearDrift(TsfEntry& e) {
    e.drift = TSF_DRIFT16_UNKNOWN;
    for(uint8_t h = 0; h < TSF_DRIFT_HIST; h++)
        e.drift_hist[h] = TSF_DRIFT16_UNKNOWN;
}

bool tsfRatePoint(const TsfEntry& e, uint64_t* tsfUs, uint64_t* unixUs) {
    if(e.rate_span == TSF_RATE_NONE)
        return false;
    const uint64_t spanUs = (uint64_t)e.rate_span * TSF_RATE_UNIT_US;
    *unixUs = tsfUnixUs(e) - spanUs;
    *tsfUs = e.tsf_us - (uint64_t)((int64_t)spanUs + e.rate_dev_us);
    return true;
}

void tsfClearRate(TsfEntry& e) {
    e.rate_span = TSF_RATE_NONE;
    e.rate_dev_us = 0;
}

// Messpunkt (absolut) als Abstand zum Bezug e speichern. Die Zeitspanne wird auf TSF_RATE_UNIT_US abgerundet,
// der Zählerstand bleibt exakt (rate_dev_us bezieht sich auf die gerundete Spanne): ≤ 2 µs auf ≥ 2 h.
// Passt die Spanne nicht (nur bei > 2,4 h, gespeichert wird höchstens 2 h), gibt es keinen Messpunkt.
static void setRate(TsfEntry& e, uint64_t rateTsf, uint64_t rateUnix) {
    const uint64_t span = (tsfUnixUs(e) - rateUnix) / TSF_RATE_UNIT_US;
    if(span >= TSF_RATE_NONE) {
        tsfClearRate(e);
        return;
    }
    e.rate_span = (uint32_t)span;
    e.rate_dev_us = (int32_t)((int64_t)(e.tsf_us - rateTsf) - (int64_t)(span * TSF_RATE_UNIT_US));
}

uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow) {
    const int64_t d = (int64_t)(tsfNow - e.tsf_us);
    int64_t real = d;
    const int32_t drift = tsfDriftPpb(e);
    if(drift != TSF_DRIFT_UNKNOWN)
        real = d - d / 1000 * (int64_t)drift / 1000000; // d·(1 − drift); /1000 zuerst gegen Überlauf
    return tsfUnixUs(e) + (uint64_t)real;
}

bool tsfUpdateDrift(const TsfEntry& old, TsfEntry& neu, int64_t* measuredPpb, uint64_t* spanUs) {
    neu.drift = old.drift;
    memcpy(neu.drift_hist, old.drift_hist, sizeof(neu.drift_hist)); // Verlauf bleibt erhalten
    uint64_t rateTsf, rateUnix;
    const uint64_t neuUnix = tsfUnixUs(neu);
    if(!tsfRatePoint(old, &rateTsf, &rateUnix) || neu.tsf_us < rateTsf || neuUnix <= rateUnix)
        return false; // kein Messpunkt oder Router neu gestartet → neuer Messpunkt (neu = jetzt)
    const uint64_t span = neuUnix - rateUnix;
    if(span < TSF_DRIFT_MIN_SPAN_US) {
        setRate(neu, rateTsf, rateUnix); // Abstand noch zu kurz: alten Messpunkt behalten
        return false;
    }
    const int64_t tsfSpan = (int64_t)(neu.tsf_us - rateTsf);
    const int64_t measured = (tsfSpan - (int64_t)span) * 1000 / (int64_t)(span / 1000000ULL); // ppb
    if(measured > TSF_DRIFT_MAX_PPB || measured < -TSF_DRIFT_MAX_PPB)
        return false; // unplausibel → nicht übernehmen, neuer Messpunkt
    const int32_t oldPpb = tsfDriftPpb(old);
    tsfSetDriftPpb(neu, oldPpb == TSF_DRIFT_UNKNOWN ? (int32_t)measured : (int32_t)((oldPpb + measured) / 2));
    // Messung vorne in den Verlauf schieben (wird mit der Liste im Flash gespeichert)
    memmove(&neu.drift_hist[1], &neu.drift_hist[0], (TSF_DRIFT_HIST - 1) * sizeof(neu.drift_hist[0]));
    neu.drift_hist[0] = toStep(measured);
    if(measuredPpb)
        *measuredPpb = measured;
    if(spanUs)
        *spanUs = span;
    return true;
}

bool tsfSameRouter(uint64_t tsfA, int64_t monoA, uint64_t tsfB, int64_t monoB) {
    const int64_t diff = (int64_t)(tsfA - tsfB) - (monoA - monoB);
    return diff >= -TSF_SAME_ROUTER_US && diff <= TSF_SAME_ROUTER_US;
}

// Ist a als Eintrag eines Routers besser als b? Kleinere Generation, dann bekannter Gang, dann stärkeres Signal
static bool keepFirst(const TsfEntry& a, const TsfEntry& b) {
    if(a.gen != b.gen)
        return a.gen < b.gen;
    const bool da = a.drift != TSF_DRIFT16_UNKNOWN, db = b.drift != TSF_DRIFT16_UNKNOWN;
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

uint8_t tsfCheckError(int32_t* offUs, uint32_t* spanS, uint8_t n, uint32_t* errMs, uint32_t* spanOut) {
    if(n == 0 || n > MAX_TSF_ENTRIES)
        return 0;
    int32_t sorted[MAX_TSF_ENTRIES];
    memcpy(sorted, offUs, n * sizeof(int32_t));
    std::sort(sorted, sorted + n);
    const int64_t first = sorted[n / 2];
    // Ausreißer wie im Fallback aussortieren (Router mit springendem Zähler): offUs/spanS zusammenschieben
    uint8_t k = 0;
    for(uint8_t i = 0; i < n; i++) {
        const int64_t d = (int64_t)offUs[i] - first;
        if(d > TSF_CHECK_OUTLIER_US || d < -TSF_CHECK_OUTLIER_US)
            continue;
        offUs[k] = offUs[i];
        spanS[k] = spanS[i];
        k++;
    }
    if(k < 3)
        return k;
    std::sort(offUs, offUs + k);
    std::sort(spanS, spanS + k);
    const int32_t med = offUs[k / 2];
    *errMs = (uint32_t)((med < 0 ? -(int64_t)med : (int64_t)med) / 1000);
    *spanOut = spanS[k / 2];
    return k;
}
