#ifndef SPEECH_PACK_H
#define SPEECH_PACK_H
// Ansage-Paket lesen und prüfen (Format: doc/audio.md → „Ansage-Paket“, Plan P4.3). Ohne Arduino, auf dem Rechner
// testbar (test/native). Das Paket liegt in der Flash-Partition „audio“ und wird nie ganz in den RAM geladen: Alle
// Funktionen lesen über eine Lese-Funktion stückweise.
//
// Aufbau (Little Endian):
//   Kopf 16 Byte:      "LLA1", uint16 anzahl, uint16 reserviert, uint32 gesamtgröße, uint32 crc32 (über alles danach)
//   Verzeichnis:       anzahl × 32 Byte: char kennung[16], uint32 offset, uint32 länge, uint32 dauerMs,
//                      uint16 lautstärkeQ12 (4096 = 1,0), uint16 teile (1 oder 91)
//                      Varianten = mehrere Einträge mit derselben Kennung; nach Kennung sortiert
//   Daten je Eintrag:  bei teile > 1 zuerst teile × uint32 Offset (ab Eintragsbeginn); je Teil eine Folge aus
//                      uint16 paketLänge + Opus-Paket, Ende mit Länge 0

#include <stddef.h>
#include <stdint.h>

#define SPEECH_HEADER_SIZE 16
#define SPEECH_ENTRY_SIZE 32
#define SPEECH_MAGIC "LLA1"
#define SPEECH_MAX_PACKET 1275 // größtes Opus-Paket (RFC 6716)

// Liest len Byte ab offset (relativ zum Paketanfang) nach buf; false bei Lesefehler
typedef bool (*SpeechReadFn)(void* ctx, uint32_t offset, void* buf, size_t len);

// Kopf des Pakets
struct SpeechHeader {
    uint16_t count;    // Einträge im Verzeichnis
    uint32_t total;    // Gesamtgröße in Byte (mit Kopf)
    uint32_t crc;      // CRC-32 über alles nach dem Kopf
};

// Ein Eintrag des Verzeichnisses
struct SpeechEntry {
    char id[17];       // Kennung, nullterminiert
    uint32_t offset;   // Beginn der Daten (ab Paketanfang)
    uint32_t length;   // Länge der Daten
    uint32_t durationMs;
    uint16_t volumeQ12;
    uint16_t parts;    // 1 oder SPEECH_TIME_PARTS
};

// Ergebnis der Prüfung (Text für Log und Oberfläche: speechPackErrorText)
enum SpeechPackResult : uint8_t {
    SPEECH_OK = 0,
    SPEECH_EMPTY,          // kein Paket (Partition gelöscht: 0xFF statt "LLA1")
    SPEECH_BAD_MAGIC,      // Kennung "LLA1" fehlt
    SPEECH_BAD_SIZE,       // Gesamtgröße passt nicht (zu klein, größer als die Partition, Verzeichnis passt nicht)
    SPEECH_BAD_CRC,        // Prüfsumme falsch
    SPEECH_BAD_ENTRY,      // Eintrag außerhalb der Grenzen, unbekannte Kennung, falsche Teilezahl, nicht sortiert
    SPEECH_BAD_DATA,       // Paketfolge eines Teils kaputt (Länge außerhalb, kein Ende)
    SPEECH_READ_ERROR,     // Lesefehler
};

// CRC-32 (wie zlib) fortschreiben: crc = speechCrc32(crc, data, len), Start mit 0
uint32_t speechCrc32(uint32_t crc, const void* data, size_t len);

// Liest und prüft den Kopf (16 Byte)
SpeechPackResult speechParseHeader(const uint8_t raw[SPEECH_HEADER_SIZE], uint32_t partitionSize, SpeechHeader& out);

// Prüft das ganze Paket: Kopf, CRC, jeden Eintrag und jede Paketfolge. Liest stückweise (höchstens 256 Byte auf
// einmal auf dem Stack). header wird bei Erfolg gefüllt.
SpeechPackResult speechValidate(SpeechReadFn read, void* ctx, uint32_t partitionSize, SpeechHeader& header);

// Eintrag i des Verzeichnisses lesen (ohne erneute Prüfung)
bool speechReadEntry(SpeechReadFn read, void* ctx, uint16_t index, SpeechEntry& out);

// Erster Eintrag und Anzahl der Varianten einer Kennung (0 = keine)
uint16_t speechFindVariants(SpeechReadFn read, void* ctx, const SpeechHeader& h, const char* id, uint16_t& first);

// Bereich (ab Paketanfang) der Paketfolge eines Teils: bei einteiligen Einträgen part 0 = ganzer Eintrag
bool speechPartRange(SpeechReadFn read, void* ctx, const SpeechEntry& e, uint16_t part, uint32_t& offset,
                     uint32_t& length);

// Kurzer deutscher Text zu einem Ergebnis
const char* speechPackErrorText(SpeechPackResult r);

#endif // SPEECH_PACK_H
