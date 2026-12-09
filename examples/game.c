/*
 * An adaptive game soundtrack with sound effects: a simulated minute of
 * play, rendered to a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The music is generative (A minor), in two moods: an exploring loop
 * and a combat loop with its own chords, each written with every layer
 * (pad, bells, bass, kick, hats). When enemies show up the game asks
 * for the combat loop at the next bar; when the last one falls, for the
 * exploring one again. Every loop's chords are written as harmony
 * markers, so the engine knows the chord at every moment.
 *
 * Within a mood, one macro, tension, decides how much of it plays: as
 * it rises the bass fades in, then the kick, then the hats, the drums
 * and bells fill in from their downbeats out (note density), and the
 * pad's reverb tightens. The game moves it: a little when danger is
 * near, all the way as the fight starts, back down as enemies fall.
 *
 * The effects are all synthesized (bekkr/sfx_recipes.h) and played by
 * bk_sfx units on mixer strips of their own:
 *   footsteps   while the player walks, placed under them
 *   coins       musical: tuned to the chord playing, and quantized to
 *               the next sixteenth so pickups land in time
 *   jump        centered, never placed
 *   lasers      enemy fire from where the enemies stand: panned, quieter
 *               and darker the farther they are
 *   hits, explosions   the loud ones, on a strip of their own (a second
 *               bk_sfx): the music bus is keyed from it, so the music
 *               makes way for impacts but not for footsteps
 *   blip        a menu sound at the end, tuned and in time
 *
 * As in examples/generative.c the loop plays both sides: the game
 * (about 60 frames a second, sending commands) and the audio callback
 * (bk_engine_process). In a real game they are two threads.
 *
 * Usage: game [out.wav] [seed]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR     48000
#define BLOCK  256
#define TEMPO  100.0
#define KEY    9      /* A */
#define SCALE  BK_SCALE_MINOR
#define LENGTH 60.0   /* seconds of play */
#define TICK   (1.0 / 60.0)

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

static uint32_t rnd(uint32_t *s) {   /* the example's own choices */
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
    return *s;
}
static float frand(uint32_t *s) { return (float)(rnd(s) >> 8) / 16777216.0f; }

/* ── Sound effects ────────────────────────────────────────────────── */

typedef struct {
    const bk_unit_class *voice[BK_SFX_NUM_RECIPES];
    int fx[BK_SFX_NUM_RECIPES];   /* effect index per recipe, in its unit */
    const bk_unit_class *sfx, *impacts;
} effects;

static int is_impact(int r) { return r == BK_SFX_HIT || r == BK_SFX_EXPLOSION; }

/* Two units: impacts (which the music ducks under) and everything else. */
static int build_effects(effects *x) {
    bk_sfx_builder *b[2] = { bk_sfx_builder_new("sfx", "Sound Effects", 20),
                             bk_sfx_builder_new("impacts", "Impacts", 8) };
    for (int r = 0; r < BK_SFX_NUM_RECIPES; r++) {
        x->voice[r] = bk_sfx_recipe_build((bk_sfx_recipe)r);
        if (!x->voice[r]) return 0;
        bk_sfx_def d = bk_sfx_recipe_def((bk_sfx_recipe)r, x->voice[r]);
        x->fx[r] = bk_sfx_add(b[is_impact(r)], bk_sfx_recipe_name((bk_sfx_recipe)r), &d);
    }
    for (int i = 0; i < 2; i++) {
        const bk_unit_class *c = bk_sfx_build(b[i]);
        if (!c) { fprintf(stderr, "sfx: %s\n", bk_sfx_error(b[i])); bk_sfx_builder_free(b[i]); }
        if (i) x->impacts = c; else x->sfx = c;
    }
    return x->sfx && x->impacts;
}

/* ── The mix ──────────────────────────────────────────────────────── */

typedef struct { int pad, bell, bass, kick, hat, music, verb, sfx, impacts; } strips;

static const bk_unit_class *build_mix(const bk_unit_class *pad, const bk_unit_class *bell,
                                      const bk_unit_class *bass, const effects *fx, strips *s) {
    bk_mixer_builder *m = bk_mixer_builder_new("game", "Game");
    s->music = bk_mixer_add_bus(m, "music", BK_MIXER_MASTER);
    s->verb  = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    s->pad   = bk_mixer_add_source(m, "pad", pad, s->music);
    s->bell  = bk_mixer_add_source(m, "bell", bell, s->music);
    s->bass  = bk_mixer_add_source(m, "bass", bass, s->music);
    s->kick  = bk_mixer_add_source(m, "kick", &bk_kick_class, s->music);
    s->hat   = bk_mixer_add_source(m, "hat", &bk_hat_class, s->music);
    s->sfx   = bk_mixer_add_source(m, "sfx", fx->sfx, BK_MIXER_MASTER);
    s->impacts = bk_mixer_add_source(m, "impacts", fx->impacts, BK_MIXER_MASTER);

    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_SHAPE, 0.4f);
    bk_mixer_source_set(m, s->kick, BK_KICK_DECAY, 0.3f);
    bk_mixer_source_set(m, s->hat, BK_HAT_DECAY, 0.035f);
    bk_mixer_set(m, s->pad, BK_MIXER_LEVEL, -3.0f);
    bk_mixer_set(m, s->bell, BK_MIXER_LEVEL, -3.0f);
    bk_mixer_set(m, s->bell, BK_MIXER_PAN, 0.2f);
    bk_mixer_set(m, s->bass, BK_MIXER_LEVEL, -80.0f);   /* bass, kick, hats: tension brings them in */
    bk_mixer_set(m, s->kick, BK_MIXER_LEVEL, -80.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_LEVEL, -80.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_PAN, -0.25f);
    bk_mixer_set(m, s->sfx, BK_MIXER_LEVEL, 0.0f);

    int plate = bk_mixer_insert(m, s->verb, &bk_plate_class, "plate");
    bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
    bk_mixer_insert_set(m, plate, BK_PLATE_DECAY, 0.8f);
    bk_mixer_set(m, s->verb, BK_MIXER_LEVEL, -6.0f);
    bk_mixer_send(m, s->pad, s->verb, -8.0f, 0);
    bk_mixer_send(m, s->bell, s->verb, -5.0f, 0);
    bk_mixer_send(m, s->sfx, s->verb, -20.0f, 0);   /* a little room around the effects */
    bk_mixer_send(m, s->impacts, s->verb, -16.0f, 0);

    /* the music makes way for impacts */
    int duck = bk_mixer_insert(m, s->music, &bk_compressor_class, "duck");
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_THRESHOLD, -34.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RATIO, 4.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RELEASE, 0.5f);
    bk_mixer_sidechain(m, duck, s->impacts, 0);

    int lim = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_maximizer_class, "limiter");
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_DRIVE, 6.0f);
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_CEILING, -1.0f);

    const bk_unit_class *c = bk_mixer_build(m);
    if (!c) { fprintf(stderr, "mixer: %s\n", bk_mixer_error(m)); bk_mixer_builder_free(m); }
    return c;
}

/* ── Music: two moods, recomposed each time they come back ────────── */

static bk_sequence *compose(int combat, uint32_t seed, const strips *s) {
    static const int calm[2][4] = { { 0, 5, 2, 6 }, { 0, 3, 5, 4 } };     /* i VI III VII, i iv VI v */
    static const int fight[2][4] = { { 0, 0, 5, 6 }, { 0, 6, 5, 4 } };    /* i i VI VII, i VII VI v */
    uint32_t r = seed * 2654435761u + 977u;
    const int *prog = combat ? fight[rnd(&r) % 2] : calm[rnd(&r) % 2];
    const double len = 16.0;
    bk_sequence *seq = bk_sequence_new(len);

    bk_seq_place pad = { 0.0, len, 4.0, 0.98, combat ? 0.75f : 0.6f, s->pad };
    bk_seq_progression(seq, KEY, SCALE, prog, 4, 4, 3, BK_VOICING_CLOSE, 1, &pad);   /* + markers */
    for (int bar = 0; bar < 4; bar++) {
        double t0 = 4.0 * bar;
        int chord[4];
        int n = bk_chord_diatonic(KEY, SCALE, prog[bar], 3, 5, chord, 4);
        bk_sequence *arp = bk_sequence_new(len);
        bk_seq_place ap = { t0, t0 + 4.0, combat ? 0.25 : 0.5, 0.5, 0.7f, s->bell };
        bk_seq_arpeggio(arp, chord, n, combat ? BK_ARP_UP_DOWN : BK_ARP_RANDOM, 2, &ap, rnd(&r));
        bk_seq_thin(arp, 0.85f, rnd(&r));   /* tension thins them further */
        bk_seq_humanize(arp, 0.01, 0.2f, rnd(&r));
        bk_sequence_merge(seq, arp, 0.0);
        bk_sequence_free(arp);
        {   /* bass on a euclidean pulse, around the chord's root */
            int pulse[8];
            bk_euclid(pulse, 8, combat ? 5 : 3, 0);
            bk_sequence *bass = bk_sequence_new(len);
            bk_seq_place bp = { t0, t0 + 4.0, 0.5, 0.7, 0.9f, s->bass };
            bk_seq_walk(bass, KEY, SCALE, 1, -1, 2, 1, pulse, 8, &bp, rnd(&r));
            bk_seq_transpose_scale(bass, KEY, SCALE, prog[bar]);
            bk_sequence_merge(seq, bass, 0.0);
            bk_sequence_free(bass);
        }
    }
    bk_seq_place d = { 0.0, len, 0.25, 0.5, 1.0f, s->kick };
    bk_seq_euclid(seq, 16, combat ? 7 : 5, 0, &d, 60.0f);
    d.target = s->hat; d.velocity = 0.75f;
    bk_seq_euclid(seq, 16, combat ? 13 : 11, 1, &d, 60.0f);
    return seq;
}

/* ── Tension: one control for how much of the music plays ─────────── */

static int map_tension(bk_engine *e, const bk_unit_class *mix, const strips *s, int player) {
    int t = bk_engine_add_macro(e, 0.1f);
    const struct { int strip; float from, to, level; } fades[3] = {
        { s->bass, 0.15f, 0.45f, -16.0f },   /* the bass comes in first */
        { s->kick, 0.3f, 0.6f, -13.0f },     /* then the kick */
        { s->hat, 0.45f, 0.8f, -10.0f },     /* then the hats */
    };
    for (int i = 0; i < 3; i++) {
        bk_macro_map m = { BK_MACRO_PARAM, 0, bk_mixer_param_index(mix, fades[i].strip, BK_MIXER_LEVEL),
                           fades[i].from, fades[i].to, -80.0f, fades[i].level, BK_MACRO_FADE };
        bk_engine_macro_map(e, t, &m);
    }
    const struct { int strip; float from, lo; } dens[3] = {
        { s->kick, 0.3f, 0.3f }, { s->hat, 0.45f, 0.5f }, { s->bell, 0.0f, 0.4f },
    };
    for (int i = 0; i < 3; i++) {   /* drums and bells fill in from the downbeats out */
        bk_macro_map m = { BK_MACRO_DENSITY, player, dens[i].strip, dens[i].from, 1.0f, dens[i].lo, 1.0f,
                           BK_MACRO_LINEAR };
        bk_engine_macro_map(e, t, &m);
    }
    bk_macro_map verb = { BK_MACRO_PARAM, 0, bk_mixer_send_param_index(mix, s->pad, s->verb), 0.0f, 1.0f,
                          -6.0f, -16.0f, BK_MACRO_LINEAR };   /* tighter as it builds */
    bk_engine_macro_map(e, t, &verb);
    return t;
}

/* ── The game ─────────────────────────────────────────────────────── */

/* Positions are relative to the player, who is also the listener. */

typedef struct { float x, y; double next_shot; int alive; } enemy;

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "game.wav";
    uint32_t seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1u;
    const int frames = (int)((LENGTH + 4.0) * SR);

    effects fx = { { NULL }, { 0 }, NULL, NULL };
    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *bell = bk_bell_build();
    const bk_unit_class *bass = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    strips s;
    const bk_unit_class *mix = pad && bell && bass && build_effects(&fx) ? build_mix(pad, bell, bass, &fx, &s) : NULL;
    bk_engine *e = mix ? bk_engine_new(mix, SR) : NULL;
    FILE *f = e ? fopen(path, "wb") : NULL;
    int ok = f != NULL;
    if (!ok) {
        if (e) perror(path);
        goto done;
    }
    if (mix->seed) mix->seed(bk_engine_unit(e), seed);
    int music = bk_engine_add_player(e);   /* player 0: also where the harmony comes from */
    int tension = map_tension(e, mix, &s, music);
    bk_engine_tempo(e, TEMPO, BK_NOW);
    bk_engine_queue(e, music, compose(0, seed, &s), BK_NOW);
    bk_engine_play(e, 1);

    uint32_t r = seed * 747796405u + 1u;
    double next_step = 1.0, next_coin = 3.0, next_jump = 7.5, game_t = 0.0;
    int combat = 0, foot = 0, coin_run = 0, menu = 0;
    enemy foes[4];
    for (int i = 0; i < 4; i++) foes[i].alive = 0;
    double fight_at = 17.0, explode_at[4] = { 26.0, 30.5, 34.0, 38.0 };
    int uneasy = 0;

    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    write_header(f, frames);
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        double now = (double)pos / SR;
        for (; game_t <= now && game_t < LENGTH; game_t += TICK) {   /* game frames */
            const int walking = game_t > 0.8 && game_t < 52.0 && !(game_t > 24.0 && game_t < 39.0);
            if (!walking) {   /* standing still: steps and jumps resume when walking does */
                next_step = game_t + 0.3;
                if (next_jump < game_t + 2.0) next_jump = game_t + 2.0;
            }
            if (walking && game_t >= next_step) {   /* footsteps alternate under the player */
                bk_engine_sfx(e, s.sfx, fx.fx[BK_SFX_FOOTSTEP], foot ? 0.4f : -0.4f, 0.3f,
                              (frand(&r) - 0.5f) * 3.0f, 0.6f + 0.3f * frand(&r), BK_NOW);
                foot ^= 1;
                next_step += 0.42 + 0.04 * frand(&r);
            }
            if (!combat && game_t >= next_coin && game_t < 50.0) {   /* a run of coins climbing */
                bk_engine_sfx(e, s.sfx, fx.fx[BK_SFX_COIN], 0.0f, 0.0f, 2.0f * (float)coin_run, 0.9f,
                              BK_NEXT_SIXTEENTH);
                coin_run = coin_run < 4 && frand(&r) < 0.7f ? coin_run + 1 : 0;
                next_coin += coin_run ? 0.3 : 2.0 + 2.5 * frand(&r);
            }
            if (game_t >= next_jump && walking) {
                bk_engine_sfx(e, s.sfx, fx.fx[BK_SFX_JUMP], 0.0f, 0.0f, 0.0f, 0.9f, BK_NOW);
                next_jump += 4.0 + 4.0 * frand(&r);
            }
            if (!uneasy && game_t >= 10.0) {   /* something is near: the bass creeps in */
                uneasy = 1;
                bk_engine_macro(e, tension, 0.35f, 6.0, BK_NEXT_BAR);
            }
            if (!combat && game_t >= fight_at && fight_at < 40.0) {   /* enemies arrive */
                combat = 1;
                bk_engine_macro(e, tension, 1.0f, 2.4, BK_NEXT_BAR);   /* full on over a bar */
                for (int i = 0; i < 4; i++)
                    foes[i] = (enemy){ (i % 2 ? 1.0f : -1.0f) * (3.0f + 12.0f * frand(&r)),
                                       10.0f + 25.0f * frand(&r), game_t + 0.6 * i + frand(&r), 1 };
                bk_engine_queue(e, music, compose(1, seed + 1, &s), BK_NEXT_BAR);
            }
            if (combat) {
                int left = 0;
                for (int i = 0; i < 4; i++) {
                    enemy *o = &foes[i];
                    if (!o->alive) continue;
                    left++;
                    if (o->y > 2.0f) o->y -= 1.2f * (float)TICK;   /* closing in */
                    if (game_t >= o->next_shot) {
                        bk_engine_sfx(e, s.sfx, fx.fx[BK_SFX_LASER], o->x, o->y, 0.0f, 0.8f, BK_NOW);
                        o->next_shot += 0.35 + 0.9 * frand(&r);
                    }
                    if (game_t >= explode_at[i] - 1.2 && game_t < explode_at[i] - 1.2 + TICK)
                        bk_engine_sfx(e, s.impacts, fx.fx[BK_SFX_HIT], o->x, o->y, 0.0f, 1.0f, BK_NOW);
                    if (game_t >= explode_at[i]) {
                        bk_engine_sfx(e, s.impacts, fx.fx[BK_SFX_EXPLOSION], o->x, o->y, 0.0f, 1.0f, BK_NOW);
                        o->alive = 0;
                        left--;
                        if (left > 0) bk_engine_macro(e, tension, 0.55f + 0.15f * (float)left, 3.0, BK_NOW);
                    }
                }
                if (!left) {   /* the last one fell: calm again, from the next bar */
                    combat = 0;
                    fight_at = 1e9;
                    next_coin = game_t + 1.5;
                    bk_engine_queue(e, music, compose(0, seed + 2, &s), BK_NEXT_BAR);
                    bk_engine_macro(e, tension, 0.1f, 12.0, BK_NEXT_BAR);   /* settling down slowly */
                }
            }
            if (game_t >= 54.0 && menu < 3 && game_t >= 54.0 + 0.6 * menu) {   /* menu blips */
                bk_engine_sfx(e, s.sfx, fx.fx[BK_SFX_BLIP], 0.0f, 0.0f, (float)(menu * 3), 0.8f,
                              BK_NEXT_EIGHTH);
                menu++;
            }
        }
        if (now >= LENGTH) bk_engine_play(e, 0);
        bk_engine_collect(e);

        bk_engine_process(e, NULL, (float *[]){ ol, or_ }, n);   /* the audio side */
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    fclose(f);
    printf("wrote %s: %g s of play at %g BPM, seed %u (peak %.2f, %d effects skipped, %d dropped)\n",
           path, LENGTH, TEMPO, (unsigned)seed, peak,
           bk_sfx_skipped(bk_mixer_source(mix, bk_engine_unit(e), s.sfx)) +
               bk_sfx_skipped(bk_mixer_source(mix, bk_engine_unit(e), s.impacts)),
           bk_engine_dropped(e));
done:
    bk_engine_free(e);
    bk_mixer_class_free(mix);
    bk_sfx_class_free(fx.sfx);
    bk_sfx_class_free(fx.impacts);
    for (int i = 0; i < BK_SFX_NUM_RECIPES; i++) bk_sfx_recipe_free(fx.voice[i]);
    bk_poly_class_free(bass);
    bk_chord_instrument_free(pad);
    bk_chord_instrument_free(bell);
    return ok ? 0 : 1;
}
