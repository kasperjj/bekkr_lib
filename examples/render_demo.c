/*
 * Renders a short demo through a small effects chain and writes it to a
 * 16-bit stereo WAV file:
 *
 *   saw oscillator → ladder filter (swept) → delay → plate reverb
 *
 * Usage: render_demo [out.wav]
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR      48000
#define SECONDS 8

static void put_u32(FILE *f, unsigned v) {
    unsigned char b[4] = { v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255 };
    fwrite(b, 1, 4, f);
}
static void put_u16(FILE *f, unsigned v) {
    unsigned char b[2] = { v & 255, (v >> 8) & 255 };
    fwrite(b, 1, 2, f);
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "demo.wav";
    const int frames = SR * SECONDS;
    const float bpm = 120.0f;

    /* Units are plain structs; the delay and plate need host memory. */
    bk_osc osc;
    bk_ladder filter;
    bk_delay delay;
    bk_plate plate;

    size_t delay_size = bk_delay_memory_size(SR, 1.0f);
    size_t plate_size = bk_plate_memory_size(SR);
    void *delay_mem = malloc(delay_size);
    void *plate_mem = malloc(plate_size);
    if (!delay_mem || !plate_mem) return 1;

    bk_osc_init(&osc, SR);
    bk_ladder_init(&filter, SR);
    bk_delay_init(&delay, SR, delay_mem, delay_size);
    bk_plate_init(&plate, SR, plate_mem, plate_size);

    bk_osc_set_param(&osc, BK_OSC_WAVEFORM, BK_OSC_SAW);
    bk_osc_set_param(&osc, BK_OSC_GLIDE, 0.02f);
    bk_ladder_set_param(&filter, BK_LADDER_RESONANCE, 0.75f);
    bk_ladder_set_param(&filter, BK_LADDER_DRIVE, 6.0f);
    bk_delay_set_param(&delay, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, bpm));
    bk_delay_set_param(&delay, BK_DELAY_FEEDBACK, 0.5f);
    bk_delay_set_param(&delay, BK_DELAY_MIX, 0.3f);
    bk_plate_set_param(&plate, BK_PLATE_MIX, 0.25f);

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    unsigned data_bytes = (unsigned)frames * 4u;
    fwrite("RIFF", 1, 4, f); put_u32(f, 36 + data_bytes);
    fwrite("WAVEfmt ", 1, 8, f); put_u32(f, 16);
    put_u16(f, 1); put_u16(f, 2); put_u32(f, SR); put_u32(f, SR * 4);
    put_u16(f, 4); put_u16(f, 16);
    fwrite("data", 1, 4, f); put_u32(f, data_bytes);

    static const int pattern[8] = { 45, 57, 48, 57, 52, 57, 55, 60 };
    const int step_frames = (int)(bk_beats_to_seconds(0.25f, bpm) * SR);

    for (int i = 0; i < frames; i++) {
        int step = i / step_frames;
        int in_step = i % step_frames;
        if (in_step == 0)
            bk_osc_set_param(&osc, BK_OSC_FREQUENCY, bk_note_to_hz((float)pattern[step % 8]));

        /* Slow filter sweep, modulated per sample. */
        float t = (float)i / SR;
        float sweep = 0.5f - 0.5f * cosf(2.0f * 3.14159265f * t / SECONDS * 2.0f);
        bk_ladder_set_param(&filter, BK_LADDER_CUTOFF, 150.0f * powf(40.0f, sweep));

        /* Simple per-step decay envelope. */
        float env = expf(-(float)in_step / (0.08f * SR));
        float x = 0.7f * env * bk_osc_tick(&osc);
        x = bk_ladder_tick(&filter, x);
        x = bk_delay_tick(&delay, x);
        float l = x, r = x;
        bk_plate_tick(&plate, &l, &r);

        int sl = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, l)) * 32767.0f);
        int sr = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, r)) * 32767.0f);
        put_u16(f, (unsigned)(sl & 0xFFFF));
        put_u16(f, (unsigned)(sr & 0xFFFF));
    }
    fclose(f);
    free(delay_mem);
    free(plate_mem);
    printf("wrote %s\n", path);
    return 0;
}
