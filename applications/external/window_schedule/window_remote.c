#include "window_remote.h"

#include <furi.h>
#include <furi_hal.h>
#include <lib/flipper_format/flipper_format.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>
#include <lib/subghz/devices/devices.h>

#define WINDOW_REMOTE_FILE EXT_PATH("apps_data/dooya_remote/remotes.txt")
#define WINDOW_FREQUENCY   433920000
#define WINDOW_TX_LIMIT_MS 750

static bool window_remote_validate(const WindowRemote* remote) {
    static const uint8_t command_bytes[] = {0x0B, 0x23, 0x43};
    const uint64_t address = remote->frames[WindowUp] >> 16;
    const uint16_t channel = (uint16_t)address;
    if((address >> 40) != 0xA3 || channel == 0 || (channel & (channel - 1))) return false;

    for(size_t i = 0; i < WindowCommandCount; i++) {
        const uint64_t frame = remote->frames[i];
        if((frame >> 16) != address || (uint8_t)(frame >> 8) != command_bytes[i]) return false;

        uint8_t checksum = 0;
        for(uint8_t shift = 8; shift < 56; shift += 8) {
            checksum += (uint8_t)(frame >> shift);
        }
        if(checksum != (uint8_t)frame) return false;
    }
    return true;
}

static bool window_remote_read(WindowRemote* remote, FlipperFormat* file, bool legacy) {
    FuriString* value = furi_string_alloc();
    uint32_t version, count;
    bool valid = flipper_format_read_header(file, value, &version) && version == 1 &&
                 furi_string_equal_str(value, "Dooya Remotes") &&
                 flipper_format_read_uint32(file, "Count", &count, 1) && count <= 4;
    bool found = false;
    static const char* const names[] = {"Up", "Stop", "Down"};

    for(uint32_t i = 0; valid && i < count; i++) {
        uint32_t header[3];
        valid = flipper_format_read_string(file, "Remote", value) &&
                flipper_format_read_uint32(file, "Hdr", header, 3) && header[2] <= 8;
        if(!valid) break;

        const bool selected = furi_string_equal_str(value, "Window 1");
        if(selected && found) {
            valid = false;
            break;
        }
        found |= selected;

        for(uint32_t j = 0; valid && j < header[2]; j++) {
            uint32_t data[2];
            valid = flipper_format_read_string(file, "Btn", value) &&
                    flipper_format_read_uint32(file, legacy ? "Cmd" : "Frm", data, legacy ? 1 : 2);
            if(!valid || !selected) continue;

            const uint64_t frame =
                legacy ? ((uint64_t)header[0] << 40) | ((uint64_t)header[1] << 16) |
                             (uint16_t)data[0] :
                         ((uint64_t)data[0] << 32) | data[1];
            for(size_t button = 0; button < WindowCommandCount; button++) {
                if(furi_string_equal_str(value, names[button])) {
                    valid = remote->frames[button] == 0 && frame != 0;
                    remote->frames[button] = frame;
                    break;
                }
            }
        }
    }
    furi_string_free(value);
    return valid && found && window_remote_validate(remote);
}

bool window_remote_load(WindowRemote* remote, Storage* storage) {
    FlipperFormat* file = flipper_format_file_alloc(storage);
    flipper_format_set_strict_mode(file, true);
    bool loaded = false;
    if(flipper_format_file_open_existing(file, WINDOW_REMOTE_FILE)) {
        memset(remote->frames, 0, sizeof(remote->frames));
        loaded = window_remote_read(remote, file, false);
        if(!loaded && flipper_format_rewind(file)) {
            memset(remote->frames, 0, sizeof(remote->frames));
            loaded = window_remote_read(remote, file, true);
        }
    }
    flipper_format_free(file);
    return loaded;
}

static LevelDuration window_remote_yield(void* context) {
    WindowRemote* remote = context;
    if(remote->index == COUNT_OF(remote->pulses)) return level_duration_reset();
    return remote->pulses[remote->index++];
}

bool window_remote_send(WindowRemote* remote, WindowCommand command) {
    uint16_t position = 0;
    for(uint8_t repeat = 0; repeat < DOOYA_REPEATS; repeat++) {
        position = dooya_encode_frame(remote->pulses, position, remote->frames[command]);
    }
    remote->index = 0;

    subghz_devices_init();
    const SubGhzDevice* radio = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
    bool sent = false;
    if(radio) {
        subghz_devices_idle(radio);
        subghz_devices_load_preset(radio, FuriHalSubGhzPresetOok650Async, NULL);
        subghz_devices_set_frequency(radio, WINDOW_FREQUENCY);
        subghz_devices_set_async_mirror_pin(radio, NULL);

        if(subghz_devices_start_async_tx(radio, window_remote_yield, remote)) {
            const uint32_t started = furi_get_tick();
            do {
                sent = subghz_devices_is_async_complete_tx(radio);
                if(!sent) furi_delay_ms(5);
            } while(!sent && furi_get_tick() - started < furi_ms_to_ticks(WINDOW_TX_LIMIT_MS));
            subghz_devices_stop_async_tx(radio);
        }
        subghz_devices_idle(radio);
        subghz_devices_sleep(radio);
    }
    subghz_devices_deinit();
    return sent;
}
