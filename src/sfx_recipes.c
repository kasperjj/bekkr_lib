/*
 * Synthesized sound effect recipes — see include/bekkr/sfx_recipes.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Pitch sweeps ride the oscillators' bend param (±12 semitones, so an
 * envelope at depth 1 sweeps two octaves); filter sweeps ride a log
 * cutoff, where depth 0.1 is about one octave.
 */
#include <stddef.h>

#include "bekkr/env_ad.h"
#include "bekkr/noise.h"
#include "bekkr/osc.h"
#include "bekkr/patch.h"
#include "bekkr/sfx_recipes.h"
#include "bekkr/svf.h"
#include "bekkr/vca.h"

static const char *const k_names[BK_SFX_NUM_RECIPES] = {
    "coin", "laser", "jump", "blip", "footstep", "hit", "explosion",
};

const char *bk_sfx_recipe_name(bk_sfx_recipe r) {
    return r >= 0 && r < BK_SFX_NUM_RECIPES ? k_names[r] : NULL;
}

/* An attack/decay envelope: attack and decay in s, decay curve -1 .. 1;
 * velocity scales its peak. */
static int env(bk_patch_builder *b, float attack, float decay, float curve) {
    int e = bk_patch_add(b, &bk_env_ad_class, "env");
    bk_patch_set(b, e, BK_ENV_AD_ATTACK, attack);
    bk_patch_set(b, e, BK_ENV_AD_DECAY, decay);
    bk_patch_set(b, e, BK_ENV_AD_DECAY_CURVE, curve);
    bk_patch_set(b, e, BK_ENV_AD_VELOCITY, 1.0f);
    bk_patch_set(b, e, BK_ENV_AD_TRIGGER, (float)BK_ENV_RESET);
    return e;
}

/* An oscillator; with a sweep (semitones from the note at the start back
 * to `end` semitones), an envelope bends it. */
static int osc(bk_patch_builder *b, int wave, float start, float end, float sweep_time, float curve) {
    int o = bk_patch_add(b, &bk_osc_class, "osc");
    bk_patch_set(b, o, BK_OSC_WAVEFORM, (float)wave);
    bk_patch_set(b, o, BK_OSC_BEND, end);
    if (start != end) {
        int e = env(b, 0.0005f, sweep_time, curve);
        bk_patch_set(b, e, BK_ENV_AD_VELOCITY, 0.0f);
        bk_patch_modulate(b, e, 0, o, BK_OSC_BEND, (start - end) / 24.0f);
    }
    return o;
}

/* src → vca (opened by an envelope) → out */
static int amp(bk_patch_builder *b, int src, int out, float attack, float decay, float curve) {
    int v = bk_patch_add(b, &bk_vca_class, "vca");
    int e = env(b, attack, decay, curve);
    bk_patch_set(b, v, BK_VCA_GAIN, 0.0f);
    bk_patch_modulate(b, e, 0, v, BK_VCA_GAIN, 1.0f);
    bk_patch_connect(b, src, 0, v, 0);
    bk_patch_connect(b, v, 0, BK_PATCH_IO, out);
    return e;
}

static int filter(bk_patch_builder *b, int src, int mode, float cutoff, float res) {
    int f = bk_patch_add(b, &bk_svf_class, "filter");
    bk_patch_set(b, f, BK_SVF_MODE, (float)mode);
    bk_patch_set(b, f, BK_SVF_CUTOFF, cutoff);
    bk_patch_set(b, f, BK_SVF_RESONANCE, res);
    bk_patch_connect(b, src, 0, f, 0);
    return f;
}

static int noise(bk_patch_builder *b, int color) {
    int n = bk_patch_add(b, &bk_noise_class, "noise");
    bk_patch_set(b, n, BK_NOISE_COLOR, (float)color);
    bk_patch_set(b, n, BK_NOISE_LEVEL, 1.0f);
    return n;
}

/* Gives a node its note late (delay, s) and transposed (semitones). */
static void delayed(bk_patch_builder *b, int node, float delay, float transpose) {
    bk_note_zone z = BK_NOTE_ZONE_ALL;
    z.delay = delay;
    z.transpose = transpose;
    bk_patch_note_zone(b, node, &z);
}

const bk_unit_class *bk_sfx_recipe_build(bk_sfx_recipe r) {
    const char *name = bk_sfx_recipe_name(r);
    if (!name) return NULL;
    char id[32] = "sfx_";
    for (int i = 0; name[i] && i < 24; i++) id[4 + i] = name[i], id[5 + i] = 0;
    bk_patch_builder *b = bk_patch_builder_new(id, name);
    if (!b) return NULL;
    bk_patch_describe(b, "voice", "A synthesized sound effect (bk_sfx_recipe).");
    int out = bk_patch_add_output(b, "out", "Out");
    switch (r) {
    case BK_SFX_COIN: {
        int o = osc(b, BK_OSC_SQUARE, 0, 0, 0, 0);
        amp(b, filter(b, o, BK_SVF_LOWPASS, 6000.0f, 0.0f), out, 0.001f, 0.07f, 0.0f);
        o = osc(b, BK_OSC_SQUARE, 0, 0, 0, 0);   /* then a fourth up */
        int e = amp(b, filter(b, o, BK_SVF_LOWPASS, 6000.0f, 0.0f), out, 0.001f, 0.4f, -0.6f);
        delayed(b, o, 0.0f, 5.0f);    /* tuned at once: a closed vca still bleeds */
        delayed(b, e, 0.065f, 0.0f);
        break;
    }
    case BK_SFX_LASER: {
        int o = osc(b, BK_OSC_SAW, 12.0f, -12.0f, 0.18f, -0.5f);
        amp(b, filter(b, o, BK_SVF_LOWPASS, 5000.0f, 0.3f), out, 0.0005f, 0.22f, -0.3f);
        break;
    }
    case BK_SFX_JUMP: {
        int o = osc(b, BK_OSC_SQUARE, -5.0f, 12.0f, 0.22f, 0.0f);
        amp(b, filter(b, o, BK_SVF_LOWPASS, 3000.0f, 0.0f), out, 0.002f, 0.22f, -0.3f);
        break;
    }
    case BK_SFX_BLIP: {
        int o = osc(b, BK_OSC_TRIANGLE, 0, 0, 0, 0);
        amp(b, o, out, 0.001f, 0.07f, -0.4f);
        break;
    }
    case BK_SFX_FOOTSTEP: {
        int f = filter(b, noise(b, BK_NOISE_PINK), BK_SVF_BANDPASS, 500.0f, 0.25f);
        int e = env(b, 0.0005f, 0.04f, -0.8f);
        bk_patch_set(b, e, BK_ENV_AD_VELOCITY, 0.0f);
        bk_patch_modulate(b, e, 0, f, BK_SVF_CUTOFF, 0.12f);
        amp(b, f, out, 0.001f, 0.06f, -0.7f);
        break;
    }
    case BK_SFX_HIT: {
        int o = osc(b, BK_OSC_SINE, 7.0f, -12.0f, 0.12f, -0.4f);
        amp(b, o, out, 0.0005f, 0.18f, -0.4f);
        int f = filter(b, noise(b, BK_NOISE_WHITE), BK_SVF_HIGHPASS, 1800.0f, 0.0f);
        amp(b, f, out, 0.0005f, 0.035f, -0.8f);
        break;
    }
    case BK_SFX_EXPLOSION: {
        int f = filter(b, noise(b, BK_NOISE_BROWN), BK_SVF_LOWPASS, 90.0f, 0.15f);
        int e = env(b, 0.002f, 1.1f, -0.5f);
        bk_patch_set(b, e, BK_ENV_AD_VELOCITY, 0.0f);
        bk_patch_modulate(b, e, 0, f, BK_SVF_CUTOFF, 0.6f);
        amp(b, f, out, 0.002f, 1.8f, -0.45f);
        int o = osc(b, BK_OSC_SINE, 0.0f, -12.0f, 0.6f, -0.3f);
        amp(b, o, out, 0.002f, 0.7f, -0.4f);
        break;
    }
    default: break;
    }
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) bk_patch_builder_free(b);
    return c;
}

void bk_sfx_recipe_free(const bk_unit_class *voice) { bk_patch_class_free(voice); }

bk_sfx_def bk_sfx_recipe_def(bk_sfx_recipe r, const bk_unit_class *voice) {
    bk_sfx_def d = BK_SFX_DEF_DEFAULT;
    d.voice = voice;
    d.length = 0.0f;   /* the envelopes don't wait for a note-off */
    switch (r) {
    case BK_SFX_COIN:
        d.key = 83.0f; d.level = -12.0f; d.musical = 1; d.spatial = 0; d.priority = 2;
        d.pitch_spread = 0.0f; d.max_instances = 3;
        break;
    case BK_SFX_LASER:
        d.key = 79.0f; d.level = -12.0f; d.pitch_spread = 1.0f; d.max_instances = 6; d.cooldown = 0.04f;
        break;
    case BK_SFX_JUMP:
        d.key = 62.0f; d.level = -12.0f; d.spatial = 0; d.priority = 1; d.max_instances = 2;
        break;
    case BK_SFX_BLIP:
        d.key = 84.0f; d.level = -10.0f; d.musical = 1; d.spatial = 0; d.priority = 3;
        d.pitch_spread = 0.0f; d.max_instances = 2; d.cooldown = 0.05f;
        break;
    case BK_SFX_FOOTSTEP:
        d.level = -6.0f; d.level_spread = 3.0f; d.max_instances = 4; d.cooldown = 0.08f; d.priority = -1;
        break;
    case BK_SFX_HIT:
        d.key = 45.0f; d.level = -6.0f; d.pitch_spread = 1.5f; d.max_instances = 4; d.priority = 1;
        break;
    case BK_SFX_EXPLOSION:
        d.key = 36.0f; d.level = -3.0f; d.pitch_spread = 2.0f; d.level_spread = 1.5f;
        d.max_instances = 3; d.cooldown = 0.1f; d.priority = 4;
        break;
    default: break;
    }
    return d;
}
