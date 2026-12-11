/*
 * bk_library synths: a fixed synth architecture, described musically,
 * compiled into a patch, a poly and an effects chain.
 * See include/bekkr/library.h and docs/format.md.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * One voice (a bk_patch inside a bk_poly):
 *
 *   osc_a, osc_b, sub, noise ─► levels ─► filter1 ─► filter2 ─► amp ─► level
 *                                    └──► filter1 ─┐
 *                                    └──► filter2 ─┴► (parallel)
 *
 * with envelopes env2 / env3, LFOs lfo1 / lfo2, four macros and the
 * per-voice key, velocity and random signals as modulation sources.
 * Every modulation (the matrix, each filter's envelope amount and key
 * tracking) runs through a `combine` node whose gain is the amount, so
 * amounts are params: they can be turned while notes play, and a game
 * can automate them. After the poly, a stereo effects chain (mono
 * effects run as a left / right pair).
 *
 * Every knob is an exposed param named "<section>.<param>" (e.g.
 * "filter1.cutoff", "mod3.amount", "fx2.mix"), the same in the voice
 * and in the instrument.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"
#include "library_internal.h"

/* ── The menus ────────────────────────────────────────────────────── */

typedef struct {
    const char *id, *name;
    const bk_unit_class *unit;
    const char *hidden;          /* params the synth drives itself, space separated */
    const char *fixed;           /* a param the type sets, or NULL */
    float fixed_value;
    const char *track;           /* filters: the param key tracking and the envelope move */
} kind_t;

static const kind_t k_oscs[] = {
    { "basic", "Basic", &bk_osc_class, "frequency glide bend detune", NULL, 0, NULL },
    { "stacked_saw", "Stacked Saw", &bk_saw_stack_class, "frequency glide bend", NULL, 0, NULL },
    { "pulse", "Pulse", &bk_pulse_osc_class, "frequency glide bend detune", NULL, 0, NULL },
    { "fm", "FM", &bk_fm_osc_class, "frequency glide", NULL, 0, NULL },
    { "morph", "Morph", &bk_morph_osc_class, "frequency glide bend detune", NULL, 0, NULL },
    { "pd", "Phase Distortion", &bk_phase_distortion_class, "frequency glide bend detune", NULL, 0, NULL },
    { "additive", "Additive", &bk_additive_class, "frequency bend", NULL, 0, NULL },
    { "formant", "Formant", &bk_formant_osc_class, "frequency bend", NULL, 0, NULL },
};

static const kind_t k_filters[] = {
    { "lp24", "Low-pass 24", &bk_ladder_class, "slope", "slope", 1.0f, "cutoff" },
    { "lp12", "Low-pass 12", &bk_ladder_class, "slope", "slope", 0.0f, "cutoff" },
    { "lp", "Low-pass SVF", &bk_svf_class, "mode", "mode", 0.0f, "cutoff" },
    { "hp", "High-pass", &bk_svf_class, "mode", "mode", 1.0f, "cutoff" },
    { "bp", "Band-pass", &bk_svf_class, "mode", "mode", 2.0f, "cutoff" },
    { "notch", "Notch", &bk_svf_class, "mode", "mode", 3.0f, "cutoff" },
    { "comb", "Comb", &bk_comb_resonator_class, "", NULL, 0, "frequency" },
    { "formant", "Formant", &bk_formant_filter_class, "", NULL, 0, "formant1" },
};

static const kind_t k_fxs[] = {
    { "distortion", "Distortion", &bk_distort_class, "", NULL, 0, NULL },
    { "saturate", "Saturate", &bk_saturate_class, "", NULL, 0, NULL },
    { "fold", "Wavefold", &bk_wavefolder_class, "", NULL, 0, NULL },
    { "crush", "Bitcrush", &bk_bitcrusher_class, "", NULL, 0, NULL },
    { "chorus", "Chorus", &bk_chorus_class, "", NULL, 0, NULL },
    { "flanger", "Flanger", &bk_flanger_class, "", NULL, 0, NULL },
    { "phaser", "Phaser", &bk_phaser_class, "", NULL, 0, NULL },
    { "delay", "Delay", &bk_delay_class, "", NULL, 0, NULL },
    { "hall", "Hall", &bk_hall_class, "", NULL, 0, NULL },
    { "plate", "Plate", &bk_plate_class, "", NULL, 0, NULL },
    { "room", "Room", &bk_room_class, "", NULL, 0, NULL },
    { "eq", "EQ", &bk_parametric_eq_class, "", NULL, 0, NULL },
    { "compressor", "Compressor", &bk_compressor_class, "sidechain key_filter", NULL, 0, NULL },
    { "width", "Width", &bk_stereo_width_class, "", NULL, 0, NULL },
};

#define COUNT(a) ((int)(sizeof(a) / sizeof(a[0])))

static const kind_t *menu(bk_synth_slot slot, int *n) {
    switch (slot) {
    case BK_SYNTH_OSC: *n = COUNT(k_oscs); return k_oscs;
    case BK_SYNTH_FILTER: *n = COUNT(k_filters); return k_filters;
    case BK_SYNTH_FX: *n = COUNT(k_fxs); return k_fxs;
    }
    *n = 0;
    return NULL;
}

static const kind_t *kind_at(bk_synth_slot slot, int i) {
    int n;
    const kind_t *k = menu(slot, &n);
    return k && i >= 0 && i < n ? &k[i] : NULL;
}

int bk_synth_type_count(bk_synth_slot slot) {
    int n;
    menu(slot, &n);
    return n;
}
const char *bk_synth_type_id(bk_synth_slot slot, int i) { return kind_at(slot, i) ? kind_at(slot, i)->id : NULL; }
const char *bk_synth_type_name(bk_synth_slot slot, int i) { return kind_at(slot, i) ? kind_at(slot, i)->name : NULL; }
const bk_unit_class *bk_synth_type_unit(bk_synth_slot slot, int i) { return kind_at(slot, i) ? kind_at(slot, i)->unit : NULL; }

static int word_in(const char *list, const char *w) {
    size_t n = strlen(w);
    for (const char *p = list; p && *p;) {
        while (*p == ' ') p++;
        size_t m = strcspn(p, " ");
        if (m == n && strncmp(p, w, n) == 0) return 1;
        p += m;
    }
    return 0;
}

int bk_synth_type_shows(bk_synth_slot slot, int i, const char *param) {
    const kind_t *k = kind_at(slot, i);
    return k && param && bk_param_find(k->unit, param) >= 0 && !word_in(k->hidden, param);
}

int bk_synth_type_find(bk_synth_slot slot, const char *id) {
    int n;
    const kind_t *k = menu(slot, &n);
    for (int i = 0; id && i < n; i++)
        if (strcmp(k[i].id, id) == 0) return i;
    return -1;
}

static const char *const k_sources[] = { "amp", "env2", "env3", "lfo1", "lfo2", "velocity", "key", "random",
                                         "macro1", "macro2", "macro3", "macro4" };
#define NUM_SOURCES COUNT(k_sources)

int bk_synth_source_count(void) { return NUM_SOURCES; }
const char *bk_synth_source(int i) { return i >= 0 && i < NUM_SOURCES ? k_sources[i] : NULL; }

/* ── Building ─────────────────────────────────────────────────────── */

#define MAX_MODS 8
#define MAX_FX 6
#define NUM_MACROS 4
#define ABSENT (-2)   /* a section not in this synth (-1 is BK_PATCH_IO) */

typedef struct {
    bk_library *lib;
    const bk_json *item;
    const char *path;
    bk_patch_builder *b;
    int failed;
    /* voice nodes, -1 when absent */
    int amp_env, env[2], lfo[2], macro[NUM_MACROS];
    int in_pitch, in_vel, in_rand;          /* patch input ports */
    int glide_ex;                           /* the exposed "voice.glide", or -1 */
} vctx;

static int vfail(vctx *v, const char *path, const char *fmt, const char *a) {
    if (!v->failed) bkl_fail(v->lib, path, fmt, a);
    v->failed = 1;
    return -1;
}

/* Exposes node param `param` as "<sec>.<param>", named "<Sec> <Name>". */
static int expose(vctx *v, const char *sec, const char *secname, int node, const bk_unit_class *cls, int param,
                  const char *as) {
    char id[96], name[128];
    snprintf(id, sizeof(id), "%s.%s", sec, as ? as : cls->params[param].id);
    snprintf(name, sizeof(name), "%s %s", secname, cls->params[param].name);
    int ex = bk_patch_expose(v->b, id, name, node, param);
    if (ex < 0) vfail(v, v->path, "%s", bk_patch_error(v->b));
    return ex;
}

/* Sets the unit params a section gives (keys other than `own`), warns
 * about unknown keys, and exposes every param the kind shows. */
static void section_params(vctx *v, const bk_json *sec, const char *secid, const char *secname, const char *path,
                           int node, const kind_t *k, const char *own) {
    for (int i = 0; i < bk_json_size(sec) && !v->failed; i++) {
        const char *key = bk_json_key(sec, i);
        if (strcmp(key, "ui") == 0 || word_in(own, key)) continue;
        int p = bk_param_find(k->unit, key);
        if (p < 0 || word_in(k->hidden, key)) { bkl_warn(v->lib, path, "unknown key '%s' (ignored)", key); continue; }
        float val;
        if (!bkl_param_value(v->lib, &k->unit->params[p], bk_json_at(sec, i), &val, path)) { v->failed = 1; return; }
        bk_patch_set(v->b, node, p, val);
    }
    if (k->fixed) bk_patch_set(v->b, node, bk_param_find(k->unit, k->fixed), k->fixed_value);
    for (int p = 0; p < k->unit->num_params && !v->failed; p++)
        if (!word_in(k->hidden, k->unit->params[p].id)) expose(v, secid, secname, node, k->unit, p, NULL);
}

static double numf(vctx *v, const bk_json *o, const char *key, double def, const char *path) {
    double x = def;
    if (!v->failed && !bkl_num_field(v->lib, o, key, def, &x, path)) v->failed = 1;
    return x;
}

static int boolf(vctx *v, const bk_json *o, const char *key, int def, const char *path) {
    int x = def;
    if (!v->failed && !bkl_bool_field(v->lib, o, key, def, &x, path)) v->failed = 1;
    return x;
}

/* A section is on if present, unless it says "on": false. */
static int section_on(vctx *v, const bk_json *sec, const char *path) {
    return sec && boolf(v, sec, "on", 1, path);
}

/* A gain node set to `level`, exposed as "<sec>.level". */
static int level_node(vctx *v, const char *sec, const char *secname, float level) {
    char nm[64];
    snprintf(nm, sizeof(nm), "%s_level", sec);
    int g = bk_patch_add(v->b, &bk_gain_class, nm);
    bk_patch_set(v->b, g, BK_GAIN_GAIN, level);
    expose(v, sec, secname, g, &bk_gain_class, BK_GAIN_GAIN, "level");
    return g;
}

/* An amount node: a combine (sum, b unused) whose gain_a is the amount,
 * fed from `src_node`.`src_port` (BK_PATCH_IO for a voice signal). */
static int amount_node(vctx *v, const char *name, const char *ex_id, const char *ex_name, int src_node, int src_port,
                       float amount) {
    int c = bk_patch_add(v->b, &bk_combine_class, name);
    bk_patch_set(v->b, c, BK_COMBINE_OP, (float)BK_COMBINE_SUM);
    bk_patch_set(v->b, c, BK_COMBINE_GAIN_A, amount);
    bk_patch_connect(v->b, src_node, src_port, c, 0);
    if (bk_patch_expose(v->b, ex_id, ex_name, c, BK_COMBINE_GAIN_A) < 0) vfail(v, v->path, "%s", bk_patch_error(v->b));
    return c;
}

/* The node and port of modulation source `s`; depth scale in *scale.
 * 1 found, 0 unknown, -1 known but not in this synth. */
static int source_of(vctx *v, const char *s, int *node, int *port, float *scale) {
    *port = 0;
    *scale = 1.0f;
    if (strcmp(s, "amp") == 0) *node = v->amp_env;
    else if (strcmp(s, "env2") == 0) *node = v->env[0];
    else if (strcmp(s, "env3") == 0) *node = v->env[1];
    else if (strcmp(s, "lfo1") == 0) *node = v->lfo[0];
    else if (strcmp(s, "lfo2") == 0) *node = v->lfo[1];
    else if (strncmp(s, "macro", 5) == 0 && s[5] >= '1' && s[5] <= '4' && !s[6]) *node = v->macro[s[5] - '1'];
    else if (strcmp(s, "velocity") == 0) { *node = BK_PATCH_IO; *port = v->in_vel; }
    else if (strcmp(s, "key") == 0) { *node = BK_PATCH_IO; *port = v->in_pitch; *scale = 0.2f; }   /* ±5 octaves */
    else if (strcmp(s, "random") == 0) { *node = BK_PATCH_IO; *port = v->in_rand; }
    else return 0;
    return *node == ABSENT ? -1 : 1;
}

/* "<sec>.<param>" → voice node and param, via the exposed params. */
static int target_of(vctx *v, const bk_patch_builder *b, const char *t, int *node, int *param);

static const char *const k_synth_keys[] = { "kind", "name", "category", "description", "voices", "voice", "osc_a",
                                            "osc_b", "sub", "noise", "filter1", "filter2", "routing", "amp", "env2",
                                            "env3", "lfo1", "lfo2", "matrix", "macros", "fx", NULL };

typedef struct { char id[64]; int node, param; } target_t;

typedef struct {
    target_t t[512];
    int n;
} targets_t;

static targets_t *g_targets;   /* per build; library builds aren't reentrant across threads */

static void note_target(const char *sec, const char *param, int node, int p) {
    if (!g_targets || g_targets->n >= 512) return;
    target_t *t = &g_targets->t[g_targets->n++];
    snprintf(t->id, sizeof(t->id), "%s.%s", sec, param);
    t->node = node;
    t->param = p;
}

static int target_of(vctx *v, const bk_patch_builder *b, const char *t, int *node, int *param) {
    (void)v; (void)b;
    for (int i = 0; g_targets && i < g_targets->n; i++)
        if (strcmp(g_targets->t[i].id, t) == 0) { *node = g_targets->t[i].node; *param = g_targets->t[i].param; return 1; }
    return 0;
}

/* Records every exposed knob of a section as a modulation target. */
static void note_section(const char *sec, int node, const kind_t *k) {
    for (int p = 0; p < k->unit->num_params; p++)
        if (!word_in(k->hidden, k->unit->params[p].id)) note_target(sec, k->unit->params[p].id, node, p);
}

static int add_osc(vctx *v, const char *sec, const char *secname, int mixbus_out[], int *nmix) {
    char path[320];
    snprintf(path, sizeof(path), "%s.%s", v->path, sec);
    const bk_json *o = bk_json_get(v->item, sec);
    if (!section_on(v, o, path) || v->failed) return 1;
    const char *type = bk_json_string(bk_json_get(o, "type"), "basic");
    int ki = bk_synth_type_find(BK_SYNTH_OSC, type);
    if (ki < 0) return vfail(v, path, "type '%s': basic, stacked_saw, pulse, fm, morph, pd, additive or formant", type);
    const kind_t *k = &k_oscs[ki];
    int node = bk_patch_add(v->b, k->unit, sec);
    double oct = numf(v, o, "octave", 0.0, path), semi = numf(v, o, "semi", 0.0, path), fine = numf(v, o, "fine", 0.0, path);
    double level = numf(v, o, "level", 0.8, path);
    if (v->failed) return -1;
    int bend = bk_param_find(k->unit, "bend");
    bk_note_zone z = BK_NOTE_ZONE_ALL;
    z.transpose = (float)(oct * 12.0 + (bend < 0 ? semi : 0.0));
    if (bend < 0) {
        int det = bk_param_find(k->unit, "detune");
        if (det >= 0) bk_patch_set(v->b, node, det, (float)fine);
    }
    if (z.transpose != 0.0f) bk_patch_note_zone(v->b, node, &z);
    section_params(v, o, sec, secname, path, node, k, "on type level octave semi fine");
    note_section(sec, node, k);
    if (bend >= 0) {
        bk_patch_set(v->b, node, bend, (float)(semi + fine / 100.0));
        expose(v, sec, secname, node, k->unit, bend, "pitch");
        note_target(sec, "pitch", node, bend);
    }
    int glide = bk_param_find(k->unit, "glide");
    if (glide >= 0) {
        if (v->glide_ex < 0) {
            v->glide_ex = bk_patch_expose(v->b, "voice.glide", "Glide", node, glide);
            bk_patch_set(v->b, node, glide, (float)numf(v, bk_json_get(v->item, "voice"), "glide", 0.0, v->path));
        } else {
            bk_patch_expose_also(v->b, v->glide_ex, node, glide, 0.0f, 1.0f);
        }
    }
    int g = level_node(v, sec, secname, (float)level);
    note_target(sec, "level", g, BK_GAIN_GAIN);
    bk_patch_connect(v->b, node, 0, g, 0);
    mixbus_out[(*nmix)++] = g;
    return 1;
}

static void add_sub_noise(vctx *v, int mixbus_out[], int *nmix) {
    char path[320];
    snprintf(path, sizeof(path), "%s.sub", v->path);
    const bk_json *s = bk_json_get(v->item, "sub");
    if (section_on(v, s, path) && !v->failed) {
        static const kind_t k = { "sub", "Sub", &bk_sub_osc_class, "glide bend", NULL, 0, NULL };
        int node = bk_patch_add(v->b, &bk_sub_osc_class, "sub");
        section_params(v, s, "sub", "Sub", path, node, &k, "on");
        note_section("sub", node, &k);
        mixbus_out[(*nmix)++] = node;
    }
    snprintf(path, sizeof(path), "%s.noise", v->path);
    const bk_json *n = bk_json_get(v->item, "noise");
    if (section_on(v, n, path) && !v->failed) {
        static const kind_t k = { "noise", "Noise", &bk_noise_class, "", NULL, 0, NULL };
        int node = bk_patch_add(v->b, &bk_noise_class, "noise");
        bk_patch_set(v->b, node, BK_NOISE_LEVEL, 0.2f);
        section_params(v, n, "noise", "Noise", path, node, &k, "on");
        note_section("noise", node, &k);
        /* noise has no envelope of its own: gate it like the rest through the amp */
        mixbus_out[(*nmix)++] = node;
    }
}

static const char *const k_adsr_own = "on";

static int add_env(vctx *v, const char *sec, const char *secname, int always) {
    char path[320];
    snprintf(path, sizeof(path), "%s.%s", v->path, sec);
    const bk_json *e = bk_json_get(v->item, sec);
    if (!always && !e) return ABSENT;
    static const kind_t k = { "adsr", "ADSR", &bk_env_adsr_class, "", NULL, 0, NULL };
    int node = bk_patch_add(v->b, &bk_env_adsr_class, sec);
    section_params(v, e, sec, secname, path, node, &k, k_adsr_own);
    note_section(sec, node, &k);
    return node;
}

static int add_lfo(vctx *v, const char *sec, const char *secname, int always) {
    char path[320];
    snprintf(path, sizeof(path), "%s.%s", v->path, sec);
    const bk_json *e = bk_json_get(v->item, sec);
    if (!always && !e) return ABSENT;
    static const kind_t k = { "lfo", "LFO", &bk_lfo_class, "", NULL, 0, NULL };
    int node = bk_patch_add(v->b, &bk_lfo_class, sec);
    bk_patch_set(v->b, node, bk_param_find(&bk_lfo_class, "retrigger"), 1.0f);   /* per note, like a synth */
    section_params(v, e, sec, secname, path, node, &k, "on");
    note_section(sec, node, &k);
    return node;
}

/* Filter `idx` (0, 1) on `in` nodes; returns its output node, or -1 if off. */
static int add_filter(vctx *v, int idx, const int *in, int nin) {
    char sec[16], secname[16], path[320], nm[48], id[64], name[96];
    snprintf(sec, sizeof(sec), "filter%d", idx + 1);
    snprintf(secname, sizeof(secname), "Filter %d", idx + 1);
    snprintf(path, sizeof(path), "%s.%s", v->path, sec);
    const bk_json *f = bk_json_get(v->item, sec);
    const char *type = bk_json_string(bk_json_get(f, "type"), "off");
    if (!section_on(v, f, path) || strcmp(type, "off") == 0 || v->failed) return -1;
    int ki = bk_synth_type_find(BK_SYNTH_FILTER, type);
    if (ki < 0) return vfail(v, path, "type '%s': lp24, lp12, lp, hp, bp, notch, comb, formant or off", type);
    const kind_t *k = &k_filters[ki];
    int node = bk_patch_add(v->b, k->unit, sec);
    section_params(v, f, sec, secname, path, node, k, "on type keytrack env");
    note_section(sec, node, k);
    for (int i = 0; i < nin; i++) bk_patch_connect(v->b, in[i], 0, node, 0);
    const int tp = bk_param_find(k->unit, k->track);
    const bk_param_info *ti = &k->unit->params[tp];
    double span = ti->curve == BK_CURVE_LOG && ti->min > 0.0f ? log2((double)ti->max / (double)ti->min) : 10.0;
    /* key tracking: amount 1 follows the keyboard an octave per octave */
    snprintf(nm, sizeof(nm), "%s_key", sec);
    snprintf(id, sizeof(id), "%s.keytrack", sec);
    snprintf(name, sizeof(name), "%s Key Track", secname);
    int kt = amount_node(v, nm, id, name, BK_PATCH_IO, v->in_pitch, (float)numf(v, f, "keytrack", 0.0, path));
    bk_patch_modulate(v->b, kt, 0, node, tp, (float)(1.0 / span));
    note_target(sec, "keytrack", kt, BK_COMBINE_GAIN_A);
    /* the filter envelope (env2): amount 1 sweeps the whole range */
    snprintf(nm, sizeof(nm), "%s_env", sec);
    snprintf(id, sizeof(id), "%s.env", sec);
    snprintf(name, sizeof(name), "%s Env Amount", secname);
    int ea = amount_node(v, nm, id, name, v->env[0], 0, (float)numf(v, f, "env", 0.0, path));
    bk_patch_modulate(v->b, ea, 0, node, tp, 1.0f);
    note_target(sec, "env", ea, BK_COMBINE_GAIN_A);
    return node;
}

/* The voice: a patch. */
static const bk_unit_class *build_voice(vctx *v, const char *name) {
    char path[320];
    v->b = bk_patch_builder_new(name, name);
    if (!v->b) return bkl_fail(v->lib, v->path, "out of memory"), NULL;
    bk_patch_describe(v->b, "voice", "A synth voice.");
    v->in_pitch = bk_patch_add_port(v->b, 0, &bk_voice_pitch_port);
    v->in_vel = bk_patch_add_port(v->b, 0, &bk_voice_velocity_port);
    v->in_rand = bk_patch_add_port(v->b, 0, &bk_voice_random_port);
    int out = bk_patch_add_output(v->b, "out", "Out");
    v->glide_ex = -1;
    for (int i = 0; i < NUM_MACROS; i++) v->macro[i] = ABSENT;

    /* modulation sources first, so the filters can use env2 */
    v->amp_env = add_env(v, "amp", "Amp", 1);
    v->env[0] = add_env(v, "env2", "Env 2", 1);
    v->env[1] = add_env(v, "env3", "Env 3", 0);
    v->lfo[0] = add_lfo(v, "lfo1", "LFO 1", 0);
    v->lfo[1] = add_lfo(v, "lfo2", "LFO 2", 0);
    const bk_json *macros = bk_json_get(v->item, "macros");
    for (int i = 0; i < NUM_MACROS; i++) {
        char sec[16], nm[16], disp[64];
        snprintf(sec, sizeof(sec), "macro%d", i + 1);
        const bk_json *m = bk_json_get(macros, sec);
        v->macro[i] = bk_patch_add(v->b, &bk_macro_class, sec);
        snprintf(path, sizeof(path), "%s.macros.%s", v->path, sec);
        bk_patch_set(v->b, v->macro[i], BK_MACRO_VALUE, (float)numf(v, m, "value", 0.0, path));
        snprintf(nm, sizeof(nm), "Macro %d", i + 1);
        snprintf(disp, sizeof(disp), "%s", bk_json_string(bk_json_get(m, "name"), nm));
        if (bk_patch_expose(v->b, sec, disp, v->macro[i], BK_MACRO_VALUE) < 0) vfail(v, path, "%s", bk_patch_error(v->b));
    }

    int mix[4], nmix = 0;
    add_osc(v, "osc_a", "Osc A", mix, &nmix);
    add_osc(v, "osc_b", "Osc B", mix, &nmix);
    add_sub_noise(v, mix, &nmix);
    if (v->failed) return NULL;

    const char *routing = bk_json_string(bk_json_get(v->item, "routing"), "serial");
    int parallel = strcmp(routing, "parallel") == 0;
    if (!parallel && strcmp(routing, "serial") != 0) return vfail(v, v->path, "routing '%s': serial or parallel", routing), NULL;
    int f1, f2, last[4], nlast = 0;
    if (!parallel) {
        f1 = add_filter(v, 0, mix, nmix);
        const int *in2 = f1 >= 0 ? &f1 : mix;
        f2 = add_filter(v, 1, in2, f1 >= 0 ? 1 : nmix);
        if (f2 >= 0) last[nlast++] = f2;
        else if (f1 >= 0) last[nlast++] = f1;
        else for (int i = 0; i < nmix; i++) last[nlast++] = mix[i];
    } else {
        f1 = add_filter(v, 0, mix, nmix);
        f2 = add_filter(v, 1, mix, nmix);
        if (f1 >= 0 && f2 >= 0) {   /* a balance knob crossfades them */
            int bal = bk_patch_add(v->b, &bk_macro_class, "balance");
            int g1 = bk_patch_add(v->b, &bk_gain_class, "filter1_out"), g2 = bk_patch_add(v->b, &bk_gain_class, "filter2_out");
            snprintf(path, sizeof(path), "%s.filters", v->path);
            float b0 = (float)numf(v, bk_json_get(v->item, "filter2"), "balance", 0.5, path);
            bk_patch_set(v->b, bal, BK_MACRO_VALUE, b0);
            bk_patch_set(v->b, g1, BK_GAIN_GAIN, 1.0f - b0);
            bk_patch_set(v->b, g2, BK_GAIN_GAIN, b0);
            int ex = bk_patch_expose(v->b, "filters.balance", "Filter Balance", bal, BK_MACRO_VALUE);
            bk_patch_expose_also(v->b, ex, g1, BK_GAIN_GAIN, 0.5f, 0.0f);
            bk_patch_expose_also(v->b, ex, g2, BK_GAIN_GAIN, 0.0f, 0.5f);
            bk_patch_connect(v->b, f1, 0, g1, 0);
            bk_patch_connect(v->b, f2, 0, g2, 0);
            last[nlast++] = g1;
            last[nlast++] = g2;
        } else if (f1 >= 0 || f2 >= 0) {
            last[nlast++] = f1 >= 0 ? f1 : f2;
        } else {
            for (int i = 0; i < nmix; i++) last[nlast++] = mix[i];
        }
    }
    if (v->failed) return NULL;

    /* amp: envelope → VCA → level */
    int vca = bk_patch_add(v->b, &bk_vca_class, "amp_vca");
    bk_patch_set(v->b, vca, BK_VCA_GAIN, 0.0f);
    for (int i = 0; i < nlast; i++) bk_patch_connect(v->b, last[i], 0, vca, 0);
    bk_patch_modulate(v->b, v->amp_env, 0, vca, BK_VCA_GAIN, 1.0f);
    snprintf(path, sizeof(path), "%s.amp", v->path);
    int lvl = level_node(v, "amp", "Amp", (float)numf(v, bk_json_get(v->item, "amp"), "level", 0.7, path));
    note_target("amp", "level", lvl, BK_GAIN_GAIN);
    bk_patch_connect(v->b, vca, 0, lvl, 0);
    bk_patch_connect(v->b, lvl, 0, BK_PATCH_IO, out);

    /* the matrix */
    const bk_json *matrix = bk_json_get(v->item, "matrix");
    if (bk_json_size(matrix) > MAX_MODS) return vfail(v, v->path, "the matrix has %s slots", "8"), NULL;
    for (int i = 0; i < bk_json_size(matrix) && !v->failed; i++) {
        const bk_json *m = bk_json_at(matrix, i);
        static const char *const keys[] = { "source", "target", "amount", NULL };
        snprintf(path, sizeof(path), "%s.matrix.%d", v->path, i);
        bkl_check_keys(v->lib, m, path, keys);
        const char *src = bk_json_string(bk_json_get(m, "source"), ""), *tgt = bk_json_string(bk_json_get(m, "target"), "");
        int sn, sp, tn, tp;
        float scale;
        if (strncmp(tgt, "fx", 2) == 0) continue;   /* the instrument's: see build_synth */
        int found = source_of(v, src, &sn, &sp, &scale);
        if (found == 0)
            return vfail(v, path, "source '%s': amp, env2, env3, lfo1, lfo2, velocity, key, random or macro1 .. 4", src), NULL;
        if (found < 0) return vfail(v, path, "source '%s' isn't in this synth (add its section)", src), NULL;
        if (!target_of(v, v->b, tgt, &tn, &tp)) return vfail(v, path, "no knob '%s' to modulate", tgt), NULL;
        char nm[16], id[32], name[48];
        snprintf(nm, sizeof(nm), "mod%d", i + 1);
        snprintf(id, sizeof(id), "mod%d.amount", i + 1);
        snprintf(name, sizeof(name), "Mod %d Amount", i + 1);
        int c = amount_node(v, nm, id, name, sn, sp, (float)numf(v, m, "amount", 0.0, path));
        bk_patch_modulate(v->b, c, 0, tn, tp, scale);
    }
    if (v->failed) return NULL;
    const bk_unit_class *cls = bk_patch_build(v->b);
    if (!cls) {
        vfail(v, v->path, "%s", bk_patch_error(v->b));
        bk_patch_builder_free(v->b);
        return NULL;
    }
    return cls;
}

static void free_patch(const bk_unit_class *c) { bk_patch_class_free(c); }
static void free_poly(const bk_unit_class *c) { bk_poly_class_free(c); }

static const char *const k_poly_modes[] = { "poly", "mono", "legato" };

const bk_unit_class *bkl_build_synth(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                     const char *path) {
    bkl_check_keys(lib, item, path, k_synth_keys);
    char p2[320], id[96], nm[128], vname[96];
    vctx v;
    memset(&v, 0, sizeof(v));
    v.lib = lib;
    v.item = item;
    v.path = path;
    targets_t *tg = (targets_t *)calloc(1, sizeof(targets_t));
    if (!tg) return bkl_fail(lib, path, "out of memory"), NULL;
    g_targets = tg;
    snprintf(vname, sizeof(vname), "%s_voice", name);
    const bk_unit_class *voice = build_voice(&v, vname);
    g_targets = NULL;
    free(tg);
    if (!voice) return NULL;
    if (!bkl_own(e, voice, free_patch)) return bkl_fail(lib, path, "out of memory"), NULL;

    /* voicing */
    const bk_json *vo = bk_json_get(item, "voice");
    snprintf(p2, sizeof(p2), "%s.voice", path);
    {
        static const char *const keys[] = { "mode", "polyphony", "unison", "detune", "spread", "glide", NULL };
        bkl_check_keys(lib, vo, p2, keys);
    }
    double maxv;
    if (!bkl_num_field(lib, item, "voices", 8.0, &maxv, path)) return NULL;
    if (maxv < 1 || maxv > BK_POLY_MAX_VOICES) return bkl_fail(lib, path, "'voices' must be 1 .. %d", BK_POLY_MAX_VOICES), NULL;
    snprintf(id, sizeof(id), "%s_voices", name);
    const bk_unit_class *poly = bk_poly_build(voice, (int)maxv, id, "Voices");
    if (!poly || !bkl_own(e, poly, free_poly)) return bkl_fail(lib, path, "out of memory"), NULL;

    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    bk_patch_builder *b = bk_patch_builder_new(name, display);
    if (!b) return bkl_fail(lib, path, "out of memory"), NULL;
#define SFAIL(...) do { bkl_fail(lib, __VA_ARGS__); bk_patch_builder_free(b); return NULL; } while (0)
    bk_patch_describe(b, bk_json_string(bk_json_get(item, "category"), "synth"),
                      bk_json_string(bk_json_get(item, "description"), "A synth: oscillators, filters, envelopes, "
                                     "LFOs and effects, described in a library file."));
    int pn = bk_patch_add(b, poly, "voices");
    int ol = bk_patch_add_output(b, "out_left", "Out L"), orr = bk_patch_add_output(b, "out_right", "Out R");
    /* every voice knob, under the same id */
    for (int p = 0; p < voice->num_params; p++)
        if (bk_patch_expose(b, voice->params[p].id, voice->params[p].name, pn, p) < 0) SFAIL(path, "%s", bk_patch_error(b));
    /* the poly's own, as "voice.*" */
    struct { const char *key, *id, *name; int param; } pp[] = {
        { "mode", "voice.mode", "Voice Mode", BK_POLY_MODE },
        { "polyphony", "voice.voices", "Voices", BK_POLY_VOICES },
        { "unison", "voice.unison", "Unison", BK_POLY_UNISON },
        { "detune", "voice.detune", "Unison Detune", BK_POLY_UNISON_DETUNE },
        { "spread", "voice.spread", "Unison Spread", BK_POLY_UNISON_SPREAD },
    };
    for (int i = 0; i < 5; i++) {
        int p = voice->num_params + pp[i].param;
        if (bk_patch_expose(b, pp[i].id, pp[i].name, pn, p) < 0) SFAIL(path, "%s", bk_patch_error(b));
        const bk_json *x = bk_json_get(vo, pp[i].key);
        if (!x) continue;
        float val;
        if (pp[i].param == BK_POLY_MODE && bk_json_string(x, NULL)) {
            int m = 0;
            while (m < 3 && !bkl_str_eq_ci(bk_json_string(x, ""), k_poly_modes[m])) m++;
            if (m == 3) SFAIL(p2, "mode '%s': poly, mono or legato", bk_json_string(x, ""));
            val = (float)m;
        } else if (!bkl_param_value(lib, &poly->params[p], x, &val, p2)) {
            bk_patch_builder_free(b);
            return NULL;
        }
        bk_patch_set(b, pn, p, val);
    }

    /* the effects */
    const bk_json *fx = bk_json_get(item, "fx");
    if (fx && bk_json_type_of(fx) != BK_JSON_ARRAY) SFAIL(path, "'fx' is a list");
    if (bk_json_size(fx) > MAX_FX) SFAIL(path, "at most %d effects", MAX_FX);
    int cur[2] = { pn, pn }, curp[2] = { 0, 1 };
    int fxnode[MAX_FX][2], fxkind[MAX_FX];
    for (int i = 0; i < MAX_FX; i++) fxnode[i][0] = fxnode[i][1] = fxkind[i] = -1;
    for (int i = 0; i < bk_json_size(fx); i++) {
        const bk_json *f = bk_json_at(fx, i);
        snprintf(p2, sizeof(p2), "%s.fx.%d", path, i);
        int on;
        if (!bkl_bool_field(lib, f, "on", 1, &on, p2)) { bk_patch_builder_free(b); return NULL; }
        const char *type = bk_json_string(bk_json_get(f, "type"), "");
        int ki = bk_synth_type_find(BK_SYNTH_FX, type);
        if (ki < 0) SFAIL(p2, "type '%s': distortion, saturate, fold, crush, chorus, flanger, phaser, delay, hall, "
                              "plate, room, eq, compressor or width", type);
        if (!on) continue;
        const kind_t *k = &k_fxs[ki];
        char sec[16], secname[32];
        snprintf(sec, sizeof(sec), "fx%d", i + 1);
        snprintf(secname, sizeof(secname), "FX %d %s", i + 1, k->name);
        const int stereo = k->unit->num_inputs >= 2 && k->unit->num_outputs >= 2 && !bk_unit_input(k->unit, 1)->kind;
        int nodes = stereo ? 1 : 2;
        for (int c = 0; c < nodes; c++) {
            snprintf(nm, sizeof(nm), "%s%s", sec, stereo ? "" : c ? "_r" : "_l");
            fxnode[i][c] = bk_patch_add(b, k->unit, nm);
        }
        fxkind[i] = ki;
        if (stereo) {
            bk_patch_connect(b, cur[0], curp[0], fxnode[i][0], 0);
            bk_patch_connect(b, cur[1], curp[1], fxnode[i][0], 1);
            cur[0] = cur[1] = fxnode[i][0];
            curp[0] = 0;
            curp[1] = 1;
        } else {
            for (int c = 0; c < 2; c++) {
                bk_patch_connect(b, cur[c], curp[c], fxnode[i][c], 0);
                cur[c] = fxnode[i][c];
                curp[c] = 0;
            }
        }
        for (int q = 0; q < bk_json_size(f); q++) {
            const char *key = bk_json_key(f, q);
            if (!strcmp(key, "type") || !strcmp(key, "on") || !strcmp(key, "ui")) continue;
            int p = bk_param_find(k->unit, key);
            if (p < 0 || word_in(k->hidden, key)) { bkl_warn(lib, p2, "unknown key '%s' (ignored)", key); continue; }
            float val;
            if (!bkl_param_value(lib, &k->unit->params[p], bk_json_at(f, q), &val, p2)) { bk_patch_builder_free(b); return NULL; }
            for (int c = 0; c < nodes; c++) bk_patch_set(b, fxnode[i][c], p, val);
        }
        for (int p = 0; p < k->unit->num_params; p++) {
            if (word_in(k->hidden, k->unit->params[p].id)) continue;
            snprintf(id, sizeof(id), "%s.%s", sec, k->unit->params[p].id);
            snprintf(nm, sizeof(nm), "%s %s", secname, k->unit->params[p].name);
            int ex = bk_patch_expose(b, id, nm, fxnode[i][0], p);
            if (ex < 0) SFAIL(p2, "%s", bk_patch_error(b));
            if (!stereo) bk_patch_expose_also(b, ex, fxnode[i][1], p, 0.0f, 1.0f);
        }
    }
    bk_patch_connect(b, cur[0], curp[0], BK_PATCH_IO, ol);
    bk_patch_connect(b, cur[1], curp[1], BK_PATCH_IO, orr);

    /* macros moving effects: an outer macro node per macro used, fed by
     * the same exposed knob as the voices' */
    const bk_json *matrix = bk_json_get(item, "matrix");
    int outer_macro[NUM_MACROS] = { -1, -1, -1, -1 };
    for (int i = 0; i < bk_json_size(matrix); i++) {
        const bk_json *m = bk_json_at(matrix, i);
        const char *src = bk_json_string(bk_json_get(m, "source"), ""), *tgt = bk_json_string(bk_json_get(m, "target"), "");
        if (strncmp(tgt, "fx", 2) != 0) continue;
        snprintf(p2, sizeof(p2), "%s.matrix.%d", path, i);
        if (!(strncmp(src, "macro", 5) == 0 && src[5] >= '1' && src[5] <= '4' && !src[6]))
            SFAIL(p2, "effects are moved by macros only (source '%s')", src);
        int mi = src[5] - '1';
        int fi = atoi(tgt + 2) - 1;
        const char *dot = strchr(tgt, '.');
        if (fi < 0 || fi >= MAX_FX || !dot || fxkind[fi] < 0) SFAIL(p2, "no effect knob '%s'", tgt);
        const kind_t *k = &k_fxs[fxkind[fi]];
        int p = bk_param_find(k->unit, dot + 1);
        if (p < 0 || word_in(k->hidden, dot + 1)) SFAIL(p2, "no effect knob '%s'", tgt);
        if (outer_macro[mi] < 0) {
            char mid[16];
            snprintf(mid, sizeof(mid), "fx_macro%d", mi + 1);
            outer_macro[mi] = bk_patch_add(b, &bk_macro_class, mid);
            snprintf(mid, sizeof(mid), "macro%d", mi + 1);
            int voice_p = bk_param_find(voice, mid);
            bk_patch_set(b, outer_macro[mi], BK_MACRO_VALUE, voice->params[voice_p].def);
        }
        double amount;
        if (!bkl_num_field(lib, m, "amount", 0.0, &amount, p2)) { bk_patch_builder_free(b); return NULL; }
        snprintf(nm, sizeof(nm), "fx_mod%d", i + 1);
        int c = bk_patch_add(b, &bk_combine_class, nm);
        bk_patch_set(b, c, BK_COMBINE_OP, (float)BK_COMBINE_SUM);
        bk_patch_set(b, c, BK_COMBINE_GAIN_A, (float)amount);
        bk_patch_connect(b, outer_macro[mi], 0, c, 0);
        snprintf(id, sizeof(id), "mod%d.amount", i + 1);
        snprintf(nm, sizeof(nm), "Mod %d Amount", i + 1);
        if (bk_patch_expose(b, id, nm, c, BK_COMBINE_GAIN_A) < 0) SFAIL(p2, "%s", bk_patch_error(b));
        for (int ch = 0; ch < 2; ch++)
            if (fxnode[fi][ch] >= 0) bk_patch_modulate(b, c, 0, fxnode[fi][ch], p, 1.0f);
    }
    /* the macro knobs also drive their outer nodes */
    for (int mi = 0; mi < NUM_MACROS; mi++) {
        if (outer_macro[mi] < 0) continue;
        char mid[16];
        snprintf(mid, sizeof(mid), "macro%d", mi + 1);
        /* exposed index of "macroN" = its voice param index (exposed in order) */
        int ex = bk_param_find(voice, mid);
        bk_patch_expose_also(b, ex, outer_macro[mi], BK_MACRO_VALUE, 0.0f, 1.0f);
    }
#undef SFAIL
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) {
        bkl_fail(lib, path, "%s", bk_patch_error(b));
        bk_patch_builder_free(b);
        return NULL;
    }
    if (!bkl_own(e, c, free_patch)) return bkl_fail(lib, path, "out of memory"), NULL;
    return c;
}
