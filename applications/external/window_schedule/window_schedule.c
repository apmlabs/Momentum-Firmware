#include "window_remote.h"

#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <lib/flipper_format/flipper_format.h>

#define WINDOW_SETTINGS_DIR EXT_PATH("apps_data/window_schedule")
#define WINDOW_SETTINGS     WINDOW_SETTINGS_DIR "/timing.txt"
#define WINDOW_PENDING      WINDOW_SETTINGS_DIR "/timing.tmp"
#define WINDOW_MIN_MS       500u
#define WINDOW_MAX_MS       120000u

typedef enum {
    WindowIdle,
    WindowPrepareCalibration,
    WindowPrepareTest,
    WindowPrepareArm,
    WindowCalibrating,
    WindowOpening,
} WindowMode;

typedef struct {
    WindowMode mode;
    bool ready;
    bool armed;
    uint32_t travel_ms;
    DateTime now;
    const char* message;
} WindowScreen;

typedef struct {
    WindowScreen state;
    WindowScreen screen;
    FuriMutex* screen_lock;
    FuriMessageQueue* events;
    ViewPort* viewport;
    Storage* storage;
    WindowRemote remote;
    uint32_t motion_start;
    uint32_t last_open;
    uint32_t last_close;
} WindowSchedule;

static uint32_t window_load_timing(Storage* storage) {
    FlipperFormat* file = flipper_format_file_alloc(storage);
    FuriString* header = furi_string_alloc();
    uint32_t version, duration;
    bool valid = flipper_format_file_open_existing(file, WINDOW_SETTINGS) &&
                 flipper_format_read_header(file, header, &version) && version == 1 &&
                 furi_string_equal_str(header, "Window Schedule") &&
                 flipper_format_read_uint32(file, "HalfTravelMs", &duration, 1) &&
                 duration >= WINDOW_MIN_MS && duration <= WINDOW_MAX_MS;
    flipper_format_free(file);
    furi_string_free(header);
    return valid ? duration : 0;
}

static bool window_save_timing(Storage* storage, uint32_t duration) {
    storage_simply_mkdir(storage, WINDOW_SETTINGS_DIR);
    FlipperFormat* file = flipper_format_file_alloc(storage);
    const bool written = flipper_format_file_open_always(file, WINDOW_PENDING) &&
                         flipper_format_write_header_cstr(file, "Window Schedule", 1) &&
                         flipper_format_write_uint32(file, "HalfTravelMs", &duration, 1) &&
                         flipper_format_file_close(file);
    flipper_format_free(file);
    return written && storage_common_rename(storage, WINDOW_PENDING, WINDOW_SETTINGS) == FSE_OK;
}

static void window_draw(Canvas* canvas, void* context) {
    WindowSchedule* app = context;
    furi_mutex_acquire(app->screen_lock, FuriWaitForever);
    const WindowScreen screen = app->screen;
    furi_mutex_release(app->screen_lock);

    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 10, "Window 1 Schedule");
    canvas_set_font(canvas, FontSecondary);

    if(!screen.ready) {
        canvas_draw_str(canvas, 0, 24, "Window 1 buttons missing");
        canvas_draw_str(canvas, 0, 36, "Open and exit Dooya Remote");
        canvas_draw_str(canvas, 0, 48, "Needs Up, Stop and Down");
        canvas_draw_str(canvas, 0, 62, "Back: exit");
    } else if(screen.mode == WindowCalibrating || screen.mode == WindowOpening) {
        canvas_draw_str(canvas, 0, 25, "Opening Window 1...");
        if(screen.mode == WindowCalibrating) {
            canvas_draw_str(canvas, 0, 39, "Press OK at halfway to save");
        }
        canvas_draw_str(canvas, 0, 60, "Back: stop and pause");
    } else if(screen.mode != WindowIdle) {
        canvas_draw_str(canvas, 0, 25, "Close Window 1 fully first.");
        const char* label = "OK: arm daily schedule";
        if(screen.mode == WindowPrepareCalibration) label = "OK: start calibration";
        if(screen.mode == WindowPrepareTest) label = "OK: test halfway opening";
        canvas_draw_str(canvas, 0, 41, label);
        canvas_draw_str(canvas, 0, 60, "Back: cancel");
    } else {
        char clock_line[27];
        snprintf(
            clock_line,
            sizeof(clock_line),
            "%s  %02u:%02u",
            screen.armed ? "Armed" : "Paused",
            screen.now.hour,
            screen.now.minute);
        canvas_draw_str(canvas, 0, 21, "08:00 half / 23:00 close");
        canvas_draw_str(canvas, 0, 31, clock_line);
        canvas_draw_str(canvas, 0, 41, screen.message);
        if(screen.armed) {
            canvas_draw_str(canvas, 0, 61, "OK: pause  Back: exit");
        } else {
            canvas_draw_str(
                canvas, 0, 51, screen.travel_ms ? "Up: calibrate  Right: test" : "Up: calibrate");
            canvas_draw_str(
                canvas, 0, 61, screen.travel_ms ? "OK: arm  Down: close" : "Down: close");
        }
    }
}

static void window_refresh(WindowSchedule* app) {
    furi_mutex_acquire(app->screen_lock, FuriWaitForever);
    app->screen = app->state;
    furi_mutex_release(app->screen_lock);
    view_port_update(app->viewport);
}

static void window_input(InputEvent* event, void* context) {
    WindowSchedule* app = context;
    if(event->type == InputTypePress) {
        furi_message_queue_put(app->events, &event->key, 0);
    }
}

static bool window_stop(WindowSchedule* app) {
    // Retry a failed transmit once. The radio reports TX completion, not motor position.
    return window_remote_send(&app->remote, WindowStop) ||
           window_remote_send(&app->remote, WindowStop);
}

static void window_finish_open(WindowSchedule* app, bool cancelled) {
    const bool calibration = app->state.mode == WindowCalibrating;
    const uint32_t elapsed =
        (uint64_t)(furi_get_tick() - app->motion_start) * 1000 / furi_kernel_get_tick_frequency();
    const bool stopped = window_stop(app);
    app->state.mode = WindowIdle;

    if(!stopped || cancelled) {
        app->state.armed = false;
        app->state.message = stopped ? "Stopped" : "STOP failed: use remote";
    } else if(!calibration) {
        app->state.message = "Halfway STOP sent";
    } else if(elapsed < WINDOW_MIN_MS || elapsed > WINDOW_MAX_MS) {
        app->state.message = "Timing out of range";
    } else if(window_save_timing(app->storage, elapsed)) {
        app->state.travel_ms = elapsed;
        app->state.message = "Saved. Close before test.";
    } else {
        app->state.message = "Could not save timing";
    }
}

static void window_begin_open(WindowSchedule* app, bool calibration) {
    app->motion_start = furi_get_tick();
    if(window_remote_send(&app->remote, WindowUp)) {
        app->state.mode = calibration ? WindowCalibrating : WindowOpening;
    } else {
        const bool stopped = window_stop(app);
        app->state.mode = WindowIdle;
        app->state.armed = false;
        app->state.message = stopped ? "OPEN radio error" : "Radio error: use remote";
    }
}

static void window_close(WindowSchedule* app) {
    if(window_remote_send(&app->remote, WindowDown)) {
        app->state.message = "CLOSE sent";
    } else {
        app->state.armed = false;
        app->state.message = "CLOSE radio error";
    }
}

static uint32_t window_day(const DateTime* time) {
    return (uint32_t)time->year * 10000 + time->month * 100 + time->day;
}

static void window_arm(WindowSchedule* app) {
    DateTime now;
    furi_hal_rtc_get_datetime(&now);
    app->state.mode = WindowIdle;
    if(!datetime_validate_datetime(&now)) {
        app->state.message = "Set the Kiisu clock first";
        return;
    }

    // Arming inside a scheduled minute must never cause immediate movement.
    const uint32_t day = window_day(&now);
    if(now.hour == 8 && now.minute == 0 && day > app->last_open) app->last_open = day;
    if(now.hour == 23 && now.minute == 0 && day > app->last_close) app->last_close = day;
    app->state.armed = true;
    app->state.message = "Leave app open";
}

static bool window_handle_key(WindowSchedule* app, InputKey key) {
    WindowScreen* state = &app->state;
    switch(state->mode) {
    case WindowCalibrating:
    case WindowOpening:
        if(key == InputKeyBack || (key == InputKeyOk && state->mode == WindowCalibrating)) {
            window_finish_open(app, key == InputKeyBack);
        }
        break;
    case WindowPrepareCalibration:
    case WindowPrepareTest:
    case WindowPrepareArm:
        if(key == InputKeyBack) {
            state->mode = WindowIdle;
        } else if(key == InputKeyOk) {
            if(state->mode == WindowPrepareArm) {
                window_arm(app);
            } else {
                window_begin_open(app, state->mode == WindowPrepareCalibration);
            }
        }
        break;
    case WindowIdle:
        if(key == InputKeyBack) return false;
        if(!state->ready) break;

        if(state->armed) {
            if(key == InputKeyOk) {
                state->armed = false;
                state->message = "Schedule paused";
            }
        } else if(key == InputKeyUp) {
            state->mode = WindowPrepareCalibration;
        } else if(key == InputKeyRight && state->travel_ms) {
            state->mode = WindowPrepareTest;
        } else if(key == InputKeyOk && state->travel_ms) {
            state->mode = WindowPrepareArm;
        } else if(key == InputKeyDown) {
            window_close(app);
        }
        break;
    }
    return true;
}

static void window_check_schedule(WindowSchedule* app) {
    WindowScreen* state = &app->state;
    if(!state->armed) return;
    if(!datetime_validate_datetime(&state->now)) {
        state->armed = false;
        state->message = "Clock invalid. Paused.";
        return;
    }
    if(state->now.minute != 0) return;

    const uint32_t day = window_day(&state->now);
    if(state->now.hour == 8 && day > app->last_open) {
        app->last_open = day;
        window_begin_open(app, false);
    } else if(state->now.hour == 23 && day > app->last_close) {
        app->last_close = day;
        window_close(app);
    }
}

int32_t window_schedule_app(void* context) {
    UNUSED(context);
    WindowSchedule* app = calloc(1, sizeof(WindowSchedule));
    app->storage = furi_record_open(RECORD_STORAGE);
    app->state.ready = window_remote_load(&app->remote, app->storage);
    app->state.travel_ms = window_load_timing(app->storage);
    app->state.message = app->state.travel_ms ? "Timing saved" : "Calibrate before arming";
    furi_hal_rtc_get_datetime(&app->state.now);
    app->screen = app->state;

    app->screen_lock = furi_mutex_alloc(FuriMutexTypeNormal);
    app->events = furi_message_queue_alloc(8, sizeof(InputKey));
    app->viewport = view_port_alloc();
    view_port_draw_callback_set(app->viewport, window_draw, app);
    view_port_input_callback_set(app->viewport, window_input, app);
    Gui* gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(gui, app->viewport, GuiLayerFullscreen);

    while(true) {
        const bool moving =
            app->state.mode == WindowCalibrating || app->state.mode == WindowOpening;
        InputKey key;
        bool refresh = false;
        if(furi_message_queue_get(app->events, &key, furi_ms_to_ticks(moving ? 20 : 250)) ==
           FuriStatusOk) {
            if(!window_handle_key(app, key)) break;
            refresh = true;
        }

        if(app->state.mode == WindowOpening &&
           furi_get_tick() - app->motion_start >= furi_ms_to_ticks(app->state.travel_ms)) {
            window_finish_open(app, false);
            refresh = true;
        } else if(
            app->state.mode == WindowCalibrating &&
            furi_get_tick() - app->motion_start >= furi_ms_to_ticks(WINDOW_MAX_MS)) {
            window_finish_open(app, true);
            refresh = true;
        }

        DateTime now;
        furi_hal_rtc_get_datetime(&now);
        if(now.minute != app->state.now.minute || now.hour != app->state.now.hour ||
           now.day != app->state.now.day || now.month != app->state.now.month ||
           now.year != app->state.now.year) {
            app->state.now = now;
            if(app->state.mode == WindowIdle) window_check_schedule(app);
            refresh = true;
        }

        if(refresh) window_refresh(app);
    }

    gui_remove_view_port(gui, app->viewport);
    view_port_free(app->viewport);
    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_STORAGE);
    furi_message_queue_free(app->events);
    furi_mutex_free(app->screen_lock);
    free(app);
    return 0;
}
