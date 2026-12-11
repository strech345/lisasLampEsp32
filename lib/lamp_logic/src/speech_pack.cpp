// Ansage-Paket lesen und prüfen — Implementierung (siehe speech_pack.h)
#include "speech_pack.h"
#include <string.h>
#include "speech_ids.h"

// Little-Endian-Werte aus einem Puffer
static uint16_t le16(const uint8_t* p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t speechCrc32(uint32_t crc, const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    crc = ~crc;
    for(size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for(int k = 0; k < 8; k++) // bitweise, ohne Tabelle (spart 1 KB; Prüfen nur beim Hochladen und Start)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

SpeechPackResult speechParseHeader(const uint8_t raw[SPEECH_HEADER_SIZE], uint32_t partitionSize, SpeechHeader& out) {
    static const uint8_t ERASED[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    if(memcmp(raw, ERASED, 4) == 0)
        return SPEECH_EMPTY;
    if(memcmp(raw, SPEECH_MAGIC, 4) != 0)
        return SPEECH_BAD_MAGIC;
    out.count = le16(raw + 4);
    out.total = le32(raw + 8);
    out.crc = le32(raw + 12);
    const uint32_t dirEnd = SPEECH_HEADER_SIZE + (uint32_t)out.count * SPEECH_ENTRY_SIZE;
    if(out.total > partitionSize || out.total < dirEnd)
        return SPEECH_BAD_SIZE;
    return SPEECH_OK;
}

// Eintrag aus 32 rohen Bytes
static void parseEntry(const uint8_t* raw, SpeechEntry& e) {
    memcpy(e.id, raw, 16);
    e.id[16] = '\0';
    e.offset = le32(raw + 16);
    e.length = le32(raw + 20);
    e.durationMs = le32(raw + 24);
    e.volumeQ12 = le16(raw + 28);
    e.parts = le16(raw + 30);
}

bool speechReadEntry(SpeechReadFn read, void* ctx, uint16_t index, SpeechEntry& out) {
    uint8_t raw[SPEECH_ENTRY_SIZE];
    if(!read(ctx, SPEECH_HEADER_SIZE + (uint32_t)index * SPEECH_ENTRY_SIZE, raw, sizeof(raw)))
        return false;
    parseEntry(raw, out);
    return true;
}

// Kennung gültig: 1–15 Zeichen a–z, 0–9, _, danach nur Nullen
static bool validId(const char raw[17]) {
    int n = 0;
    while(n < 16 && raw[n] != '\0') {
        const char c = raw[n];
        if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
        n++;
    }
    if(n == 0 || n > SPEECH_ID_MAX)
        return false;
    for(int i = n; i < 16; i++) {
        if(raw[i] != '\0')
            return false;
    }
    return true;
}

// Prüft eine Paketfolge (uint16 Länge + Paket …, Ende mit 0) im Bereich [start, end)
static SpeechPackResult checkPackets(SpeechReadFn read, void* ctx, uint32_t start, uint32_t end) {
    uint32_t pos = start;
    for(;;) {
        if(pos + 2 > end)
            return SPEECH_BAD_DATA;
        uint8_t raw[2];
        if(!read(ctx, pos, raw, 2))
            return SPEECH_READ_ERROR;
        const uint16_t len = le16(raw);
        pos += 2;
        if(len == 0)
            return SPEECH_OK;
        if(len > SPEECH_MAX_PACKET || pos + len > end)
            return SPEECH_BAD_DATA;
        pos += len;
    }
}

bool speechPartRange(SpeechReadFn read, void* ctx, const SpeechEntry& e, uint16_t part, uint32_t& offset,
                     uint32_t& length) {
    if(part >= e.parts)
        return false;
    if(e.parts == 1) {
        offset = e.offset;
        length = e.length;
        return true;
    }
    uint8_t raw[8];
    const bool last = part + 1 == e.parts;
    if(!read(ctx, e.offset + (uint32_t)part * 4, raw, last ? 4 : 8))
        return false;
    const uint32_t rel = le32(raw);
    const uint32_t next = last ? e.length : le32(raw + 4);
    if(next < rel)
        return false;
    offset = e.offset + rel;
    length = next - rel;
    return true;
}

SpeechPackResult speechValidate(SpeechReadFn read, void* ctx, uint32_t partitionSize, SpeechHeader& header) {
    uint8_t buf[256];
    if(!read(ctx, 0, buf, SPEECH_HEADER_SIZE))
        return SPEECH_READ_ERROR;
    SpeechPackResult r = speechParseHeader(buf, partitionSize, header);
    if(r != SPEECH_OK)
        return r;
    // CRC über alles nach dem Kopf, in Stücken
    uint32_t crc = 0;
    for(uint32_t pos = SPEECH_HEADER_SIZE; pos < header.total;) {
        const uint32_t n = header.total - pos < sizeof(buf) ? header.total - pos : sizeof(buf);
        if(!read(ctx, pos, buf, n))
            return SPEECH_READ_ERROR;
        crc = speechCrc32(crc, buf, n);
        pos += n;
    }
    if(crc != header.crc)
        return SPEECH_BAD_CRC;
    // Einträge: in den Grenzen, gültige Kennung, sortiert; jede Paketfolge vollständig. Bekannte Kennungen brauchen
    // ihre Teilezahl; unbekannte (entfernte, z. B. „morgen“) sind erlaubt und werden beim Abspielen ignoriert
    const uint32_t dataStart = SPEECH_HEADER_SIZE + (uint32_t)header.count * SPEECH_ENTRY_SIZE;
    char prev[17] = "";
    for(uint16_t i = 0; i < header.count; i++) {
        SpeechEntry e;
        if(!speechReadEntry(read, ctx, i, e))
            return SPEECH_READ_ERROR;
        if(!validId(e.id) || e.parts == 0 || (speechIdParts(e.id) != 0 && e.parts != speechIdParts(e.id)))
            return SPEECH_BAD_ENTRY;
        if(strcmp(prev, e.id) > 0)
            return SPEECH_BAD_ENTRY; // nicht nach Kennung sortiert
        memcpy(prev, e.id, sizeof(prev));
        if(e.offset < dataStart || e.length == 0 || e.offset > header.total || e.length > header.total - e.offset)
            return SPEECH_BAD_ENTRY;
        if(e.parts > 1 && e.length < (uint32_t)e.parts * 4)
            return SPEECH_BAD_ENTRY;
        for(uint16_t p = 0; p < e.parts; p++) {
            uint32_t off, len;
            if(!speechPartRange(read, ctx, e, p, off, len))
                return SPEECH_BAD_ENTRY;
            // Teil muss hinter der Offset-Tabelle und im Eintrag liegen
            if(off < e.offset + (e.parts > 1 ? (uint32_t)e.parts * 4 : 0) || off + len > e.offset + e.length)
                return SPEECH_BAD_ENTRY;
            r = checkPackets(read, ctx, off, off + len);
            if(r != SPEECH_OK)
                return r;
        }
    }
    return SPEECH_OK;
}

uint16_t speechFindVariants(SpeechReadFn read, void* ctx, const SpeechHeader& h, const char* id, uint16_t& first) {
    uint16_t n = 0;
    for(uint16_t i = 0; i < h.count; i++) {
        SpeechEntry e;
        if(!speechReadEntry(read, ctx, i, e))
            return 0;
        if(strcmp(e.id, id) == 0) {
            if(n == 0)
                first = i;
            n++;
        } else if(n > 0) {
            break; // sortiert: die Varianten stehen zusammen
        }
    }
    return n;
}

const char* speechPackErrorText(SpeechPackResult r) {
    switch(r) {
    case SPEECH_OK:
        return "ok";
    case SPEECH_EMPTY:
        return "kein Paket";
    case SPEECH_BAD_MAGIC:
        return "keine Ansage-Datei (LLA1 fehlt)";
    case SPEECH_BAD_SIZE:
        return "Größe passt nicht";
    case SPEECH_BAD_CRC:
        return "Prüfsumme falsch";
    case SPEECH_BAD_ENTRY:
        return "Eintrag ungültig";
    case SPEECH_BAD_DATA:
        return "Clip-Daten kaputt";
    default:
        return "Lesefehler";
    }
}
