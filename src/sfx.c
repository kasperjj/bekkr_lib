/*
 * bk_sfx — see include/bekkr/sfx.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Every effect owns `max_instances` voice slots (a voice instance of its
 * class each), laid out in the unit's external memory, so a trigger
 * never allocates. Voices run in chunks of CHUNK frames into scratch
 * buffers and are mixed down with their gain, distance low-pass and pan.
 * Note-offs and fade steps happen at chunk boundaries (about 1 ms).
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "dsp_rng.h"
#include "internal.h"
#include "bekkr/harmony.h"
#include "bekkr/sfx.h"

#define CHUNK    64
#define MAX_OUTS 8
#define FADE_S   0.003    /* a voice taken over fades out over this */
#define AIR_HZ   1500.0   /* cutoff for the farthest sound at air = 1 */

/* ── Builder ──────────────────────────────────────────────────────── */

typedef struct { char *name; bk_sfx_def def; } b_fx;

struct bk_sfx_builder {
    char *id, *name;
    char error[256];
    int voices;
    b_fx fx[BK_SFX_MAX_EFFECTS];
    int nfx;
};

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static int fail(bk_sfx_builder *b, const char *msg, const char *what) {
    size_t n = strlen(msg);
    if (n > sizeof(b->error) - 1) n = sizeof(b->error) - 1;
    memcpy(b->error, msg, n);
    b->error[n] = 0;
    if (what && n + 3 < sizeof(b->error)) {
        size_t w = strlen(what);
        if (w > sizeof(b->error) - n - 3) w = sizeof(b->error) - n - 3;
        b->error[n] = ':';
        b->error[n + 1] = ' ';
        memcpy(b->error + n + 2, what, w);
        b->error[n + 2 + w] = 0;
    }
    return -1;
}

static int valid_name(const char *s) {
    if (!s || !*s || strlen(s) > 48) return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') ||
              *s == '_' || *s == '-'))
            return 0;
    return 1;
}

bk_sfx_builder *bk_sfx_builder_new(const char *id, const char *name, int voices) {
    if (!valid_name(id) || !name || voices < 1 || voices > BK_SFX_MAX_VOICES) return NULL;
    bk_sfx_builder *b = (bk_sfx_builder *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->id = dup_str(id);
    b->name = dup_str(name);
    b->voices = voices;
    if (!b->id || !b->name) { free(b->id); free(b->name); free(b); return NULL; }
    return b;
}

void bk_sfx_builder_free(bk_sfx_builder *b) {
    if (!b) return;
    for (int i = 0; i < b->nfx; i++) free(b->fx[i].name);
    free(b->id);
    free(b->name);
    free(b);
}

const char *bk_sfx_error(const bk_sfx_builder *b) { return b ? b->error : "no builder"; }

static float clampf(float v, float lo, float hi) {
    return !(v == v) ? lo : v < lo ? lo : v > hi ? hi : v;
}

int bk_sfx_add(bk_sfx_builder *b, const char *name, const bk_sfx_def *def) {
    if (!b) return -1;
    if (b->error[0]) return -1;
    if (!valid_name(name)) return fail(b, "effect name must be letters, digits, '_' or '-'", name);
    if (b->nfx >= BK_SFX_MAX_EFFECTS) return fail(b, "too many effects", name);
    for (int i = 0; i < b->nfx; i++)
        if (strcmp(b->fx[i].name, name) == 0) return fail(b, "duplicate effect", name);
    const bk_unit_class *v = def ? def->voice : NULL;
    if (!v || !v->note_on || !v->process || !v->init || v->num_outputs < 1 || v->num_outputs > MAX_OUTS ||
        bk_unit_main_inputs(v) > 0)
        return fail(b, "an effect needs a note-driven unit with no inputs and 1 to 8 outputs", name);
    b_fx *f = &b->fx[b->nfx];
    f->def = *def;
    bk_sfx_def *d = &f->def;
    d->key = clampf(d->key, 0.0f, 127.0f);
    d->level = clampf(d->level, -60.0f, 12.0f);
    d->max_instances = d->max_instances < 1 ? 1 : d->max_instances > 32 ? 32 : d->max_instances;
    d->cooldown = clampf(d->cooldown, 0.0f, 10.0f);
    d->pitch_spread = clampf(d->pitch_spread, 0.0f, 12.0f);
    d->level_spread = clampf(d->level_spread, 0.0f, 12.0f);
    d->length = clampf(d->length, 0.0f, 60.0f);
    d->tail = clampf(d->tail, 0.0f, 60.0f);
    f->name = dup_str(name);
    if (!f->name) return fail(b, "out of memory", NULL);
    return b->nfx++;
}

/* ── Compiled class ───────────────────────────────────────────────── */

typedef struct {
    bk_unit_class cls;              /* must be first */
    char *id, *name;
    int nfx;
    char *fx_name[BK_SFX_MAX_EFFECTS];
    bk_sfx_def fx[BK_SFX_MAX_EFFECTS];
    int stereo[BK_SFX_MAX_EFFECTS];  /* the voice has a right audio output */
    int nslots;
    int slot_fx[BK_SFX_MAX_VOICES];
    bk_param_info *params;
    char **strings;
    int nstrings;
} sfx_def;

typedef struct { int fx; float hz, vel, gain, gl, gr, lp_a; } trig_t;

enum { FREE = 0, PLAYING, FADING };

typedef struct {
    void   *voice;
    int     state;
    uint64_t order;     /* when it started: lower is older */
    trig_t  t;
    float   lp_l, lp_r;
    int64_t off_at;     /* frame of its note-off, or -1 */
    int64_t end_at;     /* when it is done, for voices that can't say */
    float   fade;
    int     pending;    /* a trigger waits for the fade */
    trig_t  next;
} slot_t;

typedef struct {
    const sfx_def *d;
    float   sr;
    float  *params;
    slot_t *slots;
    int64_t *last;      /* per effect: frame of its last trigger */
    int64_t now;
    uint64_t order;
    uint32_t rng, seed;
    int     skipped;
    int     has_harmony;
    bk_harmony harmony;
    float   scratch[MAX_OUTS][CHUNK];
} sfx_inst;


static const bk_param_info k_global[BK_SFX_NUM_GLOBAL_PARAMS] = {
    { "level", "Level", "dB", "Level of every effect.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -60.0f, 12.0f, 0.0f, 0, NULL },
    { "voices", "Voices", "",
      "Most effects sounding at once (a CPU budget). Past it, a trigger takes over "
      "the oldest voice of the lowest priority at or below its own.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, (float)BK_SFX_MAX_VOICES, 32.0f, 0, NULL },
    { "ref_distance", "Reference Distance", "",
      "Within this distance (world units) an effect plays at full level and pans "
      "toward the middle.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.1f, 100.0f, 2.0f, 0, NULL },
    { "max_distance", "Max Distance", "",
      "Effects farther than this aren't played; they fade out on the way there.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 10000.0f, 60.0f, 0, NULL },
    { "rolloff", "Rolloff", "",
      "How fast level falls with distance: 1 halves it each time the distance "
      "doubles (6 dB), 0 keeps it, 2 falls twice as fast.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 3.0f, 1.0f, 0, NULL },
    { "air", "Air", "",
      "How much darker far sounds get, as air absorbs the highs: 0 none, 1 a "
      "low-pass down to 1.5 kHz at the max distance.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "width", "Width", "",
      "How far effects pan with their direction: 0 all in the middle, 1 hard "
      "left or right when straight to the side.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

#define ALIGN16(n) (((n) + 15u) & ~(size_t)15u)

static size_t voice_mem(const bk_unit_class *v, float sr) {
    return v->memory_size ? v->memory_size(v, sr) : 0;
}

static size_t s_memory_size(const bk_unit_class *cls, float sr) {
    const sfx_def *d = (const sfx_def *)cls;
    size_t m = ALIGN16((size_t)cls->num_params * sizeof(float)) +
               ALIGN16((size_t)d->nslots * sizeof(slot_t)) + ALIGN16((size_t)d->nfx * sizeof(int64_t));
    for (int k = 0; k < d->nslots; k++) {
        const bk_unit_class *v = d->fx[d->slot_fx[k]].voice;
        m += ALIGN16(v->state_size) + ALIGN16(voice_mem(v, sr));
    }
    return m;
}

static void s_reset(void *u) {
    sfx_inst *s = (sfx_inst *)u;
    const sfx_def *d = s->d;
    for (int k = 0; k < d->nslots; k++) {
        slot_t *sl = &s->slots[k];
        const bk_unit_class *v = d->fx[d->slot_fx[k]].voice;
        if (v->reset) v->reset(sl->voice);
        sl->state = FREE;
        sl->pending = 0;
        sl->lp_l = sl->lp_r = 0.0f;
    }
    for (int i = 0; i < d->nfx; i++) s->last[i] = INT64_MIN / 2;
    s->now = 0;
    s->order = 0;
    s->rng = dsp_rng_seed(s->seed);
    s->skipped = 0;
}

static bk_status s_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    const sfx_def *d = (const sfx_def *)cls;
    if (!(sr > 0.0f) || !mem) return BK_ERR_ARGUMENT;
    if (size < s_memory_size(cls, sr)) return BK_ERR_MEMORY_SIZE;
    sfx_inst *s = (sfx_inst *)u;
    memset(s, 0, sizeof(*s));
    s->d = d;
    s->sr = sr;
    unsigned char *p = (unsigned char *)mem;
    s->params = (float *)p;
    p += ALIGN16((size_t)cls->num_params * sizeof(float));
    s->slots = (slot_t *)p;
    p += ALIGN16((size_t)d->nslots * sizeof(slot_t));
    s->last = (int64_t *)p;
    p += ALIGN16((size_t)d->nfx * sizeof(int64_t));
    memset(s->slots, 0, (size_t)d->nslots * sizeof(slot_t));
    for (int k = 0; k < d->nslots; k++) {
        const bk_unit_class *v = d->fx[d->slot_fx[k]].voice;
        void *st = p;
        p += ALIGN16(v->state_size);
        size_t vm = voice_mem(v, sr);
        memset(st, 0, v->state_size);
        bk_status r = v->init(v, st, sr, vm ? p : NULL, vm);
        if (r != BK_OK) return r;
        p += ALIGN16(vm);
        if (v->seed) v->seed(st, 0x5F3759DFu * (uint32_t)(k + 1));
        s->slots[k].voice = st;
    }
    for (int i = 0; i < cls->num_params; i++) s->params[i] = cls->params[i].def;
    s->seed = 0x2545F491u;
    s_reset(u);
    return BK_OK;
}

static void s_set(void *u, int i, float v) {
    sfx_inst *s = (sfx_inst *)u;
    if (i < 0 || i >= s->d->cls.num_params) return;
    s->params[i] = bk_param_sanitize(&s->d->cls.params[i], v);
}

static float s_get(const void *u, int i) {
    const sfx_inst *s = (const sfx_inst *)u;
    return i >= 0 && i < s->d->cls.num_params ? s->params[i] : 0.0f;
}

static float db_lin(float db) { return db <= -60.0f ? 0.0f : powf(10.0f, db / 20.0f); }

/* The nearest note to `semis` whose pitch class is in the harmony (the
 * chord, or else the scale). */
static float tune(const sfx_inst *s, float semis) {
    const bk_harmony *h = &s->harmony;
    int base = (int)floorf(semis + 0.5f), best = base;
    float best_d = 1e9f;
    for (int d = -7; d <= 7; d++) {
        int n = base + d, ok = 0;
        if (h->chord_size > 0) {
            for (int i = 0; i < h->chord_size && !ok; i++) ok = (((n - h->chord[i]) % 12) + 12) % 12 == 0;
        } else {
            ok = bk_scale_contains(h->key, (bk_scale)h->scale, n);
        }
        float dist = fabsf((float)n - semis);
        if (ok && dist < best_d) { best_d = dist; best = n; }
    }
    return (float)best;
}

static void start(sfx_inst *s, int k, const trig_t *t) {
    slot_t *sl = &s->slots[k];
    const bk_sfx_def *def = &s->d->fx[t->fx];
    const bk_unit_class *v = def->voice;
    if (v->reset) v->reset(sl->voice);
    v->note_on(sl->voice, t->hz, t->vel);
    sl->t = *t;
    sl->state = PLAYING;
    sl->pending = 0;
    sl->fade = 1.0f;
    sl->lp_l = sl->lp_r = 0.0f;
    sl->order = ++s->order;
    sl->off_at = def->length > 0.0f && v->note_off ? s->now + (int64_t)(def->length * s->sr) : -1;
    sl->end_at = (sl->off_at >= 0 ? sl->off_at : s->now) + (int64_t)((def->length + def->tail) * s->sr) + 1;
}

/* Takes slot k over: it fades out, then plays `t` (or frees, if NULL). */
static void take_over(sfx_inst *s, int k, const trig_t *t) {
    slot_t *sl = &s->slots[k];
    if (sl->state == FREE) {
        if (t) start(s, k, t);
        return;
    }
    if (sl->state == PLAYING) {
        sl->state = FADING;
        sl->fade = 1.0f;
    }
    sl->pending = t != NULL;
    if (t) sl->next = *t;
}

/* Voices counted against the budget: playing, or about to. */
static int sounding(const sfx_inst *s) {
    int n = 0;
    for (int k = 0; k < s->d->nslots; k++)
        n += s->slots[k].state == PLAYING || (s->slots[k].state == FADING && s->slots[k].pending);
    return n;
}

void bk_sfx_trigger(void *u, int fx, float x, float y, float pitch, float velocity) {
    sfx_inst *s = (sfx_inst *)u;
    const sfx_def *d = s->d;
    if (fx < 0 || fx >= d->nfx || !(x == x) || !(y == y) || !(pitch == pitch)) { s->skipped++; return; }
    const bk_sfx_def *def = &d->fx[fx];
    if ((double)(s->now - s->last[fx]) < (double)def->cooldown * s->sr) { s->skipped++; return; }

    /* where: level, pan and air from the position */
    float dist_gain = 1.0f, pan = 0.0f, lp_a = 1.0f;
    if (def->spatial) {
        const float ref = s->params[BK_SFX_REF_DISTANCE];
        const float maxd = fmaxf(s->params[BK_SFX_MAX_DISTANCE], ref * 1.01f);
        float dist = sqrtf(x * x + y * y);
        if (dist >= maxd) { s->skipped++; return; }
        if (dist > ref) dist_gain = powf(ref / dist, s->params[BK_SFX_ROLLOFF]);
        float edge = (dist - 0.8f * maxd) / (0.2f * maxd);   /* fade out over the last 20 % */
        if (edge > 0.0f) dist_gain *= 1.0f - edge * edge * (3.0f - 2.0f * edge);
        pan = s->params[BK_SFX_WIDTH] * x / sqrtf(x * x + y * y + ref * ref);
        float far = clampf((dist - ref) / (maxd - ref), 0.0f, 1.0f) * s->params[BK_SFX_AIR];
        double fc = 20000.0 * pow(AIR_HZ / 20000.0, (double)far);
        lp_a = fc >= 0.45 * s->sr ? 1.0f : (float)(1.0 - exp(-BK_TWO_PI * fc / s->sr));
    }
    /* what: varied pitch and level, tuned if musical */
    float semis = def->key + pitch + (float)dsp_rng_bipolar(&s->rng) * def->pitch_spread;
    float vary = (float)dsp_rng_bipolar(&s->rng) * def->level_spread;
    if (def->musical && s->has_harmony) semis = tune(s, semis);
    trig_t t;
    t.fx = fx;
    t.hz = bk_note_to_hz(clampf(semis, 0.0f, 135.0f));
    t.vel = clampf(velocity, 0.0f, 1.0f);
    t.gain = db_lin(vary) * dist_gain;
    t.lp_a = lp_a;
    if (d->stereo[fx]) {   /* balance */
        t.gl = pan > 0.0f ? 1.0f - pan : 1.0f;
        t.gr = pan < 0.0f ? 1.0f + pan : 1.0f;
    } else {               /* constant power */
        float a = (pan + 1.0f) * (float)(BK_PI / 4.0);
        t.gl = cosf(a);
        t.gr = sinf(a);
    }

    /* who plays it */
    int own = 0, free_own = -1, oldest_own = -1;
    for (int k = 0; k < d->nslots; k++) {
        if (d->slot_fx[k] != fx) continue;
        const slot_t *sl = &s->slots[k];
        int busy = sl->state == PLAYING || (sl->state == FADING && sl->pending);
        own += busy;
        if (!busy && (free_own < 0 || sl->state == FREE)) free_own = k;
        if (sl->state == PLAYING && (oldest_own < 0 || sl->order < s->slots[oldest_own].order)) oldest_own = k;
    }
    if (own >= def->max_instances || free_own < 0) {   /* its own oldest */
        if (oldest_own < 0) { s->skipped++; return; }
        take_over(s, oldest_own, &t);
        s->last[fx] = s->now;
        return;
    }
    if (sounding(s) >= (int)s->params[BK_SFX_VOICES]) {   /* over budget: someone yields */
        int victim = -1;
        for (int k = 0; k < d->nslots; k++) {
            const slot_t *sl = &s->slots[k];
            if (sl->state != PLAYING) continue;
            int pr = d->fx[d->slot_fx[k]].priority;
            if (pr > def->priority) continue;
            if (victim < 0) { victim = k; continue; }
            int vp = d->fx[d->slot_fx[victim]].priority;
            if (pr < vp || (pr == vp && sl->order < s->slots[victim].order)) victim = k;
        }
        if (victim < 0) { s->skipped++; return; }
        take_over(s, victim, NULL);
    }
    take_over(s, free_own, &t);
    s->last[fx] = s->now;
}

static void s_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    sfx_inst *s = (sfx_inst *)u;
    const sfx_def *d = s->d;
    const float master = db_lin(s->params[BK_SFX_LEVEL]);
    const float fade_step = 1.0f / (float)(FADE_S * s->sr);
    float *outs[MAX_OUTS];
    for (int c = 0; c < MAX_OUTS; c++) outs[c] = s->scratch[c];
    for (int pos = 0; pos < n; ) {
        int len = n - pos < CHUNK ? n - pos : CHUNK;
        float *L = out[0] + pos, *R = out[1] + pos;
        memset(L, 0, (size_t)len * sizeof(float));
        memset(R, 0, (size_t)len * sizeof(float));
        for (int k = 0; k < d->nslots; k++) {
            slot_t *sl = &s->slots[k];
            if (sl->state == FREE) continue;
            const int fx = sl->t.fx;
            const bk_unit_class *v = d->fx[fx].voice;
            if (sl->off_at >= 0 && s->now >= sl->off_at) {
                v->note_off(sl->voice, sl->t.hz);
                sl->off_at = -1;
            }
            v->process(sl->voice, NULL, outs, len);
            const float g = master * db_lin(s->params[BK_SFX_NUM_GLOBAL_PARAMS + fx]) * sl->t.gain;
            const float gl = g * sl->t.gl, gr = g * sl->t.gr, a = sl->t.lp_a;
            const float *vl = outs[0], *vr = d->stereo[fx] ? outs[1] : outs[0];
            float lp_l = sl->lp_l, lp_r = sl->lp_r, fade = sl->fade;
            const int fading = sl->state == FADING;
            for (int i = 0; i < len; i++) {
                lp_l += a * (vl[i] - lp_l);
                lp_r += a * (vr[i] - lp_r);
                float f = 1.0f;
                if (fading) {
                    fade -= fade_step;
                    f = fade > 0.0f ? fade : 0.0f;
                }
                L[i] += lp_l * gl * f;
                R[i] += lp_r * gr * f;
            }
            sl->lp_l = lp_l;
            sl->lp_r = lp_r;
            sl->fade = fade;
            if (fading && fade <= 0.0f) {
                if (sl->pending) start(s, k, &sl->next);
                else sl->state = FREE;
            } else if (sl->state == PLAYING) {
                int done = v->active ? (!v->active(sl->voice) && sl->off_at < 0)
                                     : s->now + len >= sl->end_at;
                if (done) sl->state = FREE;
            }
        }
        s->now += len;
        pos += len;
    }
}

static int s_active(const void *u) {
    const sfx_inst *s = (const sfx_inst *)u;
    for (int k = 0; k < s->d->nslots; k++)
        if (s->slots[k].state != FREE) return 1;
    return 0;
}

static void s_seed(void *u, uint32_t seed) {
    sfx_inst *s = (sfx_inst *)u;
    s->seed = seed;
    s->rng = dsp_rng_seed(seed);
    for (int k = 0; k < s->d->nslots; k++) {
        const bk_unit_class *v = s->d->fx[s->d->slot_fx[k]].voice;
        if (v->seed) v->seed(s->slots[k].voice, seed * 0x9E3779B9u + (uint32_t)k);
    }
}

static void s_event(void *u, const bk_event *e) {
    sfx_inst *s = (sfx_inst *)u;
    switch (e->type) {
    case BK_EVENT_TRIGGER: bk_sfx_trigger(u, e->param, e->x, e->y, e->value, e->velocity); break;
    case BK_EVENT_PARAM: s_set(u, e->param, e->value); break;
    case BK_EVENT_ALL_NOTES_OFF:
        for (int k = 0; k < s->d->nslots; k++) take_over(s, k, NULL);
        break;
    default: break;
    }
}

static void s_transport(void *u, const bk_transport *t) {
    sfx_inst *s = (sfx_inst *)u;
    s->has_harmony = t->harmony != NULL;
    if (t->harmony) s->harmony = *t->harmony;
}

int bk_sfx_voices_sounding(const void *u) { return u ? sounding((const sfx_inst *)u) : 0; }
int bk_sfx_skipped(const void *u) { return u ? ((const sfx_inst *)u)->skipped : 0; }

static const bk_port_info k_outputs[2] = {
    { "out_left", "Out L", "", "Left.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "Right.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

/* ── Building ─────────────────────────────────────────────────────── */

static void def_free(sfx_def *d) {
    if (!d) return;
    for (int i = 0; i < d->nstrings; i++) free(d->strings[i]);
    for (int i = 0; i < d->nfx; i++) free(d->fx_name[i]);
    free(d->strings);
    free(d->params);
    free(d->id);
    free(d->name);
    free(d);
}

void bk_sfx_class_free(const bk_unit_class *cls) {
    if (cls && cls->init == s_init) def_free((sfx_def *)cls);
}

static char *cat(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    char *r = (char *)malloc(na + nb + 1);
    if (r) { memcpy(r, a, na); memcpy(r + na, b, nb + 1); }
    return r;
}

const bk_unit_class *bk_sfx_build(bk_sfx_builder *b) {
    if (!b || b->error[0]) return NULL;
    if (b->nfx == 0) { fail(b, "no effects", NULL); return NULL; }
    sfx_def *d = (sfx_def *)calloc(1, sizeof(*d));
    if (!d) { fail(b, "out of memory", NULL); return NULL; }
    d->nfx = b->nfx;
    /* slots: each effect's instances, capped to the pool size in turn */
    int total = 0;
    for (int i = 0; i < b->nfx; i++) total += b->fx[i].def.max_instances;
    for (int i = 0; i < b->nfx; i++) {
        d->fx[i] = b->fx[i].def;
        int share = b->fx[i].def.max_instances;
        if (total > b->voices) {   /* scale down, at least one each */
            share = share * b->voices / total;
            if (share < 1) share = 1;
        }
        d->fx[i].max_instances = share;
        for (int k = 0; k < share && d->nslots < BK_SFX_MAX_VOICES; k++) d->slot_fx[d->nslots++] = i;
        const bk_port_info *o1 = d->fx[i].voice->num_outputs >= 2 ? bk_unit_output(d->fx[i].voice, 1) : NULL;
        d->stereo[i] = o1 && o1->kind == BK_PORT_AUDIO;
    }
    int np = BK_SFX_NUM_GLOBAL_PARAMS + b->nfx;
    d->params = (bk_param_info *)calloc((size_t)np, sizeof(bk_param_info));
    d->strings = (char **)calloc((size_t)(2 * b->nfx + 2), sizeof(char *));
    if (!d->params || !d->strings) goto oom;
    memcpy(d->params, k_global, sizeof(k_global));
    d->params[BK_SFX_VOICES].max = (float)d->nslots;
    d->params[BK_SFX_VOICES].def = (float)d->nslots;
    for (int i = 0; i < b->nfx; i++) {
        bk_param_info *p = &d->params[BK_SFX_NUM_GLOBAL_PARAMS + i];
        char *pid = cat(b->fx[i].name, ".level"), *pname = cat(b->fx[i].name, " Level");
        if (!pid || !pname) { free(pid); free(pname); goto oom; }
        d->strings[d->nstrings++] = pid;
        d->strings[d->nstrings++] = pname;
        *p = (bk_param_info){ pid, pname, "dB", "Level of this effect.", BK_PARAM_FLOAT,
                              BK_CURVE_LINEAR, -60.0f, 12.0f, d->fx[i].level, 0, NULL };
        d->fx_name[i] = b->fx[i].name;
        b->fx[i].name = NULL;
    }
    d->id = b->id;
    d->name = b->name;
    b->id = b->name = NULL;
    bk_unit_class *c = &d->cls;
    c->id = d->id;
    c->name = d->name;
    c->category = "utility";
    c->description = "Sound effects: a pool of one-shot voices with priorities, limits, "
        "cooldowns, variation and 2D placement (bk_sfx).";
    c->num_inputs = 0;
    c->num_outputs = 2;
    c->outputs = k_outputs;
    c->num_params = np;
    c->params = d->params;
    c->state_size = sizeof(sfx_inst);
    c->flags = BK_UNIT_SELF_NOISE;
    c->memory_size = s_memory_size;
    c->init = s_init;
    c->reset = s_reset;
    c->set_param = s_set;
    c->get_param = s_get;
    c->process = s_process;
    c->active = s_active;
    c->seed = s_seed;
    c->event = s_event;
    c->transport = s_transport;
    bk_sfx_builder_free(b);
    return c;
oom:
    for (int i = 0; i < b->nfx; i++) if (!b->fx[i].name) b->fx[i].name = d->fx_name[i], d->fx_name[i] = NULL;
    def_free(d);
    fail(b, "out of memory", NULL);
    return NULL;
}

int bk_sfx_effect(const bk_unit_class *cls, const char *name) {
    if (!cls || cls->init != s_init || !name) return -1;
    const sfx_def *d = (const sfx_def *)cls;
    for (int i = 0; i < d->nfx; i++)
        if (strcmp(d->fx_name[i], name) == 0) return i;
    return -1;
}

int bk_sfx_level_param(const bk_unit_class *cls, int effect) {
    if (!cls || cls->init != s_init) return -1;
    const sfx_def *d = (const sfx_def *)cls;
    return effect >= 0 && effect < d->nfx ? BK_SFX_NUM_GLOBAL_PARAMS + effect : -1;
}
