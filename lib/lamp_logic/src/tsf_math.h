#ifndef TSF_MATH_H
#define TSF_MATH_H
// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks (ohne Arduino, auf dem Rechner testbar: test/native):
// Uhrzeit aus einem Bezugspunkt, Gang-Schätzung per Kalman-Filter mit Prüfungen (doc/plan-gangmessung.md,
// Simulation test/sim/tsf_gang_sim.py), Zugriff auf das kompakte Speicherformat (TsfEntry), Erkennung mehrerer
// WLANs desselben Routers, Kanal aus dem Beacon und Kanal-Reihenfolge der Erfassung.

#include <stdint.h>
#include "lamp_model.h"

// Zähler zweier Beacons gleich bis auf 100 ms → derselbe Router (mehrere WLANs). Die WLANs eines Routers teilen
// sich den Quarz, ihre Zähler sind aber oft gegeneinander versetzt (gemessen: 3, 34, 51 ms), damit ihre Beacons
// nicht gleichzeitig gesendet werden. Zwei verschiedene Router (Laufzeiten von Tagen) liegen so gut wie nie so nah.
#define TSF_SAME_ROUTER_US 100000
#define TSF_SAME_SNAPSHOT_US 60000000ULL // Bezüge mit höchstens 60 s Abstand stammen aus derselben Erfassung
#define TSF_MAX_CHANNEL 14
#define TSF_DRIFT_UNKNOWN INT32_MIN // Gang in ppb: noch nicht (genau genug) bekannt

// Kalman-Filter je Router: Zustand Phase φ = Zählerstand − Uhrzeit und Gang d (dφ/dt). Werte aus der Simulation;
// begründet in doc/plan-gangmessung.md.
#define TSF_KF_SIGMA_S 0.010      // angenommene NTP-Unschärfe (fest, großzügig: zu klein angenommen kippt der Filter)
#define TSF_KF_Q_PPM 0.04         // Prozessrauschen: so schnell darf sich ein Gang ändern (ppm pro √Tag)
#define TSF_KF_GATE 6.0           // Ausrutscher: Abweichung von der Vorhersage > 6 · √S
#define TSF_KF_CUSUM_K 0.25       // CUSUM für Gangänderungen: Abzug je Messung ...
#define TSF_KF_CUSUM_H 3.0        // ... und Alarmschwelle
#define TSF_KF_OPEN_PPM 0.5       // Gangänderung erkannt: Unsicherheit des Gangs um so viel aufweiten
#define TSF_KF_REJECT_RUN 3       // so viele Verwerfungen in Folge → Phase oder Gang neu aufsetzen
#define TSF_KF_MAX_PPM 200.0      // mehr Gang ist bei keinem Quarz plausibel
#define TSF_KF_INIT_SD_PPM 100.0  // Unsicherheit eines noch unbekannten Gangs
#define TSF_DRIFT_KNOWN_SD_PPM 5.0 // Gang gilt als bekannt, sobald seine Unsicherheit darunter liegt
#define TSF_REACH_ERR_S 15.0      // Reichweite: bis die Uhr (95 %) um so viele Sekunden danebenliegen kann

// Ergebnis von tsfKalmanStep() (untere 4 Bit), dazu Bit TSF_KF_CHANGE
#define TSF_KF_UPDATED 0     // Messung eingerechnet
#define TSF_KF_REJECTED 1    // Messung verworfen (Ausrutscher), Zustand unverändert
#define TSF_KF_PHASE_RESET 2 // dreimal verworfen, Abweichung gleich geblieben: Phase neu (Zählersprung), Gang bleibt
#define TSF_KF_DRIFT_RESET 3 // dreimal verworfen, Abweichung gewachsen: Gang war falsch, neu aus dem Anstieg
#define TSF_KF_RESTART 4     // Zähler kleiner als beim Bezug: Router neu gestartet, Phase neu, Gang bleibt
#define TSF_KF_CHANGE 0x10   // zusätzlich: Gangänderung erkannt (CUSUM), Unsicherheit aufgeweitet

// Kennung eines Routers aus seiner BSSID (6 Byte): die letzten 3 Bytes als Zahl (wie TsfEntry::bssid_id)
uint32_t tsfBssidId(const uint8_t* bssid);

// Bezugspunkt setzen: Zählerstand (µs, höchstens TSF_MAX_US) und Uhrzeit (µs) zum selben Moment. Die Uhrzeit wird
// auf ms aufgerundet und der Zählerstand um denselben Rest (< 1 ms) mitverschoben — kein Genauigkeitsverlust.
void tsfSetRef(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs);
// Uhrzeit des Bezugs in µs
uint64_t tsfUnixUs(const TsfEntry& e);

// Neuer Eintrag (Generation gen) aus einem Beacon: Gang unbekannt, Phase mit der NTP-Unschärfe
void tsfInitEntry(TsfEntry& e, const uint8_t* bssid, uint64_t tsfUs, uint64_t unixUs, int8_t rssi, uint8_t channel,
                  uint8_t gen);

// Gang ist bekannt (Unsicherheit < TSF_DRIFT_KNOWN_SD_PPM)?
bool tsfDriftKnown(const TsfEntry& e);
// Gang in ppb, TSF_DRIFT_UNKNOWN solange nicht bekannt (zur Anzeige; die Uhrzeit rechnet immer mit dem Schätzwert)
int32_t tsfDriftPpb(const TsfEntry& e);
// Unsicherheit des Gangs (1 σ) in ppb
uint32_t tsfDriftSdPpb(const TsfEntry& e);
// Gang über TSF_KF_MAX_PPM: kein brauchbarer Quarz-Zähler (z. B. Gerät, das seinen Zähler nachstellt) →
// Eintrag löschen, damit der Platz für einen anderen Router frei wird
bool tsfDriftImplausible(const TsfEntry& e);

// Uhrzeit (µs) beim Empfang eines Beacons mit Zählerstand tsfNow, gerechnet aus dem Bezugspunkt e mit dem
// geschätzten Gang (Gangkorrektur). Voraussetzung: tsfNow >= e.tsf_us (sonst wurde der Router neu gestartet).
uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow);

// Wie gut passt ein empfangener Zählerstand (tsfUs zur Uhrzeit unixUs) zum gespeicherten Bezug? Abstand in µs
// zwischen tsfUs und dem erwarteten Zählerstand (Bezug + vergangene Zeit, Gang vernachlässigt). Für WLANs mit
// derselben Kennung (letzte 3 BSSID-Bytes, z. B. Haupt- und Gastnetz): Laufen ihre Zähler getrennt, gehört der
// Eintrag zu dem mit dem kleinsten Abstand — so springt er nicht zwischen zwei Uhren hin und her.
uint64_t tsfCounterMismatchUs(const TsfEntry& e, uint64_t tsfUs, uint64_t unixUs);

// Ein NTP-Messpunkt für einen gespeicherten Router (Zählerstand tsfUs beim Empfang zur NTP-Zeit unixUs):
// Vorhersage, Prüfungen (Ausrutscher, plausibel, dreimal verworfen → Phase oder Gang neu, Neustart, CUSUM für
// Gangänderungen) und Kalman-Update. Der Bezug wird mit der gefilterten Phase gespeichert. Rückgabe siehe
// TSF_KF_*; *nis (darf nullptr sein) = ν²/S der eingerechneten Messung, sonst unverändert.
uint8_t tsfKalmanStep(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs, float* nis);

// Im Fallback (ohne NTP) neu basieren: Bezug aus der TSF-Uhrzeit mit deren Unsicherheit sdUs; Gang bleibt
// (gleicher Quarz) — außer forgetDrift (Ausreißer: womöglich ein anderes Gerät).
void tsfRebase(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs, uint32_t sdUs, bool forgetDrift);

// Reichweite eines Routers in s: bis die vorhergesagte Unsicherheit (2 σ, mit Prozessrauschen, Varianzen mit
// nisScale ≥ 1 skaliert) TSF_REACH_ERR_S erreicht. 0 = Gang unbekannt. Höchstens ~10 Jahre.
uint32_t tsfReachS(const TsfEntry& e, double nisScale);

// Gehören zwei Beacons zum selben Router? Alle WLANs eines Routers teilen sich einen TSF-Zähler: Zählerabstand
// und Empfangsabstand (monoUs, eigene Uhr) sind dann bis auf die Empfangsverzögerung gleich. Bei zwei
// verschiedenen Routern ist das praktisch ausgeschlossen (Zähler = µs seit ihrem jeweiligen Einschalten).
bool tsfSameRouter(uint64_t tsfA, int64_t monoA, uint64_t tsfB, int64_t monoB);

// Doppel in der gespeicherten Liste entfernen (z. B. aus älteren Ständen): zwei Bezüge aus derselben Erfassung
// (Uhrzeiten ≤ TSF_SAME_SNAPSHOT_US auseinander) mit gleichem Zähler (tsfSameRouter) gehören zu einem Router.
// Behalten wird der mit kleinerer Generation, dann bekanntem Gang, dann stärkerem Signal. Rückgabe: neue Anzahl.
uint8_t tsfRemoveDuplicates(TsfEntry* entries, uint8_t count);

// Funkkanal aus dem Beacon (Element „DS Parameter Set“); frame = 802.11-Rahmen ab Frame Control,
// len ohne Prüfsumme. 0 = nicht enthalten oder ungültig.
uint8_t tsfBeaconChannel(const uint8_t* frame, uint16_t len);

// Kanal-Reihenfolge für den Fallback: erst die Kanäle der gespeicherten Router (die mit den meisten Routern
// zuerst, bei Gleichstand der niedrigere), dann die übrigen von first bis last (falls ein Router den Kanal
// gewechselt hat). out braucht Platz für TSF_MAX_CHANNEL Kanäle. Rückgabe: Anzahl Kanäle; *known = wie viele
// davon aus den gespeicherten Routern stammen.
uint8_t tsfFallbackChannels(const TsfEntry* entries, uint8_t count, uint8_t first, uint8_t last, uint8_t* out,
                            uint8_t* known);

#endif // TSF_MATH_H
