// Abtastrate verdoppeln — Implementierung (siehe audio_upsample.h). Koeffizienten entworfen mit
// numpy: sinc(n/2) · kaiser(31, 8), auf Verstärkung 2 normiert, Q15; die gerade Phase hat nur die Mitte (= 1).
#include "audio_upsample.h"

// Ungerade Phase: Gewicht der Nachbarn im Abstand 0,5 / 1,5 / … / 7,5 Eingangsproben (Q15, Summe · 2 ≈ 32768)
static const int32_t ODD[UPSAMPLE_TAPS] = {20516, -5979, 2722, -1260, 526, -179, 42, -3};
static const int32_t LIMIT = 0x40000000; // 2^30

void upsample2(Upsampler& u, const int32_t* in, int n, int32_t* out) {
    const int H = 2 * UPSAMPLE_TAPS - 1; // 15 Proben Verlauf
    // Eingang an Index i des gedachten Gesamtpuffers [Verlauf | Block]
    auto x = [&](int i) -> int32_t { return i < H ? u.hist[i] : in[i - H]; };
    for(int m = 0; m < n; m++) {
        // Aktuelle Probe hat Index H + m; das Fenster reicht 15 Proben zurück, Mitte zwischen k und k + 1
        const int k = m + UPSAMPLE_TAPS - 1; // = H + m − 8 → 8 Proben Verzögerung
        out[2 * m] = x(k);
        int64_t acc = 0;
        for(int j = 0; j < UPSAMPLE_TAPS; j++)
            acc += (int64_t)ODD[j] * ((int64_t)x(k - j) + x(k + 1 + j));
        int64_t v = acc >> 15;
        v = v > LIMIT - 1 ? LIMIT - 1 : (v < -(LIMIT - 1) ? -(LIMIT - 1) : v);
        out[2 * m + 1] = (int32_t)v;
    }
    // Verlauf: die letzten 15 Eingangsproben
    for(int i = 0; i < H; i++)
        u.hist[i] = x(n + i);
}
