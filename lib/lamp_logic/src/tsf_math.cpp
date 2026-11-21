// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks — Implementierung (siehe tsf_math.h)
#include "tsf_math.h"
#include <string.h>

uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow) {
    const int64_t d = (int64_t)(tsfNow - e.tsf_us);
    int64_t real = d;
    if(e.drift_ppb != TSF_DRIFT_UNKNOWN)
        real = d - d / 1000 * (int64_t)e.drift_ppb / 1000000; // d·(1 − drift); /1000 zuerst gegen Überlauf
    return e.unix_us + (uint64_t)real;
}

bool tsfUpdateDrift(const TsfEntry& old, TsfEntry& neu, int64_t* measuredPpb, uint64_t* spanUs) {
    neu.drift_ppb = old.drift_ppb;
    memcpy(neu.drift_hist, old.drift_hist, sizeof(neu.drift_hist)); // Verlauf bleibt erhalten
    if(old.rate_unix_us == 0 || neu.tsf_us < old.rate_tsf_us || neu.unix_us <= old.rate_unix_us)
        return false; // kein Messpunkt oder AP neu gestartet → neuer Messpunkt (neu.rate_* = jetzt)
    const uint64_t span = neu.unix_us - old.rate_unix_us;
    if(span < TSF_DRIFT_MIN_SPAN_US) {
        neu.rate_tsf_us = old.rate_tsf_us; // Abstand noch zu kurz: alten Messpunkt behalten
        neu.rate_unix_us = old.rate_unix_us;
        return false;
    }
    const int64_t tsfSpan = (int64_t)(neu.tsf_us - old.rate_tsf_us);
    const int64_t measured = (tsfSpan - (int64_t)span) * 1000 / (int64_t)(span / 1000000ULL); // ppb
    if(measured > TSF_DRIFT_MAX_PPB || measured < -TSF_DRIFT_MAX_PPB)
        return false; // unplausibel → nicht übernehmen, neuer Messpunkt
    neu.drift_ppb = old.drift_ppb == TSF_DRIFT_UNKNOWN ? (int32_t)measured
                                                         : (int32_t)((old.drift_ppb + measured) / 2);
    // Messung vorne in den Verlauf schieben (wird mit der Liste im Flash gespeichert)
    memmove(&neu.drift_hist[1], &neu.drift_hist[0], (TSF_DRIFT_HIST - 1) * sizeof(int32_t));
    neu.drift_hist[0] = (int32_t)measured;
    if(measuredPpb)
        *measuredPpb = measured;
    if(spanUs)
        *spanUs = span;
    return true;
}
