// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "app_api.h"
#include <stddef.h>
// Cast api->io only after checking the model and MACHINE_HOOK_VERSION.
// The base RAM pointer addresses physical RAM. Logical reads follow MEMC.
struct a3000_io {
    struct machine_hook_io base;
    uint32_t size, disc_crc, pc, psr;
    bool (*read_byte)(uint32_t address, uint8_t *out);
    // Optional extension. Mode 13 VIDC coordinates, native mouse deltas.
    int32_t x,y;
    uint32_t mode13;
    bool (*mouse)(int dx,int dy);
    bool (*button)(unsigned code,bool down);
    unsigned save_seq,elite_build,writable;
    void (*save_window)(bool open);
    unsigned jameson_file, jameson_reads;
    // Optional since R40.3. Replaces the current wall-clock mute, zero cancels.
    // Expires on the first plugin frame at or after the deadline. User settings
    // and turbo retain priority. Check size before accessing this field.
    void (*audio_mute_ms)(uint16_t ms);
    void (*note)(unsigned voice,unsigned hz,unsigned ms,unsigned gain);
};

#define A3000_IO_BEFORE_AUDIO offsetof(struct a3000_io, audio_mute_ms)
static inline bool a3000_has_audio_mute(const struct a3000_io *io){
    return io && io->size>=A3000_IO_BEFORE_AUDIO+sizeof io->audio_mute_ms && io->audio_mute_ms;
}

// R40.4 optional mixer. Voices 0..2, 65..2000 Hz, 1..4000 ms, gain 1..100.
// Zero frequency, duration or gain releases the specified voice.
static inline bool a3000_has_notes(const struct a3000_io *io){
    return io && io->size>=offsetof(struct a3000_io,note)+sizeof io->note && io->note;
}
