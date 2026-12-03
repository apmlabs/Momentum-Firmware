#pragma once

#include <storage/storage.h>
#include "../dooya_remote/dooya_frame.h"

typedef enum {
    WindowUp,
    WindowStop,
    WindowDown,
    WindowCommandCount,
} WindowCommand;

typedef struct {
    uint64_t frames[WindowCommandCount];
    LevelDuration pulses[DOOYA_REPEATS * DOOYA_FRAME_PULSES];
    volatile uint16_t index;
} WindowRemote;

bool window_remote_load(WindowRemote* remote, Storage* storage);
bool window_remote_send(WindowRemote* remote, WindowCommand command);
