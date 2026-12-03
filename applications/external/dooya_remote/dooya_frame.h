#pragma once

#include <lib/toolbox/level_duration.h>

#define DOOYA_SHORT      290
#define DOOYA_LONG       600
#define DOOYA_SYNC_H     5000
#define DOOYA_SYNC_L     650
#define DOOYA_GAP        5000
#define DOOYA_PRE        8
#define DOOYA_BITS       64
#define DOOYA_REPEATS    3
#define DOOYA_FRAME_PULSES (2 * (DOOYA_PRE + DOOYA_BITS + 2))

static inline uint16_t dooya_encode_frame(LevelDuration* buf, uint16_t pos, uint64_t data) {
    for(uint8_t i = 0; i < DOOYA_PRE; i++) {
        buf[pos++] = level_duration_make(true, DOOYA_SHORT);
        buf[pos++] = level_duration_make(false, DOOYA_LONG);
    }
    buf[pos++] = level_duration_make(true, DOOYA_SYNC_H);
    buf[pos++] = level_duration_make(false, DOOYA_SYNC_L);
    for(int8_t bit = DOOYA_BITS - 1; bit >= 0; bit--) {
        if((data >> bit) & 1) {
            buf[pos++] = level_duration_make(true, DOOYA_LONG);
            buf[pos++] = level_duration_make(false, DOOYA_SHORT);
        } else {
            buf[pos++] = level_duration_make(true, DOOYA_SHORT);
            buf[pos++] = level_duration_make(false, DOOYA_LONG);
        }
    }
    buf[pos++] = level_duration_make(true, DOOYA_SHORT);
    buf[pos++] = level_duration_make(false, DOOYA_GAP);
    return pos;
}
