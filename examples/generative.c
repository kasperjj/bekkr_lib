/*
 * Generative music in code: a four-bar loop in D dorian, recomposed on
 * every pass from seeded choices and handed to a sequence player to
 * take over exactly at the loop point. Renders to a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Each pass picks a chord progression, voice-leads a pad through it,
 * walks a bassline around each chord's root on a euclidean pulse,
 * arpeggiates the chords on a bell (thinned and humanized), and lays
 * euclidean drums under it whose rotations drift from pass to pass.
 * An automation lane sweeps the bell's echo send. The arrangement
 * builds up and thins out again over the passes.
 *
 * The composing runs between blocks here; in a real host it would run
 * on another thread, handing sequences over with the same calls.
 *
 * Usage: generative [out.wav] [seed]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR     48000
#define BLOCK  128
#define TEMPO  92.0
#define LOOP   16.0   /* beats: four bars */
#define PASSES 7
#define KEY    2      /* D */
#define SCALE  BK_SCALE_DORIAN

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

typedef struct { int pad, bass, bell, kick, hat, rim, drums, verb, echo, bell_echo; } strips;

static const bk_unit_class *build_mix(const bk_unit_class *pad, const bk_unit_class *bass,
                                      const bk_unit_class *bell, strips *s) {
    bk_mixer_builder *m = bk_mixer_builder_new("generative", "Generative");
    s->drums = bk_mixer_add_bus(m, "drums", BK_MIXER_MASTER);
    s->verb  = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    s->echo  = bk_mixer_add_bus(m, "echo", BK_MIXER_MASTER);
    s->kick  = bk_mixer_add_source(m, "kick", &bk_kick_class, s->drums);
    s->hat   = bk_mixer_add_source(m, "hat", &bk_hat_class, s->drums);
    s->rim   = bk_mixer_add_source(m, "rim", &bk_rim_class, s->drums);
    s->pad   = bk_mixer_add_source(m, "pad", pad, BK_MIXER_MASTER);
    s->bass  = bk_mixer_add_source(m, "bass", bass, BK_MIXER_MASTER);
    s->bell  = bk_mixer_add_source(m, "bell", bell, BK_MIXER_MASTER);

    bk_mixer_source_set(m, s->bass, bk_poly_param_index(bass, BK_POLY_MODE), BK_POLY_MODE_LEGATO);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_GLIDE, 0.04f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_OCTAVE, 0.0f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_SHAPE, 0.35f);
    bk_mixer_source_set(m, s->kick, BK_KICK_DECAY, 0.35f);
    bk_mixer_source_set(m, s->hat, BK_HAT_DECAY, 0.04f);
    bk_mixer_source_set(m, s->rim, BK_RIM_TUNE, 1400.0f);

    bk_mixer_set(m, s->kick, BK_MIXER_LEVEL, -4.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_LEVEL, -17.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_PAN, 0.3f);
    bk_mixer_set(m, s->rim, BK_MIXER_LEVEL, -16.0f);
    bk_mixer_set(m, s->rim, BK_MIXER_PAN, -0.4f);
    bk_mixer_set(m, s->pad, BK_MIXER_LEVEL, -13.0f);
    bk_mixer_set(m, s->bass, BK_MIXER_LEVEL, -9.0f);
    bk_mixer_set(m, s->bell, BK_MIXER_LEVEL, -15.0f);
    bk_mixer_set(m, s->bell, BK_MIXER_PAN, -0.15f);

    int plate = bk_mixer_insert(m, s->verb, &bk_plate_class, "plate");
    bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
    bk_mixer_insert_set(m, plate, BK_PLATE_DECAY, 0.85f);
    int delay = bk_mixer_insert(m, s->echo, &bk_delay_class, "delay");
    bk_mixer_insert_set(m, delay, BK_DELAY_MIX, 1.0f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, (float)TEMPO));
    bk_mixer_insert_set(m, delay, BK_DELAY_FEEDBACK, 0.45f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TONE, 3000.0f);
    bk_mixer_set(m, s->verb, BK_MIXER_LEVEL, -5.0f);
    bk_mixer_set(m, s->echo, BK_MIXER_LEVEL, -7.0f);

    bk_mixer_send(m, s->pad, s->verb, -8.0f, 0);
    bk_mixer_send(m, s->bell, s->verb, -6.0f, 0);
    bk_mixer_send(m, s->bell, s->echo, -12.0f, 0);   /* swept by automation */
    bk_mixer_send(m, s->rim, s->echo, -10.0f, 0);
    bk_mixer_send(m, s->echo, s->verb, -10.0f, 0);

    int duck = bk_mixer_insert(m, s->bass, &bk_compressor_class, "duck");
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_THRESHOLD, -26.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RATIO, 5.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RELEASE, 0.15f);
    bk_mixer_sidechain(m, duck, s->kick, 1);

    int glue = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_THRESHOLD, -16.0f);
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_RATIO, 2.0f);
    int lim = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_maximizer_class, "limiter");
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_DRIVE, 2.0f);
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_CEILING, -1.0f);

    const bk_unit_class *c = bk_mixer_build(m);
    if (!c) { fprintf(stderr, "mixer: %s\n", bk_mixer_error(m)); bk_mixer_builder_free(m); return NULL; }
    s->bell_echo = bk_mixer_send_param_index(c, s->bell, s->echo);
    return c;
}

/* ── Composing one pass ───────────────────────────────────────────── */

static uint32_t rnd(uint32_t *s) {   /* the example's own choices */
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
    return *s;
}

static bk_sequence *compose(int pass, uint32_t seed, const strips *s) {
    static const int progressions[4][4] = {
        { 0, 3, 6, 0 },   /* i  IV  VII i  */
        { 0, 4, 3, 6 },   /* i  v   IV  VII */
        { 5, 3, 0, 4 },   /* vi IV  i   v  */
        { 0, 2, 3, 4 },   /* i  III IV  v  */
    };
    uint32_t r = seed * 2654435761u + (uint32_t)pass * 40503u + 1u;
    const int *prog = progressions[rnd(&r) % 4];
    const int drums = pass >= 1 && pass < PASSES - 1, bells = pass >= 2;
    bk_sequence *seq = bk_sequence_new(LOOP);

    /* pad: a chord a bar, voice-led */
    bk_seq_place pad = { 0.0, LOOP, 4.0, 0.98, 0.7f, s->pad };
    bk_seq_progression(seq, KEY, SCALE, prog, 4, 4, 3, BK_VOICING_CLOSE, 1, &pad);

    for (int bar = 0; bar < 4; bar++) {
        double t0 = 4.0 * bar;
        /* bass: a walk on a euclidean eighth pulse, moved onto the chord */
        int pulse[8];
        bk_euclid(pulse, 8, 3 + (int)(rnd(&r) % 3), 0);
        bk_sequence *bass = bk_sequence_new(LOOP);
        bk_seq_place bp = { t0, t0 + 4.0, 0.5, 0.85, 0.9f, s->bass };
        bk_seq_walk(bass, KEY, SCALE, 1, -2, 4, 2, pulse, 8, &bp, rnd(&r));
        bk_seq_transpose_scale(bass, KEY, SCALE, prog[bar]);
        bk_sequence_merge(seq, bass, 0.0);
        bk_sequence_free(bass);

        /* bell: the chord's tones, arpeggiated, some left out */
        if (bells) {
            int chord[4];
            int n = bk_chord_diatonic(KEY, SCALE, prog[bar], 4, 5, chord, 4);
            static const bk_arp_pattern pats[3] = { BK_ARP_UP, BK_ARP_UP_DOWN, BK_ARP_RANDOM };
            bk_sequence *arp = bk_sequence_new(LOOP);
            bk_seq_place ap = { t0, t0 + 4.0, bar % 2 ? 0.25 : 0.5, 0.6, 0.75f, s->bell };
            bk_seq_arpeggio(arp, chord, n, pats[rnd(&r) % 3], 2, &ap, rnd(&r));
            bk_seq_thin(arp, pass == PASSES - 1 ? 0.35f : 0.75f, rnd(&r));
            bk_seq_humanize(arp, 0.012, 0.2f, rnd(&r));
            bk_sequence_merge(seq, arp, 0.0);
            bk_sequence_free(arp);
        }
    }

    /* drums: euclidean patterns whose rotations drift each pass */
    if (drums) {
        bk_seq_place d = { 0.0, LOOP, 0.25, 0.5, 1.0f, s->kick };
        bk_seq_euclid(seq, 16, 4, 0, &d, 60.0f);
        bk_sequence *hats = bk_sequence_new(LOOP);
        d.target = s->hat; d.velocity = 0.8f;
        bk_seq_euclid(hats, 16, 9 + (int)(rnd(&r) % 4), pass % 3, &d, 60.0f);
        bk_seq_swing(hats, 0.25, 0.4f);
        bk_seq_humanize(hats, 0.005, 0.3f, rnd(&r));
        bk_sequence_merge(seq, hats, 0.0);
        bk_sequence_free(hats);
        d.target = s->rim; d.velocity = 0.7f;
        bk_seq_euclid(seq, 16, 3, 2 + pass, &d, 60.0f);
    }

    /* automation: the bell's echo send breathes over two bars */
    int lane = bk_sequence_lane(seq, 0, s->bell_echo);
    bk_seq_lane_wave(seq, lane, BK_SEQ_WAVE_SINE, 0.0, LOOP, 8.0, -30.0f, -6.0f, 0);
    return seq;
}

/* ── Rendering ────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "generative.wav";
    uint32_t seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1u;
    const double beats = LOOP * PASSES;
    const int frames = (int)(beats * 60.0 / TEMPO * SR) + 6 * SR;

    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *bell = bk_bell_build();
    const bk_unit_class *bass = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    strips s;
    const bk_unit_class *mix = pad && bell && bass ? build_mix(pad, bass, bell, &s) : NULL;
    void *u = mix ? bk_unit_new(mix, SR) : NULL;
    bk_sequence_player *player = u ? bk_sequence_player_new(SR) : NULL;
    FILE *f = player ? fopen(path, "wb") : NULL;
    if (!f) {
        if (player) perror(path);
        bk_sequence_player_free(player);
        bk_unit_free(u);
        bk_mixer_class_free(mix);
        bk_poly_class_free(bass);
        bk_chord_instrument_free(pad);
        bk_chord_instrument_free(bell);
        return 1;
    }
    if (mix->seed) mix->seed(u, seed);

    bk_sequence_player_queue(player, compose(0, seed, &s), BK_SEQ_SWITCH_NOW);
    int composed = 1;
    bk_transport tp = { TEMPO, 0.0, 1, 4, 4 };
    bk_event ev[512];
    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    write_header(f, frames);
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        /* halfway through each pass, write the next one */
        if (composed < PASSES && tp.beat >= LOOP * (composed - 0.5)) {
            bk_sequence_free(bk_sequence_player_queue(player, compose(composed, seed, &s),
                                                      BK_SEQ_SWITCH_AT_LOOP));
            composed++;
        }
        bk_sequence *old;
        while ((old = bk_sequence_player_retired(player))) bk_sequence_free(old);
        if (tp.beat >= beats) tp.playing = 0;   /* the end: the player lets go */

        int ne = bk_sequence_player_render(player, &tp, n, ev, 512);
        bk_unit_process_events(mix, u, NULL, (float *[]){ ol, or_ }, n, ev, ne, &tp);
        bk_transport_advance(&tp, n, SR);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    fclose(f);
    printf("wrote %s: %d passes of %g beats at %g BPM, seed %u (peak %.2f, %d events dropped)\n", path,
           PASSES, LOOP, TEMPO, (unsigned)seed, peak, bk_sequence_player_dropped(player));
    bk_sequence_player_free(player);
    bk_unit_free(u);
    bk_mixer_class_free(mix);
    bk_poly_class_free(bass);
    bk_chord_instrument_free(pad);
    bk_chord_instrument_free(bell);
    return 0;
}
