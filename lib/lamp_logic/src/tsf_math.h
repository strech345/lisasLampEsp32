#ifndef TSF_MATH_H
#define TSF_MATH_H
// Reine Rechenlogik des TSF-Uhrzeit-Fallbacks (ohne Arduino, auf dem Rechner testbar: test/native):
// Uhrzeit aus einem Bezugspunkt, Gangmessung, Zugriff auf das kompakte Speicherformat (TsfEntry),
// Erkennung mehrerer WLANs desselben Routers, Kanal aus dem Beacon und Kanal-Reihenfolge der Erfassung.

#include <stdint.h>
#include "lamp_model.h"

#define TSF_DRIFT_MIN_SPAN_US (2ULL * 3600ULL * 1000000ULL) // Gang erst ab 2 h Abstand messen (NTP-Schwankung ~ms)
#define TSF_DRIFT_MAX_PPB 200000                              // > 200 ppm ist kein plausibler Quarz → verwerfen
#define TSF_DRIFT_UNKNOWN INT32_MIN                           // Gang in ppb: noch nicht gemessen
// Zähler zweier Beacons gleich bis auf 100 ms → derselbe Router (mehrere WLANs). Die WLANs eines Routers teilen
// sich den Quarz, ihre Zähler sind aber oft gegeneinander versetzt (gemessen: 3, 34, 51 ms), damit ihre Beacons
// nicht gleichzeitig gesendet werden. Zwei verschiedene Router (Laufzeiten von Tagen) liegen so gut wie nie so nah.
#define TSF_SAME_ROUTER_US 100000
#define TSF_SAME_SNAPSHOT_US 60000000ULL // Bezüge mit höchstens 60 s Abstand stammen aus derselben Erfassung
#define TSF_MAX_CHANNEL 14
#define TSF_CHECK_OUTLIER_US 30000000 // Genauigkeitstest wie der Fallback: > 30 s vom Median zählt nicht

// Kennung eines Routers aus seiner BSSID (6 Byte): die letzten 3 Bytes als Zahl (wie TsfEntry::bssid_id)
uint32_t tsfBssidId(const uint8_t* bssid);

// Bezugspunkt setzen: Zählerstand (µs, höchstens TSF_MAX_US) und Uhrzeit (µs) zum selben Moment. Die Uhrzeit wird
// auf ms aufgerundet und der Zählerstand um denselben Rest (< 1 ms) mitverschoben — kein Genauigkeitsverlust.
void tsfSetRef(TsfEntry& e, uint64_t tsfUs, uint64_t unixUs);
// Uhrzeit des Bezugs in µs
uint64_t tsfUnixUs(const TsfEntry& e);

// Neuer Bezugspunkt (Generation gen) aus einem Beacon: Gang unbekannt, Messpunkt = der Bezug selbst
void tsfInitEntry(TsfEntry& e, const uint8_t* bssid, uint64_t tsfUs, uint64_t unixUs, int8_t rssi, uint8_t channel,
                  uint8_t gen);

// Gang in ppb (TSF_DRIFT_UNKNOWN = unbekannt); Setzen rundet auf TSF_DRIFT_STEP_PPB
int32_t tsfDriftPpb(const TsfEntry& e);
void tsfSetDriftPpb(TsfEntry& e, int32_t ppb);
// i-te gespeicherte Gangmessung in ppb (0 = neueste), TSF_DRIFT_UNKNOWN = leer
int32_t tsfHistPpb(const TsfEntry& e, uint8_t i);
// Gang und Verlauf vergessen (z. B. Ausreißer: womöglich ein anderes Gerät)
void tsfClearDrift(TsfEntry& e);

// Messpunkt für die nächste Gangmessung als absolute Werte; false = kein gültiger Messpunkt
bool tsfRatePoint(const TsfEntry& e, uint64_t* tsfUs, uint64_t* unixUs);
// Messpunkt ungültig machen (Bezug nur aus TSF neu basiert, kein NTP-Punkt mehr)
void tsfClearRate(TsfEntry& e);

// Uhrzeit (µs) beim Empfang eines Beacons mit Zählerstand tsfNow, gerechnet aus dem Bezugspunkt e.
// Mit bekannter Gangabweichung wird die Zählerdifferenz auf echte Zeit umgerechnet (Gangkorrektur).
// Voraussetzung: tsfNow >= e.tsf_us (sonst wurde der Router neu gestartet).
uint64_t tsfEstimateUnixUs(const TsfEntry& e, uint64_t tsfNow);

// Gangmessung beim Snapshot eines schon bekannten Routers: neu = frischer NTP-Bezugspunkt (tsfInitEntry),
// alt = gespeicherter Eintrag. Übernimmt Gang und Verlauf von alt; mit Messpunkt ≥ 2 h zurück und ohne
// Router-Neustart wird der Gang gemessen und mit dem bisherigen gemittelt. Zu kurzer Abstand: alter Messpunkt
// bleibt. Rückgabe true = neue Messung (measuredPpb, spanUs gesetzt, z. B. fürs Protokoll).
bool tsfUpdateDrift(const TsfEntry& old, TsfEntry& neu, int64_t* measuredPpb, uint64_t* spanUs);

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

// Genauigkeitstest beim Snapshot, gerechnet wie der Fallback: offUs[i] = Abweichung der TSF-Uhrzeit eines Routers
// von der NTP-Zeit (µs, mit Vorzeichen), spanS[i] = Alter seines Bezugs (s). Ausreißer (> TSF_CHECK_OUTLIER_US
// vom Median) fallen weg; *errMs = Betrag des Medians der übrigen (so weit hätte der Fallback danebengelegen),
// *spanOut = Median ihrer Bezugsalter. Ändert die Reihenfolge in offUs und spanS. n höchstens MAX_TSF_ENTRIES.
// Rückgabe: Anzahl verwendeter Router; unter 3 (so wenige nimmt der Fallback nicht) bleiben errMs/spanOut leer.
uint8_t tsfCheckError(int32_t* offUs, uint32_t* spanS, uint8_t n, uint32_t* errMs, uint32_t* spanOut);

#endif // TSF_MATH_H
