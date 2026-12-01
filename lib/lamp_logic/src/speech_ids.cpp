// Kennungen der Ansagen — Implementierung (siehe speech_ids.h)
#include "speech_ids.h"
#include <stdio.h>
#include <string.h>

uint8_t speechIdParts(const char* id) {
    for(const SpeechIdInfo& info : SPEECH_IDS) {
        if(strcmp(info.id, id) == 0)
            return info.parts;
    }
    return 0;
}

bool speechPartName(int part, char* buf, int bufSize) {
    if(part == SPEECH_PART_ES_IST) {
        snprintf(buf, bufSize, "es_ist");
    } else if(part >= SPEECH_PART_HOUR(0) && part <= SPEECH_PART_HOUR(23)) {
        snprintf(buf, bufSize, "h%02d", part - SPEECH_PART_HOUR(0));
    } else if(part >= SPEECH_PART_MINUTE(1) && part <= SPEECH_PART_MINUTE(59)) {
        snprintf(buf, bufSize, "m%02d", part - SPEECH_PART_MINUTE(0));
    } else if(part >= SPEECH_PART_WEEKDAY(1) && part <= SPEECH_PART_WEEKDAY(7)) {
        snprintf(buf, bufSize, "wd%d", part - SPEECH_PART_WEEKDAY(0));
    } else {
        return false;
    }
    return true;
}
