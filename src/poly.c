/*
 * bk_poly: voice allocation over copies of one voice class.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Voices are grouped into slots of `unison` voices; a slot plays one
 * note. Voices are processed in blocks (they are independent), skipping
 * any whose `active` hook reports silence once released.
 */
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/poly.h"

#define CHUNK 64
#define MAX_UNISON 8
#define LEVEL_TAU 0.05   /* s: level follower used for quietest stealing */

/* ── Definition ───────────────────────────────────────────────────── */

typedef struct poly_def {
    bk_unit_class cls;          /* must be first */
    const bk_unit_class *voice;
    int max_voices;
    int voice_np;               /* voice params; poly params follow */
    int stereo_voice;
    int self_pan;               /* voice takes voice_pan: mix unpanned */
    int sig_of_input[8];        /* per voice input: SIG_* or -1 (a poly input) */
    int poly_input_of[8];       /* per voice input: index of the poly input */
    bk_port_info inputs[8];     /* the poly's own inputs */
    char *id, *name, *description;
    bk_param_info *params;
} poly_def;

static const char *const k_modes[] = { "Poly", "Mono", "Legato" };
static const char *const k_prios[] = { "Last", "Lowest", "Highest" };
static const char *const k_steal[] = { "Released first", "Oldest", "Quietest", "None",
                                       "Newest", "Highest", "Lowest" };
static const char *const k_pans[] = { "Centre", "Alternate", "Spread", "Random", "Pitch" };

static const bk_param_info k_poly_params[BK_POLY_NUM_PARAMS] = {
    { "poly_voices", "Voices", "",
      "How many voices may sound at once (each note uses `unison` of them).",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 1.0f, 1.0f, 0, NULL },
    { "poly_mode", "Mode", "",
      "Poly plays chords; Mono plays one note and retriggers on every change; "
      "Legato plays one note and slides between overlapping notes.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_modes },
    { "poly_priority", "Priority", "",
      "In mono and legato modes, which held note sounds.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_prios },
    { "poly_steal", "Steal", "",
      "Which note gives up its voice when all voices are in use (and which notes are "
      "released when the voice count is lowered): the oldest released one, the oldest, "
      "the quietest, none (new notes are dropped), the newest (earlier notes hold like a "
      "drone), the highest (the bass is safe) or the lowest (the top line is safe).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 6.0f, 0.0f, 7, k_steal },
    { "poly_unison", "Unison", "",
      "Voices per note, detuned and spread for thickness.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 8.0f, 1.0f, 0, NULL },
    { "poly_unison_detune", "Unison Detune", "cents",
      "Total detune across the unison voices; the outer ones sit at plus and minus half.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 100.0f, 20.0f, 0, NULL },
    { "poly_unison_spread", "Unison Spread", "",
      "Stereo width of the unison voices, from centred to hard left and right.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "poly_pan_mode", "Pan Mode", "",
      "Where each new note sits in the stereo field: centred, alternating left and "
      "right, at its voice's fixed place, at random, or by pitch (low left, high right).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 4.0f, 0.0f, 5, k_pans },
    { "poly_pan_amount", "Pan Amount", "",
      "How wide the note placement goes, from centred to hard left and right.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "poly_steal_glide", "Steal Glide", "",
      "A stolen voice slides from its old note to the new one (a legato move) instead "
      "of restarting: with few voices and long glides, chords smear into each other.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

/* Per-voice signals. */
enum { SIG_PITCH = 0, SIG_PAN, SIG_RANDOM, SIG_VELOCITY, SIG_GATE, NUM_SIGS };

const bk_port_info bk_voice_pitch_port = { "voice_pitch", "Voice Pitch", "oct",
    "The voice's pitch in octaves from C4 (261.63 Hz), for key tracking.",
    BK_PORT_CONTROL, -5.0f, 5.0f };
const bk_port_info bk_voice_pan_port = { "voice_pan", "Voice Pan", "",
    "The voice's place in the stereo field, -1 left .. 1 right.",
    BK_PORT_CONTROL, -1.0f, 1.0f };
const bk_port_info bk_voice_random_port = { "voice_random", "Voice Random", "",
    "A random value drawn per note and voice.", BK_PORT_CONTROL, -1.0f, 1.0f };
const bk_port_info bk_voice_velocity_port = { "voice_velocity", "Voice Velocity", "",
    "The note's velocity.", BK_PORT_CONTROL, 0.0f, 1.0f };
const bk_port_info bk_voice_gate_port = { "voice_gate", "Voice Gate", "",
    "1 while the note is held, 0 after its note_off.", BK_PORT_CONTROL, 0.0f, 1.0f };

static const bk_port_info *const k_sig_ports[NUM_SIGS] = {
    &bk_voice_pitch_port, &bk_voice_pan_port, &bk_voice_random_port,
    &bk_voice_velocity_port, &bk_voice_gate_port,
};

#define C4_HZ 261.6255653f

float bk_voice_pitch_depth(const bk_param_info *info, float amount) {
    if (!info || !(info->max > info->min)) return 0.0f;
    float ext = bk_voice_pitch_port.max;   /* signal ±5 octaves ↦ ±1 */
    if (info->curve == BK_CURVE_LOG && info->max > 0.0f) {
        double lo = info->min > info->max * 1e-4f ? info->min : info->max * 1e-4f;
        return (float)(amount * ext / log2((double)info->max / lo));
    }
    return amount * ext / (info->max - info->min);
}

static const bk_port_info k_out_lr[2] = {
    { "out_left",  "Out L", "", "Left output: all voices mixed.",  BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "Right output: all voices mixed.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

/* ── Instance ─────────────────────────────────────────────────────── */

enum { SLOT_FREE = 0, SLOT_HELD, SLOT_RELEASED };

typedef struct {
    int    state;
    float  key;         /* the note's frequency as the host passed it */
    float  velocity;
    uint32_t age;       /* note counter at start: smaller is older */
    int    chord;       /* set by bk_poly_set_chord */
    float  pan;         /* the note's place, -1 .. 1 */
} slot_t;

typedef struct {
    float  freq;        /* frequency this voice was started with (detuned) */
    float  gain_l, gain_r;
    float  level;       /* recent output level */
    int    running;     /* needs processing */
    int    held;
    float  sig[NUM_SIGS];
} voice_t;

typedef struct { float key, velocity; } held_t;

typedef struct {
    const poly_def *d;
    float   *params;            /* all params (voice ones are the base values) */
    slot_t  *slots;
    voice_t *voices;
    void   **states;
    float   *tmp;               /* voice outputs, num_outputs × CHUNK */
    float   *sigbuf;            /* voice signal inputs, num_inputs × CHUNK */
    float   *zeros;             /* CHUNK zeros for absent inputs */
    uint32_t seed, rng;
    uint32_t pan_count;
    held_t   held[BK_POLY_MAX_HELD];
    int      num_held;
    float    mono_key;          /* sounding mono note, 0 if none */
    uint32_t counter;
    int      next;              /* round robin */
    int      unison, num_slots; /* current grouping: slots in the pool */
    int      limit;             /* slots that may be in use at once (`voices`) */
    double   level_coef;
    float    sample_rate;
} poly_inst;

#define ALIGN16(x) (((x) + 15u) & ~(size_t)15u)

static const poly_def *def_of(const bk_unit_class *cls) { return (const poly_def *)cls; }

static size_t layout(const poly_def *d, float sr, size_t *off_state, size_t *off_mem, size_t *mem_size,
                     size_t *off_params, size_t *off_slots, size_t *off_voices, size_t *off_ptrs,
                     size_t *off_tmp, size_t *off_sig) {
    const bk_unit_class *v = d->voice;
    int n = d->max_voices;
    size_t at = 0;
    size_t a = at; at = ALIGN16(at + (size_t)d->cls.num_params * sizeof(float));
    size_t b = at; at = ALIGN16(at + (size_t)n * sizeof(slot_t));
    size_t c = at; at = ALIGN16(at + (size_t)n * sizeof(voice_t));
    size_t e = at; at = ALIGN16(at + (size_t)n * sizeof(void *));
    size_t t = at; at = ALIGN16(at + (size_t)(v->num_outputs ? v->num_outputs : 1) * CHUNK * sizeof(float));
    size_t g = at; at = ALIGN16(at + (size_t)(v->num_inputs + 1) * CHUNK * sizeof(float));
    if (off_params) { *off_params = a; *off_slots = b; *off_voices = c; *off_ptrs = e; *off_tmp = t; *off_sig = g; }
    size_t m = v->memory_size ? v->memory_size(v, sr) : 0;
    if (mem_size) *mem_size = m;
    for (int k = 0; k < n; k++) {
        if (off_state) off_state[k] = at;
        at = ALIGN16(at + v->state_size);
        if (off_mem) off_mem[k] = at;
        at = ALIGN16(at + m);
    }
    return at;
}

static size_t p_memory_size(const bk_unit_class *cls, float sr) {
    if (!cls || !(sr > 0.0f)) return 0;
    return layout(def_of(cls), sr, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
}

/* ── Voices ───────────────────────────────────────────────────────── */

static float pitch_signal(float f) {
    float o = log2f(f / C4_HZ);
    return o < -5.0f ? -5.0f : (o > 5.0f ? 5.0f : o);
}

static void voice_on(poly_inst *p, int k, float freq, float vel) {
    const bk_unit_class *v = p->d->voice;
    voice_t *vc = &p->voices[k];
    vc->sig[SIG_PITCH] = pitch_signal(freq);
    vc->sig[SIG_RANDOM] = (float)dsp_rng_bipolar(&p->rng);
    vc->sig[SIG_VELOCITY] = vel < 0.0f ? 0.0f : (vel > 1.0f ? 1.0f : vel);
    vc->sig[SIG_GATE] = 1.0f;
    v->note_on(p->states[k], freq, vel);
    vc->freq = freq;
    vc->running = 1;
    vc->held = 1;
}

static void voice_off(poly_inst *p, int k) {
    const bk_unit_class *v = p->d->voice;
    voice_t *vc = &p->voices[k];
    if (!vc->held) return;
    if (v->note_off) v->note_off(p->states[k], vc->freq);
    vc->held = 0;
    vc->sig[SIG_GATE] = 0.0f;
    if (!v->active) vc->running = 0;   /* nothing tells us it is still sounding */
}

/* Detune and pan of unison voice u of n. */
static void unison_shape(const poly_inst *p, int u, int n, float *cents, float *pan) {
    if (n <= 1) { *cents = 0.0f; *pan = 0.0f; return; }
    float x = 2.0f * (float)u / (float)(n - 1) - 1.0f;   /* -1 .. 1 */
    *cents = 0.5f * p->params[p->d->voice_np + BK_POLY_UNISON_DETUNE] * x;
    *pan = p->params[p->d->voice_np + BK_POLY_UNISON_SPREAD] * x;
}

static void set_pan(const poly_def *d, voice_t *v, float pan) {
    pan = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
    v->sig[SIG_PAN] = pan;
    if (d->self_pan) {
        v->gain_l = v->gain_r = 1.0f;
    } else if (d->stereo_voice) {            /* balance */
        v->gain_l = pan > 0.0f ? 1.0f - pan : 1.0f;
        v->gain_r = pan < 0.0f ? 1.0f + pan : 1.0f;
    } else {                                 /* constant power */
        float th = (pan + 1.0f) * (float)(BK_PI / 4.0);
        v->gain_l = cosf(th);
        v->gain_r = sinf(th);
    }
}

/* The place of a new note in slot s. */
static float note_pan(poly_inst *p, int s, float key) {
    const float *pp = p->params + p->d->voice_np;
    float amount = pp[BK_POLY_PAN_AMOUNT];
    switch ((int)pp[BK_POLY_PAN_MODE]) {
    case BK_POLY_PAN_ALTERNATE:
        return (p->pan_count++ & 1u) ? amount : -amount;
    case BK_POLY_PAN_SPREAD:
        return p->num_slots > 1 ? amount * (2.0f * (float)s / (float)(p->num_slots - 1) - 1.0f) : 0.0f;
    case BK_POLY_PAN_RANDOM:
        return amount * (float)dsp_rng_bipolar(&p->rng);
    case BK_POLY_PAN_PITCH: {
        float x = log2f(key / C4_HZ) / 3.0f;
        return amount * (x < -1.0f ? -1.0f : (x > 1.0f ? 1.0f : x));
    }
    default:
        return 0.0f;
    }
}

/* Start `key` on every voice of slot s. `legato_from` > 0 means move
 * from that note: note_on new first, then note_off old. */
static void slot_start(poly_inst *p, int s, float key, float vel, int legato) {
    int n = p->unison;
    slot_t *sl = &p->slots[s];
    /* A legato move keeps its place, except when placing by pitch. */
    int keep = legato && sl->state == SLOT_HELD &&
               (int)p->params[p->d->voice_np + BK_POLY_PAN_MODE] != BK_POLY_PAN_PITCH;
    if (!keep) sl->pan = note_pan(p, s, key);
    for (int u = 0; u < n; u++) {
        int k = s * n + u;
        float cents, spread;
        unison_shape(p, u, n, &cents, &spread);
        float f = key * powf(2.0f, cents / 1200.0f);
        set_pan(p->d, &p->voices[k], sl->pan + spread);
        if (legato && p->voices[k].held) {
            float old = p->voices[k].freq;
            p->d->voice->note_on(p->states[k], f, vel);
            if (old != f && p->d->voice->note_off) p->d->voice->note_off(p->states[k], old);
            p->voices[k].freq = f;
            p->voices[k].running = 1;
            p->voices[k].sig[SIG_PITCH] = pitch_signal(f);
        } else {
            voice_off(p, k);
            voice_on(p, k, f, vel);
        }
    }
    sl->state = SLOT_HELD;
    sl->key = key;
    sl->velocity = vel;
    sl->age = ++p->counter;
    sl->chord = 0;
}

static void slot_release(poly_inst *p, int s) {
    for (int u = 0; u < p->unison; u++) voice_off(p, s * p->unison + u);
    p->slots[s].state = SLOT_RELEASED;
    p->slots[s].chord = 0;
}

static int slot_idle(const poly_inst *p, int s) {
    if (p->slots[s].state == SLOT_FREE) return 1;
    if (p->slots[s].state == SLOT_HELD) return 0;
    for (int u = 0; u < p->unison; u++)
        if (p->voices[s * p->unison + u].running) return 0;
    return 1;
}

static float slot_level(const poly_inst *p, int s) {
    float l = 0.0f;
    for (int u = 0; u < p->unison; u++) {
        float v = p->voices[s * p->unison + u].level;
        if (v > l) l = v;
    }
    return l;
}

static int same_key(float a, float b) {
    return a > 0.0f && b > 0.0f && fabsf(a / b - 1.0f) < 1e-4f;
}

static int steal_glide(const poly_inst *p) {
    return p->params[p->d->voice_np + BK_POLY_STEAL_GLIDE] != 0.0f;
}

static int is_mono(const poly_inst *p) {
    return (int)p->params[p->d->voice_np + BK_POLY_MODE] != BK_POLY_MODE_POLY;
}

/* The slot the steal policy gives up, among slots in use (held ones
 * only if held_only), or -1. */
static int victim(const poly_inst *p, int mode, int held_only) {
    int best = -1;
    for (int s = 0; s < p->num_slots; s++) {
        const slot_t *a = &p->slots[s];
        if (a->state == SLOT_FREE || slot_idle(p, s)) continue;
        if (held_only && a->state != SLOT_HELD) continue;
        if (best < 0) { best = s; continue; }
        const slot_t *b = &p->slots[best];
        int better;
        switch (mode) {
        case BK_POLY_STEAL_QUIETEST: better = slot_level(p, s) < slot_level(p, best); break;
        case BK_POLY_STEAL_OLDEST:   better = a->age < b->age; break;
        case BK_POLY_STEAL_NONE:
        case BK_POLY_STEAL_NEWEST:   better = a->age > b->age; break;
        case BK_POLY_STEAL_HIGHEST:  better = a->key > b->key; break;
        case BK_POLY_STEAL_LOWEST:   better = a->key < b->key; break;
        default:
            if ((a->state == SLOT_RELEASED) != (b->state == SLOT_RELEASED))
                better = a->state == SLOT_RELEASED;
            else
                better = a->age < b->age;
        }
        if (better) best = s;
    }
    return best;
}

static int slots_in_use(const poly_inst *p) {
    int n = 0;
    for (int s = 0; s < p->num_slots; s++) n += !slot_idle(p, s);
    return n;
}

/* Choose a slot for a new note in poly mode, or -1 to drop it. Sets
 * *stolen when the slot was taken from another note. */
static int pick_slot(poly_inst *p, float key, int *stolen) {
    int ns = p->num_slots;
    *stolen = 0;
    for (int s = 0; s < ns; s++)
        if (p->slots[s].state != SLOT_FREE && same_key(p->slots[s].key, key)) return s;
    for (int i = 0; i < ns && slots_in_use(p) < p->limit; i++) {
        int s = (p->next + i) % ns;
        if (slot_idle(p, s)) {
            /* A voice picked from idle starts fresh, so gliding units do
             * not swoop in from the last note this voice happened to play. */
            for (int u = 0; u < p->unison; u++) {
                int k = s * p->unison + u;
                if (p->d->voice->reset) p->d->voice->reset(p->states[k]);
                p->voices[k].level = 0.0f;
            }
            p->next = (s + 1) % ns;
            return s;
        }
    }
    int steal = (int)p->params[p->d->voice_np + BK_POLY_STEAL];
    if (steal == BK_POLY_STEAL_NONE) return -1;
    int s = victim(p, steal, 0);
    *stolen = s >= 0;
    return s;
}

/* Fit the notes in use to a new `voices` limit: lowering releases the
 * excess held notes the steal policy picks; raising frees voices. */
static void apply_limit(poly_inst *p) {
    int voices = (int)p->params[p->d->voice_np + BK_POLY_VOICES];
    p->limit = voices / p->unison;
    if (p->limit < 1) p->limit = 1;
    if (is_mono(p)) return;
    int steal = (int)p->params[p->d->voice_np + BK_POLY_STEAL];
    int held = 0;
    for (int s = 0; s < p->num_slots; s++) held += p->slots[s].state == SLOT_HELD;
    while (held > p->limit) {
        int s = victim(p, steal, 1);
        if (s < 0) break;
        slot_release(p, s);
        held--;
    }
}

/* ── Mono ─────────────────────────────────────────────────────────── */

static float mono_target(const poly_inst *p, float *vel) {
    if (p->num_held == 0) return 0.0f;
    int prio = (int)p->params[p->d->voice_np + BK_POLY_PRIORITY];
    int pick = p->num_held - 1;
    for (int i = 0; i < p->num_held; i++) {
        if (prio == BK_POLY_PRIORITY_LOW && p->held[i].key < p->held[pick].key) pick = i;
        if (prio == BK_POLY_PRIORITY_HIGH && p->held[i].key > p->held[pick].key) pick = i;
    }
    *vel = p->held[pick].velocity;
    return p->held[pick].key;
}

static void mono_update(poly_inst *p) {
    float vel = 1.0f;
    float target = mono_target(p, &vel);
    if (target == p->mono_key) return;
    if (target <= 0.0f) {
        slot_release(p, 0);
    } else {
        int legato = (int)p->params[p->d->voice_np + BK_POLY_MODE] == BK_POLY_MODE_LEGATO &&
                     p->mono_key > 0.0f;
        slot_start(p, 0, target, vel, legato);
    }
    p->mono_key = target;
}

/* ── Class hooks ──────────────────────────────────────────────────── */

/* Regroup voices after voices/unison/mode change: release everything
 * (tails keep sounding) and start allocation afresh. */
static void regroup(poly_inst *p) {
    for (int k = 0; k < p->d->max_voices; k++) voice_off(p, k);
    int voices = (int)p->params[p->d->voice_np + BK_POLY_VOICES];
    int unison = (int)p->params[p->d->voice_np + BK_POLY_UNISON];
    if (unison > voices) unison = voices;
    p->unison = unison;
    p->num_slots = is_mono(p) ? 1 : p->d->max_voices / unison;
    p->limit = is_mono(p) ? 1 : voices / unison;
    for (int s = 0; s < p->d->max_voices; s++) {
        p->slots[s].state = SLOT_RELEASED;
        p->slots[s].chord = 0;
        p->slots[s].key = 0.0f;
    }
    p->num_held = 0;
    p->mono_key = 0.0f;
    p->next = 0;
}

static void p_reset(void *u) {
    poly_inst *p = (poly_inst *)u;
    const poly_def *d = p->d;
    for (int k = 0; k < d->max_voices; k++) {
        if (d->voice->reset) d->voice->reset(p->states[k]);
        voice_t *v = &p->voices[k];
        v->running = v->held = 0;
        v->level = 0.0f;
        v->freq = 0.0f;
        memset(v->sig, 0, sizeof(v->sig));
        set_pan(d, v, 0.0f);
    }
    regroup(p);
    for (int s = 0; s < d->max_voices; s++) p->slots[s].state = SLOT_FREE;
    p->counter = 0;
    p->pan_count = 0;
    p->rng = p->seed;
}

static bk_status p_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    if (!cls || !u || !(sr > 0.0f)) return BK_ERR_ARGUMENT;
    const poly_def *d = def_of(cls);
    if (!mem) return BK_ERR_ARGUMENT;
    size_t need = p_memory_size(cls, sr);
    if (size < need) return BK_ERR_MEMORY_SIZE;
    size_t st[BK_POLY_MAX_VOICES], mo[BK_POLY_MAX_VOICES], msize, op, os, ov, optr, ot, og;
    layout(d, sr, st, mo, &msize, &op, &os, &ov, &optr, &ot, &og);

    unsigned char *m = (unsigned char *)mem;
    poly_inst *p = (poly_inst *)u;
    memset(p, 0, sizeof(*p));
    p->d = d;
    p->sample_rate = sr;
    p->params = (float *)(m + op);
    p->slots = (slot_t *)(m + os);
    p->voices = (voice_t *)(m + ov);
    p->states = (void **)(m + optr);
    p->tmp = (float *)(m + ot);
    p->sigbuf = (float *)(m + og);
    p->zeros = p->sigbuf + (size_t)d->voice->num_inputs * CHUNK;
    memset(p->zeros, 0, CHUNK * sizeof(float));
    p->seed = dsp_rng_seed(0);
    p->level_coef = exp(-(double)CHUNK / (LEVEL_TAU * sr));
    for (int i = 0; i < cls->num_params; i++) p->params[i] = cls->params[i].def;
    memset(p->slots, 0, (size_t)d->max_voices * sizeof(slot_t));
    memset(p->voices, 0, (size_t)d->max_voices * sizeof(voice_t));
    for (int k = 0; k < d->max_voices; k++) {
        p->states[k] = m + st[k];
        memset(p->states[k], 0, d->voice->state_size);
        bk_status s = d->voice->init(d->voice, p->states[k], sr, msize ? m + mo[k] : NULL, msize);
        if (s != BK_OK) return s;
        if (d->voice->seed) d->voice->seed(p->states[k], 0x6C8E9CF5u * (uint32_t)(k + 1));
    }
    p_reset(u);
    return BK_OK;
}

static void p_set_param(void *u, int param, float value) {
    poly_inst *p = (poly_inst *)u;
    const poly_def *d = p->d;
    if (param < 0 || param >= d->cls.num_params) return;
    float v = bk_param_sanitize(&d->params[param], value);
    if (p->params[param] == v) return;
    p->params[param] = v;
    if (param < d->voice_np) {
        for (int k = 0; k < d->max_voices; k++) d->voice->set_param(p->states[k], param, v);
        return;
    }
    switch (param - d->voice_np) {
    case BK_POLY_UNISON: case BK_POLY_MODE:
        regroup(p);
        break;
    case BK_POLY_VOICES:
        apply_limit(p);
        break;
    case BK_POLY_PRIORITY:
        if (is_mono(p)) mono_update(p);
        break;
    default:
        break;   /* detune/spread apply from the next note on */
    }
}

static float p_get_param(const void *u, int param) {
    const poly_inst *p = (const poly_inst *)u;
    if (param < 0 || param >= p->d->cls.num_params) return 0.0f;
    return p->params[param];
}

static void p_note_on(void *u, float hz, float vel) {
    poly_inst *p = (poly_inst *)u;
    if (!(hz > 0.0f)) return;
    if (is_mono(p)) {
        int i;
        for (i = 0; i < p->num_held; i++) if (same_key(p->held[i].key, hz)) break;
        if (i < p->num_held) {                   /* already held: move to top */
            memmove(&p->held[i], &p->held[i + 1], (size_t)(p->num_held - i - 1) * sizeof(held_t));
            p->num_held--;
        } else if (p->num_held == BK_POLY_MAX_HELD) {
            memmove(&p->held[0], &p->held[1], (size_t)(p->num_held - 1) * sizeof(held_t));
            p->num_held--;
        }
        p->held[p->num_held].key = hz;
        p->held[p->num_held].velocity = vel;
        p->num_held++;
        mono_update(p);
        return;
    }
    int stolen;
    int s = pick_slot(p, hz, &stolen);
    if (s >= 0) slot_start(p, s, hz, vel, stolen && steal_glide(p));
}

static void p_note_off(void *u, float hz) {
    poly_inst *p = (poly_inst *)u;
    if (is_mono(p)) {
        for (int i = 0; i < p->num_held; i++) {
            if (!same_key(p->held[i].key, hz)) continue;
            memmove(&p->held[i], &p->held[i + 1], (size_t)(p->num_held - i - 1) * sizeof(held_t));
            p->num_held--;
            break;
        }
        mono_update(p);
        return;
    }
    for (int s = 0; s < p->num_slots; s++)
        if (p->slots[s].state == SLOT_HELD && same_key(p->slots[s].key, hz)) slot_release(p, s);
}

static int p_active(const void *u) {
    return bk_poly_voices_sounding(u) > 0;
}

static void p_seed(void *u, uint32_t seed) {
    poly_inst *p = (poly_inst *)u;
    const bk_unit_class *v = p->d->voice;
    p->seed = p->rng = dsp_rng_seed(seed);
    if (!v->seed) return;
    for (int k = 0; k < p->d->max_voices; k++) {
        uint32_t s = seed ? seed * 0x9E3779B1u + (uint32_t)k * 0x85EBCA6Bu + 1u
                          : 0x6C8E9CF5u * (uint32_t)(k + 1);
        if (s == 0) s = 1;
        v->seed(p->states[k], s);
    }
}

static void p_process(void *u, const float *const *in, float *const *out, int frames) {
    poly_inst *p = (poly_inst *)u;
    const poly_def *d = p->d;
    const bk_unit_class *v = d->voice;
    const int nout = v->num_outputs ? v->num_outputs : 1;
    const float norm = 1.0f / sqrtf((float)p->unison);
    float *vo[8];
    for (int c = 0; c < nout && c < 8; c++) vo[c] = p->tmp + (size_t)c * CHUNK;
    const float *vin[8];
    const int nin = v->num_inputs < 8 ? v->num_inputs : 8;

    for (int pos = 0; pos < frames; pos += CHUNK) {
        int n = frames - pos < CHUNK ? frames - pos : CHUNK;
        float *ol = out[0] + pos, *or_ = out[1] + pos;
        memset(ol, 0, (size_t)n * sizeof(float));
        memset(or_, 0, (size_t)n * sizeof(float));
        for (int c = 0; c < nin; c++)
            if (d->sig_of_input[c] < 0)
                vin[c] = in ? in[d->poly_input_of[c]] + pos : p->zeros;
        for (int k = 0; k < d->max_voices; k++) {
            voice_t *vc = &p->voices[k];
            if (!vc->running) continue;
            for (int c = 0; c < nin; c++) {
                int sg = d->sig_of_input[c];
                if (sg < 0) continue;
                float *b = p->sigbuf + (size_t)c * CHUNK, val = vc->sig[sg];
                for (int i = 0; i < n; i++) b[i] = val;
                vin[c] = b;
            }
            v->process(p->states[k], v->num_inputs ? vin : NULL, vo, n);
            float gl = vc->gain_l * norm, gr = vc->gain_r * norm, peak = 0.0f;
            if (d->stereo_voice) {
                for (int i = 0; i < n; i++) {
                    ol[i] += vo[0][i] * gl;
                    or_[i] += vo[1][i] * gr;
                    float a = fabsf(vo[0][i]) > fabsf(vo[1][i]) ? fabsf(vo[0][i]) : fabsf(vo[1][i]);
                    if (a > peak) peak = a;
                }
            } else {
                for (int i = 0; i < n; i++) {
                    ol[i] += vo[0][i] * gl;
                    or_[i] += vo[0][i] * gr;
                    if (fabsf(vo[0][i]) > peak) peak = fabsf(vo[0][i]);
                }
            }
            vc->level = peak > vc->level ? peak : (float)(vc->level * p->level_coef);
            if (!vc->held && v->active && !v->active(p->states[k])) vc->running = 0;
        }
    }
    /* Slots whose voices all stopped are free again. */
    for (int s = 0; s < p->num_slots; s++)
        if (p->slots[s].state == SLOT_RELEASED && slot_idle(p, s)) p->slots[s].state = SLOT_FREE;
}

/* ── Public helpers ───────────────────────────────────────────────── */

static int is_poly_class(const bk_unit_class *cls) { return cls && cls->init == p_init; }

int bk_poly_param_index(const bk_unit_class *cls, bk_poly_param param) {
    if (!is_poly_class(cls) || param < 0 || param >= BK_POLY_NUM_PARAMS) return -1;
    return def_of(cls)->voice_np + (int)param;
}

const bk_unit_class *bk_poly_voice(const bk_unit_class *cls) {
    return is_poly_class(cls) ? def_of(cls)->voice : NULL;
}

int bk_poly_voices_sounding(const void *poly) {
    const poly_inst *p = (const poly_inst *)poly;
    if (!p) return 0;
    int n = 0;
    for (int k = 0; k < p->d->max_voices; k++) n += p->voices[k].running;
    return n;
}

void bk_poly_all_notes_off(void *poly) {
    poly_inst *p = (poly_inst *)poly;
    if (!p) return;
    for (int s = 0; s < p->d->max_voices; s++)
        if (p->slots[s].state == SLOT_HELD) slot_release(p, s);
    for (int k = 0; k < p->d->max_voices; k++) voice_off(p, k);
    p->num_held = 0;
    p->mono_key = 0.0f;
}

void bk_poly_set_voices(void *poly, const float *freqs, int n, float velocity) {
    poly_inst *p = (poly_inst *)poly;
    if (!p || is_mono(p) || n < 0 || (n > 0 && !freqs)) return;
    for (int s = 0; s < p->num_slots; s++) {
        float f = (s < n && s < p->limit) ? freqs[s] : 0.0f;
        slot_t *sl = &p->slots[s];
        if (!(f > 0.0f)) {
            if (sl->state == SLOT_HELD) slot_release(p, s);
            continue;
        }
        if (sl->state == SLOT_HELD) {
            if (sl->key != f) slot_start(p, s, f, velocity, 1);
        } else {
            if (slot_idle(p, s))
                for (int u = 0; u < p->unison; u++) {
                    int k = s * p->unison + u;
                    if (p->d->voice->reset) p->d->voice->reset(p->states[k]);
                    p->voices[k].level = 0.0f;
                }
            slot_start(p, s, f, velocity, 0);
        }
        sl->chord = 0;
    }
}

static float pitch_dist(float a, float b) { return fabsf(logf(a / b)); }

void bk_poly_set_chord(void *poly, const float *freqs, int n, float velocity) {
    poly_inst *p = (poly_inst *)poly;
    if (!p || n < 0 || (n > 0 && !freqs)) return;
    if (n > BK_POLY_MAX_VOICES) n = BK_POLY_MAX_VOICES;

    if (is_mono(p)) {
        p->num_held = 0;
        for (int i = 0; i < n && i < BK_POLY_MAX_HELD; i++) {
            if (!(freqs[i] > 0.0f)) continue;
            p->held[p->num_held].key = freqs[i];
            p->held[p->num_held].velocity = velocity;
            p->num_held++;
        }
        mono_update(p);
        return;
    }

    /* Current chord slots, and which new notes are taken. */
    int old[BK_POLY_MAX_VOICES], no = 0;
    for (int s = 0; s < p->num_slots; s++)
        if (p->slots[s].state == SLOT_HELD && p->slots[s].chord) old[no++] = s;
    int used_new[BK_POLY_MAX_VOICES] = { 0 }, used_old[BK_POLY_MAX_VOICES] = { 0 };
    int moved[BK_POLY_MAX_VOICES];
    int nm = 0;

    /* Greedy pairing by smallest pitch distance: common tones (distance
     * 0) pair first and stay put; the rest move to their nearest note. */
    for (;;) {
        int bi = -1, bj = -1;
        float bd = INFINITY;
        for (int i = 0; i < no; i++) {
            if (used_old[i]) continue;
            for (int j = 0; j < n; j++) {
                if (used_new[j] || !(freqs[j] > 0.0f)) continue;
                float dd = pitch_dist(p->slots[old[i]].key, freqs[j]);
                if (dd < bd) { bd = dd; bi = i; bj = j; }
            }
        }
        if (bi < 0) break;
        used_old[bi] = used_new[bj] = 1;
        int s = old[bi];
        if (!same_key(p->slots[s].key, freqs[bj]))
            slot_start(p, s, freqs[bj], velocity, 1);
        p->slots[s].chord = 1;
        moved[nm++] = s;
    }
    for (int i = 0; i < no; i++)
        if (!used_old[i]) slot_release(p, old[i]);
    for (int j = 0; j < n; j++) {
        if (used_new[j] || !(freqs[j] > 0.0f)) continue;
        int stolen;
        int s = pick_slot(p, freqs[j], &stolen);
        /* never steal a slot this chord just placed */
        int clash = 0;
        for (int m = 0; m < nm; m++) if (moved[m] == s) clash = 1;
        if (s < 0 || clash) continue;
        slot_start(p, s, freqs[j], velocity, stolen && steal_glide(p));
        p->slots[s].chord = 1;
        moved[nm++] = s;
    }
}

/* ── Build ────────────────────────────────────────────────────────── */

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static void def_free(poly_def *d) {
    if (!d) return;
    free(d->id); free(d->name); free(d->description); free(d->params);
    free(d);
}

void bk_poly_class_free(const bk_unit_class *cls) {
    if (is_poly_class(cls)) def_free((poly_def *)cls);
}

static void p_event(void *u, const bk_event *e) {
    switch (e->type) {
    case BK_EVENT_NOTE_ON: p_note_on(u, e->value, e->velocity); break;
    case BK_EVENT_NOTE_OFF: p_note_off(u, e->value); break;
    case BK_EVENT_PARAM: p_set_param(u, e->param, e->value); break;
    case BK_EVENT_ALL_NOTES_OFF: bk_poly_all_notes_off(u); break;
    default: break;
    }
}

/* Every voice follows the transport, sounding or not, so a voice picked
 * up later is already in time. */
static void p_transport(void *u, const bk_transport *t) {
    poly_inst *p = (poly_inst *)u;
    for (int k = 0; k < p->d->max_voices; k++) p->d->voice->transport(p->states[k], t);
}

const bk_unit_class *bk_poly_build(const bk_unit_class *voice, int max_voices,
                                   const char *id, const char *name) {
    if (!voice || !voice->note_on || !voice->process || !voice->init) return NULL;
    if (max_voices < 1 || max_voices > BK_POLY_MAX_VOICES) return NULL;
    if (voice->num_outputs < 1 || voice->num_outputs > 8 || voice->num_inputs > 8) return NULL;
    for (int i = 0; i < voice->num_params; i++)
        for (int j = 0; j < BK_POLY_NUM_PARAMS; j++)
            if (strcmp(voice->params[i].id, k_poly_params[j].id) == 0) return NULL;

    poly_def *d = (poly_def *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->voice = voice;
    d->max_voices = max_voices;
    d->voice_np = voice->num_params;
    const bk_port_info *o1 = voice->num_outputs >= 2 ? bk_unit_output(voice, 1) : NULL;
    d->stereo_voice = o1 && o1->kind == BK_PORT_AUDIO;
    int nin = 0;
    for (int c = 0; c < voice->num_inputs; c++) {
        const bk_port_info *ip = bk_unit_input(voice, c);
        d->sig_of_input[c] = -1;
        for (int sg = 0; sg < NUM_SIGS; sg++)
            if (ip->kind == BK_PORT_CONTROL && strcmp(ip->id, k_sig_ports[sg]->id) == 0)
                d->sig_of_input[c] = sg;
        if (d->sig_of_input[c] == SIG_PAN) d->self_pan = 1;
        if (d->sig_of_input[c] < 0) {
            d->poly_input_of[c] = nin;
            d->inputs[nin++] = *ip;
        }
    }
    d->id = dup_str(id ? id : "poly");
    d->name = dup_str(name ? name : "Poly");
    const char *fmt = "Polyphonic ";
    size_t dl = strlen(fmt) + strlen(voice->name) + 2;
    d->description = (char *)malloc(dl);
    d->params = (bk_param_info *)calloc((size_t)(voice->num_params + BK_POLY_NUM_PARAMS), sizeof(bk_param_info));
    if (!d->id || !d->name || !d->description || !d->params) { def_free(d); return NULL; }
    memcpy(d->description, fmt, strlen(fmt));
    memcpy(d->description + strlen(fmt), voice->name, strlen(voice->name));
    d->description[dl - 2] = '.';
    d->description[dl - 1] = 0;
    memcpy(d->params, voice->params, (size_t)voice->num_params * sizeof(bk_param_info));
    memcpy(d->params + voice->num_params, k_poly_params, sizeof(k_poly_params));
    bk_param_info *pv = &d->params[voice->num_params + BK_POLY_VOICES];
    pv->max = (float)max_voices;
    pv->def = (float)max_voices;

    bk_unit_class *c = &d->cls;
    c->id = d->id;
    c->name = d->name;
    c->category = voice->category;
    c->description = d->description;
    c->references = NULL;
    c->num_inputs = nin;
    c->num_outputs = 2;
    c->inputs = nin ? d->inputs : NULL;
    c->outputs = k_out_lr;
    c->num_params = voice->num_params + BK_POLY_NUM_PARAMS;
    c->params = d->params;
    c->state_size = sizeof(poly_inst);
    c->flags = voice->flags | BK_UNIT_POLYPHONIC;
    c->memory_size = p_memory_size;
    c->init = p_init;
    c->reset = p_reset;
    c->set_param = p_set_param;
    c->get_param = p_get_param;
    c->process = p_process;
    c->note_on = p_note_on;
    c->note_off = p_note_off;
    c->active = voice->active ? p_active : NULL;
    c->seed = p_seed;
    c->event = p_event;
    c->transport = voice->transport ? p_transport : NULL;
    return c;
}
