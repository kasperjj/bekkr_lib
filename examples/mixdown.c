/*
 * A small song mixed with bk_mixer: channel strips grouped into a drum
 * bus, two send/return buses (a plate and an echo that also feeds the
 * plate), and a master with glue compression and a limiter. Renders to
 * a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   kick ──┐
 *   snare ─┼─ drums bus ─────────────────────┐
 *   hat ───┘                                 │
 *   keys (pad poly) ─────────────────────────┼─ master: glue ─ limiter ─ out
 *   bass (legato sub): duck, keyed by the kick ┤
 *   verb bus: plate, 100 % wet  ◀── snare, keys, echo
 *   echo bus: delay, 100 % wet  ◀── hat, keys
 *
 * The song is a bk_sequence (notes for each strip, automation for the
 * mixer), played by a bk_sequence_player against a transport. The mix
 * moves like a mix would, through automation lanes: the keys fade in over the first two bars, the drums enter at
 * bar 3, bar 7 solos the drum bus (the keys' reverb tail keeps ringing,
 * since returns are never silenced by solo), bar 8 brings everything back.
 *
 * Usage: mixdown [out.wav]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"

#define SR    48000
#define BLOCK 128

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

/* ── The mix ──────────────────────────────────────────────────────── */

typedef struct { int kick, snare, hat, keys, bass, drums, verb, echo, duck, glue, lufs; } strips;

static const bk_unit_class *build_mix(const bk_unit_class *pad, const bk_unit_class *bass, strips *s) {
    bk_mixer_builder *m = bk_mixer_builder_new("mixdown", "Mixdown");
    s->drums = bk_mixer_add_bus(m, "drums", BK_MIXER_MASTER);
    s->verb  = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    s->echo  = bk_mixer_add_bus(m, "echo", BK_MIXER_MASTER);
    s->kick  = bk_mixer_add_source(m, "kick", &bk_kick_class, s->drums);
    s->snare = bk_mixer_add_source(m, "snare", &bk_snare_class, s->drums);
    s->hat   = bk_mixer_add_source(m, "hat", &bk_hat_class, s->drums);
    s->keys  = bk_mixer_add_source(m, "keys", pad, BK_MIXER_MASTER);
    s->bass  = bk_mixer_add_source(m, "bass", bass, BK_MIXER_MASTER);

    /* sources */
    bk_mixer_source_set(m, s->bass, bk_poly_param_index(bass, BK_POLY_MODE), BK_POLY_MODE_LEGATO);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_GLIDE, 0.05f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_OCTAVE, 0.0f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_SHAPE, 0.25f);
    bk_mixer_source_set(m, s->hat, BK_HAT_DECAY, 0.05f);

    /* strips */
    bk_mixer_set(m, s->kick, BK_MIXER_LEVEL, -3.0f);
    bk_mixer_set(m, s->snare, BK_MIXER_LEVEL, -6.0f);
    bk_mixer_set(m, s->snare, BK_MIXER_PAN, -0.1f);
    bk_mixer_set(m, s->hat, BK_MIXER_LEVEL, -14.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_PAN, 0.35f);
    bk_mixer_set(m, s->drums, BK_MIXER_LEVEL, -2.0f);
    bk_mixer_set(m, s->keys, BK_MIXER_LEVEL, -80.0f);       /* faded in while playing */
    bk_mixer_set(m, s->bass, BK_MIXER_LEVEL, -7.0f);

    /* returns: fully wet effects, the return level on the bus fader */
    int plate = bk_mixer_insert(m, s->verb, &bk_plate_class, "plate");
    bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
    bk_mixer_insert_set(m, plate, BK_PLATE_DECAY, 0.8f);
    bk_mixer_expose_insert(m, plate, BK_PLATE_DECAY);
    int delay = bk_mixer_insert(m, s->echo, &bk_delay_class, "delay");   /* mono: runs as a pair */
    bk_mixer_insert_set(m, delay, BK_DELAY_MIX, 1.0f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, 100.0f));
    bk_mixer_insert_set(m, delay, BK_DELAY_FEEDBACK, 0.35f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TONE, 3500.0f);
    bk_mixer_set(m, s->verb, BK_MIXER_LEVEL, -4.0f);
    bk_mixer_set(m, s->echo, BK_MIXER_LEVEL, -6.0f);

    /* sends */
    bk_mixer_send(m, s->snare, s->verb, -10.0f, 0);
    bk_mixer_send(m, s->keys, s->verb, -6.0f, 0);
    bk_mixer_send(m, s->keys, s->echo, -14.0f, 0);
    bk_mixer_send(m, s->hat, s->echo, -8.0f, 0);
    bk_mixer_send(m, s->echo, s->verb, -8.0f, 0);   /* echoes into the plate */

    /* sidechain: the kick pushes the bass down, so the two don't pile up */
    int duck = s->duck = bk_mixer_insert(m, s->bass, &bk_compressor_class, "duck");
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_THRESHOLD, -24.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RATIO, 6.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_ATTACK, 0.001f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RELEASE, 0.12f);
    bk_mixer_sidechain(m, duck, s->kick, 1);   /* pre-fader: the kick's fader doesn't move it */

    /* master: glue, then the limiter last */
    int glue = s->glue = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_THRESHOLD, -14.0f);
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_RATIO, 2.0f);
    int lim = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_maximizer_class, "limiter");
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_DRIVE, 3.0f);
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_CEILING, -1.0f);
    /* and a loudness meter after everything, to see what a delivery check would */
    s->lufs = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_loudness_meter_class, "lufs");

    const bk_unit_class *c = bk_mixer_build(m);
    if (!c) { fprintf(stderr, "mixer: %s\n", bk_mixer_error(m)); bk_mixer_builder_free(m); }
    return c;
}

/* ── The song ─────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "mixdown.wav";
    const int bars = 8;   /* at 100 BPM */
    const int frames = (int)(bars * 4 * 60.0f / 100.0f * SR) + 5 * (int)SR;

    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *bass = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    strips s;
    const bk_unit_class *mix = pad && bass ? build_mix(pad, bass, &s) : NULL;
    void *u = mix ? bk_unit_new(mix, SR) : NULL;
    FILE *f = u ? fopen(path, "wb") : NULL;
    if (!f) {
        if (u) perror(path);
        bk_unit_free(u);
        bk_mixer_class_free(mix);
        bk_poly_class_free(bass);
        bk_chord_instrument_free(pad);
        return 1;
    }

    /* The song as a sequence: notes for each strip, and automation for
     * the mixer (target 0) on the same beat timeline. */
    const double song = 4.0 * bars;
    bk_sequence *seq = bk_sequence_new(song);
    /* keys: Am7 Fmaj7 G7 Em7, a chord a bar (C major degrees vi IV V iii) */
    static const int degrees[4] = { 5, 3, 4, 2 };
    bk_seq_place keys = { 0.0, song, 4.0, 3.75 / 4.0, 0.8f, s.keys };
    bk_seq_progression(seq, 0, BK_SCALE_MAJOR, degrees, 4, 4, 3, BK_VOICING_CLOSE, 0, &keys);
    /* bass: the root on every beat, an octave up on the third */
    static const int roots[4] = { 33, 29, 31, 28 };
    for (int b = 0; b < bars; b++)
        for (int q = 0; q < 4; q++)
            bk_sequence_add_note(seq, 4.0 * b + q, 0.875, (float)(roots[b % 4] + (q == 2 ? 12 : 0)),
                                 0.9f, s.bass);
    /* drums from bar 3, sixteenth-note rhythms */
    static const int kick[16]  = { 1,0,0,0, 0,0,0,0, 1,0,1,0, 0,0,0,0 };
    static const int snare[16] = { 0,0,0,0, 1,0,0,0, 0,0,0,0, 1,0,0,0 };
    static const int hat_on[4] = { 1,0,0,0 }, hat_off[4] = { 0,0,1,0 };
    bk_seq_place drum = { 8.0, song, 0.25, 0.5, 1.0f, s.kick };
    bk_seq_rhythm(seq, kick, 16, &drum, 60.0f);
    drum.target = s.snare; drum.velocity = 0.9f;
    bk_seq_rhythm(seq, snare, 16, &drum, 60.0f);
    drum.target = s.hat;
    bk_seq_rhythm(seq, hat_on, 4, &drum, 60.0f);
    drum.velocity = 0.6f;
    bk_seq_rhythm(seq, hat_off, 4, &drum, 60.0f);
    /* automation: fade the keys in over two bars; solo the drum bus in bar 7 */
    int fade = bk_sequence_lane(seq, 0, bk_mixer_param_index(mix, s.keys, BK_MIXER_LEVEL));
    bk_seq_ramp(seq, fade, 0.0, 8.0, -40.0f, -9.0f, BK_SEQ_LINEAR);
    int solo = bk_sequence_lane(seq, 0, bk_mixer_param_index(mix, s.drums, BK_MIXER_SOLO));
    bk_sequence_add_point(seq, solo, 0.0, 0.0f, BK_SEQ_STEP);
    bk_sequence_add_point(seq, solo, 24.0, 1.0f, BK_SEQ_STEP);
    bk_sequence_add_point(seq, solo, 28.0, 0.0f, BK_SEQ_STEP);

    bk_sequence_player *player = bk_sequence_player_new(SR);
    bk_sequence_player_set_loop(player, 0);
    bk_sequence_player_queue(player, seq, BK_SEQ_SWITCH_NOW);
    write_header(f, frames);
    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    /* The host's clock: the player reads it for the song position, the
     * mixer passes it to every tempo-aware unit. */
    bk_transport tp = { 100.0, 0.0, 1, 4, 4, NULL };
    bk_event ev[256];
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        int ne = bk_sequence_player_render(player, &tp, n, ev, 256);
        bk_unit_process_events(mix, u, NULL, (float *[]){ ol, or_ }, n, ev, ne, &tp);
        bk_transport_advance(&tp, n, SR);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    bk_sequence_player_free(player);   /* frees the sequence too */
    fclose(f);

    /* the meters, as a host's UI thread would read them */
    static const char *const names[] = { "master", "drums", "verb", "echo", "kick", "snare", "hat", "keys", "bass" };
    printf("%-7s %9s %9s %9s %6s\n", "strip", "max peak", "pre max", "rms", "corr");
    for (int k = 0; k < 9; k++) {
        bk_level_reading post, pre;
        bk_stereo_reading st;
        bk_mixer_meter_level(mix, u, k, 0, NULL, &post);
        bk_mixer_meter_level(mix, u, k, 1, NULL, &pre);
        bk_mixer_meter_stereo(mix, u, k, 0, NULL, &st);
        printf("%-7s %+8.1f  %+8.1f  %+8.1f  %+5.2f\n", names[k],
               fmaxf(post.max_peak[0], post.max_peak[1]), fmaxf(pre.max_peak[0], pre.max_peak[1]),
               fmaxf(post.rms[0], post.rms[1]), st.correlation);
    }
    bk_meter_kind kind;
    const bk_unit_class *gc = bk_mixer_insert_class(mix, s.glue);
    bk_dynamics_reading gr;
    bk_gr_meter_read((const bk_gr_meter *)gc->meter(bk_mixer_insert_unit(mix, u, s.glue, 0), 0, &kind), NULL, &gr);
    const bk_unit_class *dc = bk_mixer_insert_class(mix, s.duck);
    bk_dynamics_reading dg;
    bk_gr_meter_read((const bk_gr_meter *)dc->meter(bk_mixer_insert_unit(mix, u, s.duck, 0), 0, &kind), NULL, &dg);
    bk_loudness_reading lr;
    bk_loudness_meter_read(&((bk_loudness_meter_unit *)bk_mixer_insert_unit(mix, u, s.lufs, 0))->meter, NULL, &lr);
    printf("bass duck (kick sidechain): deepest gain reduction %.1f dB\n", dg.max_gain_reduction);
    printf("glue: deepest gain reduction %.1f dB\n", gr.max_gain_reduction);
    printf("loudness: integrated %.1f LUFS, range %.1f LU, max short-term %.1f LUFS, true peak %.1f dBTP\n",
           lr.integrated, lr.range, lr.max_short_term, fmaxf(lr.true_peak[0], lr.true_peak[1]));
    bk_unit_free(u);
    bk_mixer_class_free(mix);
    bk_poly_class_free(bass);
    bk_chord_instrument_free(pad);
    printf("wrote %s (peak %.2f)\n", path, peak);
    return 0;
}
