/*
 * Sampled layers: a plucked attack sample over a looped sustain sample,
 * played polyphonically into a plate reverb. Renders to a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * With no input file both samples are "recorded" first by rendering
 * library units into buffers, exactly as a host would load them from
 * disk: a plucked string at C4 and a soft FM tone at C4. Give a WAV
 * file (16- or 24-bit PCM or 32-bit float, mono or stereo) and it
 * replaces the sustain sample; it is assumed to be pitched at C4 and is
 * looped over its middle with a crossfaded seam.
 *
 *   voice (one poly voice per note):
 *     attack   pluck sample, one shot, key tracked
 *     sustain  looped sample, slow attack, long release, from 0.25 to
 *              0.85 of the sample with a 30 % crossfade
 *   instrument: 8-voice poly, stereo spread, into a plate
 *
 * Usage: sampler [out.wav [sustain.wav]]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"

#define SR    48000
#define BLOCK 256

/* ── WAV output (16-bit stereo) ───────────────────────────────────── */

static void put_u32(FILE *f, unsigned v) {
    unsigned char b[4] = { v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255 };
    fwrite(b, 1, 4, f);
}
static void put_u16(FILE *f, unsigned v) {
    unsigned char b[2] = { v & 255, (v >> 8) & 255 };
    fwrite(b, 1, 2, f);
}
static void write_header(FILE *f, int frames) {
    unsigned data_bytes = (unsigned)frames * 4u;
    fwrite("RIFF", 1, 4, f); put_u32(f, 36 + data_bytes);
    fwrite("WAVEfmt ", 1, 8, f); put_u32(f, 16);
    put_u16(f, 1); put_u16(f, 2); put_u32(f, SR); put_u32(f, SR * 4);
    put_u16(f, 4); put_u16(f, 16);
    fwrite("data", 1, 4, f); put_u32(f, data_bytes);
}
static void put_sample(FILE *f, float x) {
    int s = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, x)) * 32767.0f);
    put_u16(f, (unsigned)(s & 0xFFFF));
}

/* ── WAV input: 16/24-bit PCM or 32-bit float, mono or stereo ─────── */

static unsigned get_le(const unsigned char *p, int n) {
    unsigned v = 0;
    for (int i = n - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

/* Loads `path` into a malloc'd interleaved float buffer described by
 * `out`; returns 0 on success. */
static int load_wav(const char *path, bk_sample *out) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    unsigned char h[12], ch[8];
    int format = 0, channels = 0, bits = 0, ok = 0;
    unsigned rate = 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        fprintf(stderr, "%s: not a WAV file\n", path);
        fclose(f);
        return 1;
    }
    while (fread(ch, 1, 8, f) == 8) {
        unsigned size = get_le(ch + 4, 4);
        if (!memcmp(ch, "fmt ", 4)) {
            unsigned char fmt[40];
            unsigned n = size < sizeof fmt ? size : (unsigned)sizeof fmt;
            if (fread(fmt, 1, n, f) != n) break;
            if (size > n) fseek(f, (long)(size - n), SEEK_CUR);
            format = (int)get_le(fmt, 2);
            channels = (int)get_le(fmt + 2, 2);
            rate = get_le(fmt + 4, 4);
            bits = (int)get_le(fmt + 14, 2);
            if (format == 0xFFFE && n >= 26) format = (int)get_le(fmt + 24, 2);   /* extensible */
        } else if (!memcmp(ch, "data", 4)) {
            int bytes = bits / 8;
            if (!(channels == 1 || channels == 2) || !rate ||
                !((format == 1 && (bits == 16 || bits == 24)) || (format == 3 && bits == 32))) {
                fprintf(stderr, "%s: need 16/24-bit PCM or 32-bit float, mono or stereo\n", path);
                break;
            }
            int frames = (int)(size / (unsigned)(bytes * channels));
            unsigned char *raw = (unsigned char *)malloc(size);
            float *data = (float *)malloc((size_t)frames * channels * sizeof(float));
            if (!raw || !data || frames < 1 || fread(raw, 1, size, f) != size) {
                free(raw); free(data);
                fprintf(stderr, "%s: could not read the audio\n", path);
                break;
            }
            for (int i = 0; i < frames * channels; i++) {
                const unsigned char *p = raw + (size_t)i * bytes;
                if (format == 3) { float v; memcpy(&v, p, 4); data[i] = v; }
                else if (bits == 16) data[i] = (float)(int16_t)get_le(p, 2) / 32768.0f;
                else data[i] = (float)((int32_t)(get_le(p, 3) << 8) >> 8) / 8388608.0f;
            }
            free(raw);
            out->data = data;
            out->frames = frames;
            out->channels = channels;
            out->sample_rate = (float)rate;
            out->root_key = 60.0f;
            ok = 1;
            break;
        } else {
            fseek(f, (long)(size + (size & 1)), SEEK_CUR);
        }
    }
    fclose(f);
    if (!ok) fprintf(stderr, "%s: no usable audio\n", path);
    return !ok;
}

/* ── Recording samples from units ─────────────────────────────────── */

static float *record_pluck(int frames) {
    float *buf = (float *)malloc((size_t)frames * sizeof(float));
    size_t size = bk_plucked_string_memory_size(SR);
    void *mem = malloc(size);
    bk_plucked_string s;
    if (!buf || !mem || bk_plucked_string_init(&s, SR, mem, size) != BK_OK) {
        free(buf); free(mem);
        return NULL;
    }
    bk_plucked_string_set_param(&s, BK_PLUCKED_STRING_DECAY, 0.55f);
    bk_plucked_string_set_param(&s, BK_PLUCKED_STRING_HARDNESS, 0.8f);
    bk_plucked_string_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    bk_plucked_string_process(&s, buf, frames);
    free(mem);
    return buf;
}

static float *record_tone(int frames) {
    float *buf = (float *)malloc((size_t)frames * sizeof(float));
    bk_fm_osc o;
    if (!buf || bk_fm_osc_init(&o, SR) != BK_OK) { free(buf); return NULL; }
    bk_fm_osc_set_param(&o, BK_FM_OSC_RATIO, 1.0f);
    bk_fm_osc_set_param(&o, BK_FM_OSC_INDEX, 1.2f);
    bk_fm_osc_note_on(&o, bk_note_to_hz(60.0f), 1.0f);
    bk_fm_osc_process(&o, buf, frames);
    for (int i = 0; i < frames; i++) buf[i] *= 0.5f;
    return buf;
}

/* ── The instrument ───────────────────────────────────────────────── */

typedef struct {
    const bk_unit_class *attack, *sustain, *voice, *poly, *inst;
} instrument;

static const bk_unit_class *build(instrument *in, const bk_sample *pluck, const bk_sample *tone) {
    in->attack = bk_sampler_build(pluck, "pluck", "Pluck");
    in->sustain = bk_sampler_build(tone, "sustain", "Sustain");
    if (!in->attack || !in->sustain) return NULL;

    /* one voice: both samples; a stereo sustain sample is mixed through
     * a pan for the attack so the voice stays stereo either way */
    bk_patch_builder *b = bk_patch_builder_new("sampled_voice", "Sampled Voice");
    int at = bk_patch_add(b, in->attack, "attack");
    int su = bk_patch_add(b, in->sustain, "sustain");
    int ol = bk_patch_add_output(b, "out_left", "Out L");
    int or_ = bk_patch_add_output(b, "out_right", "Out R");
    bk_patch_set(b, at, BK_SAMPLER_MODE, BK_SAMPLER_ONE_SHOT);
    bk_patch_set(b, at, BK_SAMPLER_LEVEL, 0.6f);
    bk_patch_set(b, su, BK_SAMPLER_LOOP, BK_SAMPLER_LOOP_FORWARD);
    bk_patch_set(b, su, BK_SAMPLER_LOOP_START, 0.25f);
    bk_patch_set(b, su, BK_SAMPLER_LOOP_END, 0.85f);
    bk_patch_set(b, su, BK_SAMPLER_LOOP_FADE, 0.3f);
    bk_patch_set(b, su, BK_SAMPLER_START, 0.05f);
    bk_patch_set(b, su, BK_SAMPLER_ATTACK, 0.25f);
    bk_patch_set(b, su, BK_SAMPLER_RELEASE, 1.2f);
    bk_patch_set(b, su, BK_SAMPLER_VELOCITY, 0.4f);
    bk_patch_set(b, su, BK_SAMPLER_LEVEL, 0.7f);
    bk_patch_connect(b, at, 0, BK_PATCH_IO, ol);
    bk_patch_connect(b, at, 0, BK_PATCH_IO, or_);
    bk_patch_connect(b, su, 0, BK_PATCH_IO, ol);
    bk_patch_connect(b, su, in->sustain->num_outputs - 1, BK_PATCH_IO, or_);
    in->voice = bk_patch_build(b);
    if (!in->voice) { fprintf(stderr, "voice: %s\n", bk_patch_error(b)); bk_patch_builder_free(b); return NULL; }

    in->poly = bk_poly_build(in->voice, 8, "sampled", "Sampled");
    if (!in->poly) return NULL;
    b = bk_patch_builder_new("sampled_plate", "Sampled into Plate");
    int p = bk_patch_add(b, in->poly, "poly");
    int pl = bk_patch_add(b, &bk_plate_class, "plate");
    ol = bk_patch_add_output(b, "out_left", "Out L");
    or_ = bk_patch_add_output(b, "out_right", "Out R");
    bk_patch_set(b, p, bk_poly_param_index(in->poly, BK_POLY_PAN_MODE), BK_POLY_PAN_PITCH);
    bk_patch_set(b, p, bk_poly_param_index(in->poly, BK_POLY_PAN_AMOUNT), 0.5f);
    bk_patch_set(b, pl, BK_PLATE_MIX, 0.3f);
    bk_patch_connect(b, p, 0, pl, 0);
    bk_patch_connect(b, p, 1, pl, 1);
    bk_patch_connect(b, pl, 0, BK_PATCH_IO, ol);
    bk_patch_connect(b, pl, 1, BK_PATCH_IO, or_);
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) { fprintf(stderr, "instrument: %s\n", bk_patch_error(b)); bk_patch_builder_free(b); }
    return c;
}

static void free_instrument(instrument *in) {
    bk_patch_class_free(in->inst);
    bk_poly_class_free(in->poly);
    bk_patch_class_free(in->voice);
    bk_sampler_class_free(in->attack);
    bk_sampler_class_free(in->sustain);
}

/* ── The piece ────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "sampler.wav";
    const char *in_path = argc > 2 ? argv[2] : NULL;

    const int pluck_frames = (int)(1.5f * SR), tone_frames = 2 * SR;
    float *pluck_data = record_pluck(pluck_frames);
    if (!pluck_data) return 1;
    bk_sample pluck = { pluck_data, pluck_frames, 1, (float)SR, 60.0f };
    bk_sample tone = { 0 };
    float *tone_data = NULL;
    if (in_path) {
        if (load_wav(in_path, &tone)) { free(pluck_data); return 1; }
        tone_data = (float *)tone.data;
        /* normalize to the level of the recorded tone */
        float m = 0.0f;
        for (int i = 0; i < tone.frames * tone.channels; i++) m = fmaxf(m, fabsf(tone_data[i]));
        if (m > 0.0f) for (int i = 0; i < tone.frames * tone.channels; i++) tone_data[i] *= 0.5f / m;
    } else {
        tone_data = record_tone(tone_frames);
        if (!tone_data) { free(pluck_data); return 1; }
        tone = (bk_sample){ tone_data, tone_frames, 1, (float)SR, 60.0f };
    }

    instrument in = { 0 };
    in.inst = build(&in, &pluck, &tone);
    void *u = in.inst ? bk_unit_new(in.inst, SR) : NULL;
    FILE *f = u ? fopen(path, "wb") : NULL;
    if (!f) {
        if (u) perror(path);
        bk_unit_free(u);
        free_instrument(&in);
        free(pluck_data); free(tone_data);
        return 1;
    }

    /* an arpeggiated progression, each bar's chord held underneath */
    static const int chords[4][4] = {
        { 57, 60, 64, 71 }, { 53, 57, 60, 67 }, { 48, 55, 60, 64 }, { 55, 59, 62, 67 },
    };
    const int step = SR / 6;                 /* eighth notes at 90 BPM */
    const int bars = 8, steps = bars * 8;
    const int frames = steps * step + 5 * SR;
    write_header(f, frames);

    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    int held[4] = { 0 };
    for (int pos = 0, k = 0; pos < frames; ) {
        if (k < steps && pos == k * step) {
            const int *c = chords[(k / 8) % 4];
            if (k % 8 == 0) {                  /* new bar: move the held chord */
                for (int i = 0; i < 4; i++) if (held[i]) in.inst->note_off(u, bk_note_to_hz((float)held[i]));
                for (int i = 0; i < 4; i++) {
                    held[i] = c[i] - 12;
                    in.inst->note_on(u, bk_note_to_hz((float)held[i]), 0.5f);
                }
            }
            int note = c[(k * 3) % 4] + 12 * ((k % 8) >= 4);
            float hz = bk_note_to_hz((float)note);
            in.inst->note_on(u, hz, 0.6f + 0.3f * (float)((k * 5) % 3) / 2.0f);
            in.inst->note_off(u, hz);   /* the pluck is a one shot; the sustain releases */
            k++;
        }
        if (k == steps && pos >= k * step) {
            for (int i = 0; i < 4; i++) if (held[i]) in.inst->note_off(u, bk_note_to_hz((float)held[i]));
            memset(held, 0, sizeof held);
            k++;
        }
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        if (k < steps && k * step - pos < n) n = k * step - pos;
        in.inst->process(u, NULL, (float *[]){ ol, or_ }, n);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
        pos += n;
    }
    fclose(f);
    bk_unit_free(u);
    free_instrument(&in);
    free(pluck_data);
    free(tone_data);
    printf("wrote %s (peak %.2f)\n", path, peak);
    return 0;
}
