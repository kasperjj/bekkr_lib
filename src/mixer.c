/*
 * bk_mixer — see include/bekkr/mixer.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The builder compiles the strip tree into a bk_patch (channel nodes,
 * insert nodes, sources, send nodes, all wired), then wraps the patch in
 * a thin class that adds solo, which needs to look across strips.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "bekkr/channel.h"
#include "bekkr/mixer.h"
#include "bekkr/patch.h"

enum { K_MASTER, K_BUS, K_SOURCE, K_INPUT };

typedef struct {
    char *name;
    int kind, parent;
    const bk_unit_class *src;
    int channels;                       /* K_INPUT */
    float ctrl[BK_MIXER_NUM_CONTROLS];
} m_strip;

typedef struct { int strip; const bk_unit_class *cls; char *name; } m_insert;
typedef struct { int is_source, handle, param; float value; } m_set;
typedef struct { int is_source, handle, param; } m_expose;
typedef struct { int from, bus, pre; float db; } m_send;
typedef struct { int insert, from, pre; } m_key;

struct bk_mixer_builder {
    char *id, *name;
    char error[256];
    m_strip *strips; int num_strips, cap_strips;
    m_insert *inserts; int num_inserts, cap_inserts;
    m_set *sets; int num_sets, cap_sets;
    m_expose *exposes; int num_exposes, cap_exposes;
    m_send *sends; int num_sends, cap_sends;
    m_key *keys; int num_keys, cap_keys;
};

static const char *const k_control_ids[BK_MIXER_NUM_CONTROLS] = {
    "trim", "polarity", "pan", "level", "mute", "solo" };
static const char *const k_control_names[BK_MIXER_NUM_CONTROLS] = {
    "Trim", "Polarity", "Pan", "Level", "Mute", "Solo" };
static const int k_control_param[BK_MIXER_NUM_CONTROLS - 1] = {
    BK_CHANNEL_TRIM, BK_CHANNEL_POLARITY, BK_CHANNEL_PAN, BK_CHANNEL_LEVEL, BK_CHANNEL_MUTE };

/* ── Builder ──────────────────────────────────────────────────────── */

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static char *fmt(const char *f, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, f);
    vsnprintf(tmp, sizeof tmp, f, ap);
    va_end(ap);
    return dup_str(tmp);
}

static int fail(bk_mixer_builder *b, const char *msg, const char *what) {
    if (!b->error[0]) snprintf(b->error, sizeof b->error, "%s%s%s", msg, what ? ": " : "", what ? what : "");
    return -1;
}

static int grow(void **arr, int *cap, int n, size_t elem) {
    if (n < *cap) return 1;
    int nc = *cap ? 2 * *cap : 8;
    void *p = realloc(*arr, (size_t)nc * elem);
    if (!p) return 0;
    *arr = p;
    *cap = nc;
    return 1;
}
#define GROW(b, a, n, c) grow((void **)&(b)->a, &(b)->c, (b)->n, sizeof(*(b)->a))

static int valid_name(const char *s) {
    if (!s || !s[0] || strlen(s) > 48) return 0;
    for (; *s; s++) {
        char c = *s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int ok(const bk_mixer_builder *b) { return b && !b->error[0]; }
static int valid_strip(const bk_mixer_builder *b, int s) { return s >= 0 && s < b->num_strips; }
static int is_bus(const bk_mixer_builder *b, int s) {
    return valid_strip(b, s) && (b->strips[s].kind == K_MASTER || b->strips[s].kind == K_BUS);
}

static int add_strip(bk_mixer_builder *b, const char *name, int kind, int parent) {
    if (!valid_name(name)) return fail(b, "strip name must be letters, digits, '_' or '-'", name);
    if (strcmp(name, "meter") == 0) return fail(b, "reserved strip name", name);
    for (int i = 0; i < b->num_strips; i++)
        if (strcmp(b->strips[i].name, name) == 0) return fail(b, "duplicate strip name", name);
    if (kind != K_MASTER && !is_bus(b, parent)) return fail(b, "strip must feed a bus", name);
    if (!GROW(b, strips, num_strips, cap_strips)) return fail(b, "out of memory", NULL);
    m_strip *s = &b->strips[b->num_strips];
    memset(s, 0, sizeof(*s));
    s->name = dup_str(name);
    if (!s->name) return fail(b, "out of memory", NULL);
    s->kind = kind;
    s->parent = kind == K_MASTER ? -1 : parent;
    for (int c = 0; c < BK_MIXER_NUM_CONTROLS - 1; c++)
        s->ctrl[c] = bk_channel_class.params[k_control_param[c]].def;
    s->ctrl[BK_MIXER_SOLO] = 0.0f;
    return b->num_strips++;
}

bk_mixer_builder *bk_mixer_builder_new(const char *id, const char *name) {
    if (!id || !id[0] || !name) return NULL;
    bk_mixer_builder *b = (bk_mixer_builder *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->id = dup_str(id);
    b->name = dup_str(name);
    if (!b->id || !b->name || add_strip(b, "master", K_MASTER, -1) != BK_MIXER_MASTER) {
        bk_mixer_builder_free(b);
        return NULL;
    }
    return b;
}

void bk_mixer_builder_free(bk_mixer_builder *b) {
    if (!b) return;
    for (int i = 0; i < b->num_strips; i++) free(b->strips[i].name);
    for (int i = 0; i < b->num_inserts; i++) free(b->inserts[i].name);
    free(b->strips); free(b->inserts); free(b->sets); free(b->exposes); free(b->sends);
    free(b->keys);
    free(b->id); free(b->name);
    free(b);
}

const char *bk_mixer_error(const bk_mixer_builder *b) { return b ? b->error : "no builder"; }

int bk_mixer_add_bus(bk_mixer_builder *b, const char *name, int parent) {
    if (!ok(b)) return -1;
    return add_strip(b, name, K_BUS, parent);
}

int bk_mixer_add_source(bk_mixer_builder *b, const char *name, const bk_unit_class *source, int bus) {
    if (!ok(b)) return -1;
    if (!source || source->num_outputs < 1) return fail(b, "source needs an output", name);
    int s = add_strip(b, name, K_SOURCE, bus);
    if (s >= 0) b->strips[s].src = source;
    return s;
}

int bk_mixer_add_input(bk_mixer_builder *b, const char *name, int channels, int bus) {
    if (!ok(b)) return -1;
    if (channels != 1 && channels != 2) return fail(b, "input needs 1 or 2 channels", name);
    int s = add_strip(b, name, K_INPUT, bus);
    if (s >= 0) b->strips[s].channels = channels;
    return s;
}

int bk_mixer_insert(bk_mixer_builder *b, int strip, const bk_unit_class *cls, const char *name) {
    if (!ok(b)) return -1;
    if (!valid_strip(b, strip)) return fail(b, "bk_mixer_insert: no such strip", name);
    if (!cls || bk_unit_main_inputs(cls) < 1 || cls->num_outputs < 1)
        return fail(b, "insert needs audio in and out", name);
    if (!valid_name(name)) return fail(b, "insert name must be letters, digits, '_' or '-'", name);
    if (strcmp(name, "source") == 0 || strcmp(name, "send") == 0)
        return fail(b, "reserved insert name", name);
    for (int i = 0; i < b->num_inserts; i++)
        if (b->inserts[i].strip == strip && strcmp(b->inserts[i].name, name) == 0)
            return fail(b, "duplicate insert name on strip", name);
    if (!GROW(b, inserts, num_inserts, cap_inserts)) return fail(b, "out of memory", NULL);
    m_insert *in = &b->inserts[b->num_inserts];
    in->strip = strip;
    in->cls = cls;
    in->name = dup_str(name);
    if (!in->name) return fail(b, "out of memory", NULL);
    return b->num_inserts++;
}

static const bk_unit_class *target_class(bk_mixer_builder *b, int is_source, int handle) {
    if (is_source) {
        if (!valid_strip(b, handle) || b->strips[handle].kind != K_SOURCE) return NULL;
        return b->strips[handle].src;
    }
    if (handle < 0 || handle >= b->num_inserts) return NULL;
    return b->inserts[handle].cls;
}

static bk_status add_set(bk_mixer_builder *b, int is_source, int handle, int param, float value) {
    if (!ok(b)) return BK_ERR_ARGUMENT;
    const bk_unit_class *c = target_class(b, is_source, handle);
    if (!c) { fail(b, is_source ? "not a source channel" : "no such insert", NULL); return BK_ERR_ARGUMENT; }
    if (param < 0 || param >= c->num_params) { fail(b, "no such param", c->id); return BK_ERR_ARGUMENT; }
    if (!GROW(b, sets, num_sets, cap_sets)) { fail(b, "out of memory", NULL); return BK_ERR_ARGUMENT; }
    b->sets[b->num_sets++] = (m_set){ is_source, handle, param, value };
    return BK_OK;
}

static bk_status add_expose(bk_mixer_builder *b, int is_source, int handle, int param) {
    if (!ok(b)) return BK_ERR_ARGUMENT;
    const bk_unit_class *c = target_class(b, is_source, handle);
    if (!c) { fail(b, is_source ? "not a source channel" : "no such insert", NULL); return BK_ERR_ARGUMENT; }
    if (param < 0 || param >= c->num_params) { fail(b, "no such param", c->id); return BK_ERR_ARGUMENT; }
    for (int i = 0; i < b->num_exposes; i++) {
        const m_expose *e = &b->exposes[i];
        if (e->is_source == is_source && e->handle == handle && e->param == param) {
            fail(b, "param already exposed", c->params[param].id);
            return BK_ERR_ARGUMENT;
        }
    }
    if (!GROW(b, exposes, num_exposes, cap_exposes)) { fail(b, "out of memory", NULL); return BK_ERR_ARGUMENT; }
    b->exposes[b->num_exposes++] = (m_expose){ is_source, handle, param };
    return BK_OK;
}

bk_status bk_mixer_insert_set(bk_mixer_builder *b, int insert, int param, float value) {
    return add_set(b, 0, insert, param, value);
}
bk_status bk_mixer_expose_insert(bk_mixer_builder *b, int insert, int param) {
    return add_expose(b, 0, insert, param);
}
bk_status bk_mixer_source_set(bk_mixer_builder *b, int strip, int param, float value) {
    return add_set(b, 1, strip, param, value);
}
bk_status bk_mixer_expose_source(bk_mixer_builder *b, int strip, int param) {
    return add_expose(b, 1, strip, param);
}

bk_status bk_mixer_set(bk_mixer_builder *b, int strip, bk_mixer_control control, float value) {
    if (!ok(b)) return BK_ERR_ARGUMENT;
    if (!valid_strip(b, strip) || (int)control < 0 || control >= BK_MIXER_NUM_CONTROLS ||
        (control == BK_MIXER_SOLO && strip == BK_MIXER_MASTER) || !(value == value)) {
        fail(b, "bk_mixer_set: bad strip, control or value", NULL);
        return BK_ERR_ARGUMENT;
    }
    if (control == BK_MIXER_SOLO) value = value >= 0.5f ? 1.0f : 0.0f;
    else value = bk_param_sanitize(&bk_channel_class.params[k_control_param[control]], value);
    b->strips[strip].ctrl[control] = value;
    return BK_OK;
}

/* Does following parents and sends from `s` reach `target`? */
static int reaches(const bk_mixer_builder *b, int s, int target, int depth) {
    if (s == target) return 1;
    if (depth > b->num_strips + b->num_sends + b->num_keys) return 1;   /* already a loop */
    if (b->strips[s].parent >= 0 && reaches(b, b->strips[s].parent, target, depth + 1)) return 1;
    for (int i = 0; i < b->num_sends; i++)
        if (b->sends[i].from == s && reaches(b, b->sends[i].bus, target, depth + 1)) return 1;
    for (int i = 0; i < b->num_keys; i++)
        if (b->keys[i].from == s && reaches(b, b->inserts[b->keys[i].insert].strip, target, depth + 1))
            return 1;
    return 0;
}

bk_status bk_mixer_send(bk_mixer_builder *b, int from, int bus, float level_db, int pre_fader) {
    if (!ok(b)) return BK_ERR_ARGUMENT;
    if (!valid_strip(b, from) || from == BK_MIXER_MASTER) {
        fail(b, "bk_mixer_send: sends come from a channel or bus", NULL);
        return BK_ERR_ARGUMENT;
    }
    if (!is_bus(b, bus) || bus == from) { fail(b, "bk_mixer_send: sends go to another bus", NULL); return BK_ERR_ARGUMENT; }
    for (int i = 0; i < b->num_sends; i++)
        if (b->sends[i].from == from && b->sends[i].bus == bus) {
            fail(b, "bk_mixer_send: duplicate send", b->strips[from].name);
            return BK_ERR_ARGUMENT;
        }
    if (reaches(b, bus, from, 0)) {
        fail(b, "bk_mixer_send: the send would loop back", b->strips[from].name);
        return BK_ERR_ARGUMENT;
    }
    if (!(level_db == level_db)) { fail(b, "bk_mixer_send: NaN level", NULL); return BK_ERR_ARGUMENT; }
    if (!GROW(b, sends, num_sends, cap_sends)) { fail(b, "out of memory", NULL); return BK_ERR_ARGUMENT; }
    b->sends[b->num_sends++] = (m_send){ from, bus, pre_fader ? 1 : 0,
        bk_param_sanitize(&bk_channel_class.params[BK_CHANNEL_LEVEL], level_db) };
    return BK_OK;
}

bk_status bk_mixer_sidechain(bk_mixer_builder *b, int insert, int from, int pre_fader) {
    if (!ok(b)) return BK_ERR_ARGUMENT;
    if (insert < 0 || insert >= b->num_inserts) {
        fail(b, "bk_mixer_sidechain: no such insert", NULL);
        return BK_ERR_ARGUMENT;
    }
    const m_insert *in = &b->inserts[insert];
    if (bk_unit_main_inputs(in->cls) == in->cls->num_inputs) {
        fail(b, "bk_mixer_sidechain: the insert has no key input", in->name);
        return BK_ERR_ARGUMENT;
    }
    if (!valid_strip(b, from)) { fail(b, "bk_mixer_sidechain: no such strip", NULL); return BK_ERR_ARGUMENT; }
    for (int i = 0; i < b->num_keys; i++)
        if (b->keys[i].insert == insert) {
            fail(b, "bk_mixer_sidechain: the insert already has a key", in->name);
            return BK_ERR_ARGUMENT;
        }
    if (reaches(b, in->strip, from, 0)) {
        fail(b, "bk_mixer_sidechain: the key would loop back", b->strips[from].name);
        return BK_ERR_ARGUMENT;
    }
    if (!GROW(b, keys, num_keys, cap_keys)) { fail(b, "out of memory", NULL); return BK_ERR_ARGUMENT; }
    b->keys[b->num_keys++] = (m_key){ insert, from, pre_fader ? 1 : 0 };
    return BK_OK;
}

/* ── Compiled mixer ───────────────────────────────────────────────── */

typedef struct {
    bk_unit_class cls;          /* must be first */
    const bk_unit_class *patch;
    char *id, *name;
    bk_param_info *params;
    char **strings; int num_strings;
    int *to_patch;              /* per mixer param: patch param, or -1 for solo */
    int *solo_strip;            /* per mixer param: strip it solos, or -1 */
    int num_strips;
    int *parent, *kind;
    int *solo_mute;             /* per strip: patch param of its solo mute, or -1 */
    int *source_node;           /* per strip: patch node of its source, or -1 */
    int *channel_node;          /* per strip: patch node of its channel */
    int *insert_node; int num_inserts;   /* per insert: two patch nodes (second -1 unless a pair) */
    int *control;               /* num_strips × BK_MIXER_NUM_CONTROLS mixer params */
    m_send *sends; int *send_param; int num_sends;
} mixer_def;

typedef struct {
    const mixer_def *d;
    float *values;              /* mixer param values (solo is kept here) */
    bk_held_notes *held;        /* per strip: notes its source holds */
    void *patch;
} mixer_inst;

#define ALIGN16(x) (((x) + 15u) & ~(size_t)15u)

static const mixer_def *mdef(const bk_unit_class *cls) { return (const mixer_def *)cls; }

static size_t m_memory_size(const bk_unit_class *cls, float sr) {
    const mixer_def *d = mdef(cls);
    size_t pm = d->patch->memory_size ? d->patch->memory_size(d->patch, sr) : 0;
    return ALIGN16((size_t)d->cls.num_params * sizeof(float)) +
           ALIGN16((size_t)d->num_strips * sizeof(bk_held_notes)) + ALIGN16(d->patch->state_size) + pm;
}

static int solo_audible(const mixer_inst *m, int s) {
    const mixer_def *d = m->d;
    for (int p = s; p >= 0; p = d->parent[p]) {
        int sp = d->control[p * BK_MIXER_NUM_CONTROLS + BK_MIXER_SOLO];
        if (sp >= 0 && m->values[sp] >= 0.5f) return 1;
    }
    return 0;
}

static void apply_solo(mixer_inst *m) {
    const mixer_def *d = m->d;
    int any = 0;
    for (int i = 0; i < d->cls.num_params; i++)
        if (d->solo_strip[i] >= 0 && m->values[i] >= 0.5f) any = 1;
    for (int s = 0; s < d->num_strips; s++) {
        if (d->solo_mute[s] < 0) continue;
        float mute = (any && !solo_audible(m, s)) ? 1.0f : 0.0f;
        d->patch->set_param(m->patch, d->solo_mute[s], mute);
    }
}

static bk_status m_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    if (!cls || !u || !(sr > 0.0f) || !mem) return BK_ERR_ARGUMENT;
    const mixer_def *d = mdef(cls);
    size_t need = m_memory_size(cls, sr);
    if (size < need) return BK_ERR_MEMORY_SIZE;
    unsigned char *p = (unsigned char *)mem;
    mixer_inst *m = (mixer_inst *)u;
    m->d = d;
    m->values = (float *)p;
    p += ALIGN16((size_t)d->cls.num_params * sizeof(float));
    m->held = (bk_held_notes *)p;
    memset(m->held, 0, (size_t)d->num_strips * sizeof(bk_held_notes));
    p += ALIGN16((size_t)d->num_strips * sizeof(bk_held_notes));
    m->patch = p;
    memset(m->patch, 0, d->patch->state_size);
    p += ALIGN16(d->patch->state_size);
    size_t pm = need - (size_t)(p - (unsigned char *)mem);
    bk_status st = d->patch->init(d->patch, m->patch, sr, pm ? p : NULL, pm);
    if (st != BK_OK) return st;
    for (int i = 0; i < d->cls.num_params; i++) m->values[i] = d->params[i].def;
    apply_solo(m);
    d->patch->reset(m->patch);
    return BK_OK;
}

static void m_reset(void *u) {
    mixer_inst *m = (mixer_inst *)u;
    memset(m->held, 0, (size_t)m->d->num_strips * sizeof(bk_held_notes));
    m->d->patch->reset(m->patch);
}

static void m_set_param(void *u, int param, float value) {
    mixer_inst *m = (mixer_inst *)u;
    const mixer_def *d = m->d;
    if (param < 0 || param >= d->cls.num_params) return;
    float v = bk_param_sanitize(&d->params[param], value);
    if (v == m->values[param]) return;
    m->values[param] = v;
    if (d->to_patch[param] >= 0) d->patch->set_param(m->patch, d->to_patch[param], v);
    else apply_solo(m);
}

static float m_get(const void *u, int param) {
    const mixer_inst *m = (const mixer_inst *)u;
    if (param < 0 || param >= m->d->cls.num_params) return 0.0f;
    return m->values[param];
}

static void m_process(void *u, const float *const *in, float *const *out, int n) {
    mixer_inst *m = (mixer_inst *)u;
    m->d->patch->process(m->patch, in, out, n);
}

static int m_active(const void *u) {
    const mixer_inst *m = (const mixer_inst *)u;
    return m->d->patch->active ? m->d->patch->active(m->patch) : 0;
}

static void m_seed(void *u, uint32_t seed) {
    mixer_inst *m = (mixer_inst *)u;
    if (m->d->patch->seed) m->d->patch->seed(m->patch, seed);
}

/* An event for the source of strip `s`. Notes are remembered, so
 * all-notes-off can release them through a plain unit's note_off. */
static void source_event(mixer_inst *m, int s, const bk_event *e) {
    const mixer_def *d = m->d;
    if (s < 0 || s >= d->num_strips || d->source_node[s] < 0) return;
    const bk_unit_class *c = bk_patch_node_class(d->patch, d->source_node[s]);
    void *u = bk_patch_node(d->patch, m->patch, d->source_node[s]);
    bk_held_notes *h = &m->held[s];
    bk_event inner = *e;
    inner.target = 0;
    if (e->type == BK_EVENT_NOTE_ON) bk_held_add(h, e->value);
    else if (e->type == BK_EVENT_NOTE_OFF) bk_held_remove(h, e->value);
    else if (e->type == BK_EVENT_ALL_NOTES_OFF) {
        if (c->note_off)
            while (h->count > 0) c->note_off(u, h->note[--h->count]);
        h->count = 0;
    }
    bk_unit_event(c, u, &inner);
}

/* Events: target 0 is the mixer itself (its params; all-notes-off goes
 * to every source); a source channel's strip addresses its unit. */
static void m_event(void *u, const bk_event *e) {
    mixer_inst *m = (mixer_inst *)u;
    const mixer_def *d = m->d;
    if (e->target == 0) {
        if (e->type == BK_EVENT_PARAM) {
            m_set_param(u, e->param, e->value);
        } else if (e->type == BK_EVENT_ALL_NOTES_OFF) {
            for (int s = 0; s < d->num_strips; s++) source_event(m, s, e);
        }
        return;
    }
    source_event(m, e->target, e);
}

static void m_transport(void *u, const bk_transport *t) {
    mixer_inst *m = (mixer_inst *)u;
    m->d->patch->transport(m->patch, t);
}

static void free_def(mixer_def *d) {
    if (!d) return;
    bk_patch_class_free(d->patch);
    for (int i = 0; i < d->num_strings; i++) free(d->strings[i]);
    free(d->strings); free(d->params); free(d->to_patch); free(d->solo_strip);
    free(d->parent); free(d->kind); free(d->solo_mute); free(d->source_node); free(d->channel_node); free(d->insert_node);
    free(d->control); free(d->sends); free(d->send_param);
    free(d->id); free(d->name);
    free(d);
}

void bk_mixer_class_free(const bk_unit_class *cls) {
    if (!cls || cls->init != m_init) return;
    free_def((mixer_def *)(void *)(uintptr_t)cls);
}

int bk_mixer_param_index(const bk_unit_class *cls, int strip, bk_mixer_control control) {
    if (!cls || cls->init != m_init) return -1;
    const mixer_def *d = mdef(cls);
    if (strip < 0 || strip >= d->num_strips || (int)control < 0 || control >= BK_MIXER_NUM_CONTROLS)
        return -1;
    return d->control[strip * BK_MIXER_NUM_CONTROLS + control];
}

int bk_mixer_send_param_index(const bk_unit_class *cls, int from, int bus) {
    if (!cls || cls->init != m_init) return -1;
    const mixer_def *d = mdef(cls);
    for (int i = 0; i < d->num_sends; i++)
        if (d->sends[i].from == from && d->sends[i].bus == bus) return d->send_param[i];
    return -1;
}

const bk_unit_class *bk_mixer_source_class(const bk_unit_class *cls, int strip) {
    if (!cls || cls->init != m_init) return NULL;
    const mixer_def *d = mdef(cls);
    if (strip < 0 || strip >= d->num_strips || d->source_node[strip] < 0) return NULL;
    return bk_patch_node_class(d->patch, d->source_node[strip]);
}

void *bk_mixer_source(const bk_unit_class *cls, void *mixer, int strip) {
    if (!cls || cls->init != m_init || !mixer) return NULL;
    const mixer_def *d = mdef(cls);
    if (strip < 0 || strip >= d->num_strips || d->source_node[strip] < 0) return NULL;
    return bk_patch_node(d->patch, ((mixer_inst *)mixer)->patch, d->source_node[strip]);
}

static bk_channel *strip_channel(const bk_unit_class *cls, void *mixer, int strip) {
    if (!cls || cls->init != m_init || !mixer) return NULL;
    const mixer_def *d = mdef(cls);
    if (strip < 0 || strip >= d->num_strips) return NULL;
    return (bk_channel *)bk_patch_node(d->patch, ((mixer_inst *)mixer)->patch, d->channel_node[strip]);
}

const bk_unit_class *bk_mixer_insert_class(const bk_unit_class *cls, int insert) {
    if (!cls || cls->init != m_init) return NULL;
    const mixer_def *d = mdef(cls);
    if (insert < 0 || insert >= d->num_inserts) return NULL;
    return bk_patch_node_class(d->patch, d->insert_node[2 * insert]);
}

void *bk_mixer_insert_unit(const bk_unit_class *cls, void *mixer, int insert, int side) {
    if (!cls || cls->init != m_init || !mixer || side < 0 || side > 1) return NULL;
    const mixer_def *d = mdef(cls);
    if (insert < 0 || insert >= d->num_inserts) return NULL;
    int node = d->insert_node[2 * insert + side];
    if (node < 0) return NULL;
    return bk_patch_node(d->patch, ((mixer_inst *)mixer)->patch, node);
}

bk_status bk_mixer_meter_level(const bk_unit_class *cls, void *mixer, int strip, int pre,
                               bk_meter_stamp *stamp, bk_level_reading *out) {
    bk_channel *c = strip_channel(cls, mixer, strip);
    if (!c) return BK_ERR_ARGUMENT;
    bk_level_meter_read(bk_channel_level_meter(c, pre), stamp, out);
    return BK_OK;
}

bk_status bk_mixer_meter_stereo(const bk_unit_class *cls, void *mixer, int strip, int pre,
                                bk_meter_stamp *stamp, bk_stereo_reading *out) {
    bk_channel *c = strip_channel(cls, mixer, strip);
    if (!c) return BK_ERR_ARGUMENT;
    bk_level_meter_read_stereo(bk_channel_level_meter(c, pre), stamp, out);
    return BK_OK;
}

void bk_mixer_meter_reset(const bk_unit_class *cls, void *mixer, int strip) {
    if (!cls || cls->init != m_init) return;
    int n = mdef(cls)->num_strips;
    for (int s = 0; s < n; s++) {
        if (strip >= 0 && s != strip) continue;
        bk_channel *c = strip_channel(cls, mixer, s);
        if (!c) continue;
        bk_level_meter_request_reset(bk_channel_level_meter(c, 0));
        bk_level_meter_request_reset(bk_channel_level_meter(c, 1));
    }
}

/* ── Compiling to a patch ─────────────────────────────────────────── */

/* Where a signal goes into (stage) or comes out of (tap). */
typedef struct { int node[2]; int doubled; int in_w; } stage_t;
typedef struct { int nl, ol, nr, orr, w; } tap_t;

static int add_node(bk_patch_builder *pb, const bk_unit_class *cls, const char *name) {
    int n = bk_patch_add(pb, cls, name);
    if (n >= 0) bk_patch_route_notes(pb, n, 0);   /* notes go to sources directly */
    return n;
}

static void connect_into(bk_patch_builder *pb, const stage_t *st, tap_t t) {
    if (st->doubled) {
        bk_patch_connect(pb, t.nl, t.ol, st->node[0], 0);
        bk_patch_connect(pb, t.nr, t.orr, st->node[1], 0);
    } else {
        bk_patch_connect(pb, t.nl, t.ol, st->node[0], 0);
        if (st->in_w >= 2) bk_patch_connect(pb, t.nr, t.orr, st->node[0], 1);
    }
}

typedef struct {
    stage_t entry;        /* first stage: where a bus's members arrive */
    int has_entry_insert;
    int channel;          /* channel node */
    int source;           /* source node or -1 */
    int width;
    int in_port[2];       /* K_INPUT: patch input indices */
} c_strip;

const bk_unit_class *bk_mixer_build(bk_mixer_builder *b) {
    if (!ok(b)) return NULL;
    const int ns = b->num_strips;
    bk_patch_builder *pb = bk_patch_builder_new(b->id, b->name);
    c_strip *cs = (c_strip *)calloc((size_t)ns, sizeof(*cs));
    int *ins_node = (int *)malloc(2 * (size_t)(b->num_inserts + 1) * sizeof(int));
    mixer_def *d = (mixer_def *)calloc(1, sizeof(*d));
    if (!pb || !cs || !ins_node || !d) goto oom;
    bk_patch_describe(pb, "mixer", "A mix of channel strips, buses and sends (bk_mixer).");

    /* every strip: source or inputs, inserts, channel */
    for (int s = 0; s < ns; s++) {
        const m_strip *st = &b->strips[s];
        c_strip *c = &cs[s];
        tap_t cur = { 0 };
        c->source = -1;
        if (st->kind == K_SOURCE) {
            c->source = add_node(pb, st->src, st->name);
            c->width = st->src->num_outputs >= 2 ? 2 : 1;
            cur = (tap_t){ c->source, 0, c->source, c->width == 2 ? 1 : 0, c->width };
        } else if (st->kind == K_INPUT) {
            if (st->channels == 1) {
                c->in_port[0] = c->in_port[1] = bk_patch_add_input(pb, st->name, st->name);
            } else {
                char *l = fmt("%s_left", st->name), *r = fmt("%s_right", st->name);
                char *ln = fmt("%s L", st->name), *rn = fmt("%s R", st->name);
                if (l && r && ln && rn) {
                    c->in_port[0] = bk_patch_add_input(pb, l, ln);
                    c->in_port[1] = bk_patch_add_input(pb, r, rn);
                }
                free(l); free(r); free(ln); free(rn);
            }
            c->width = st->channels;
            cur = (tap_t){ BK_PATCH_IO, c->in_port[0], BK_PATCH_IO, c->in_port[1], c->width };
        } else {
            c->width = 2;   /* buses: members arrive at the entry stage */
        }
        int first = 1;
        for (int i = 0; i < b->num_inserts; i++) {
            const m_insert *in = &b->inserts[i];
            if (in->strip != s) continue;
            const int main_in = bk_unit_main_inputs(in->cls);
            stage_t sg = { { -1, -1 }, 0, main_in };
            int out_w;
            if (c->width == 2 && main_in == 1) {
                if (in->cls->num_outputs != 1) {
                    fail(b, "a mono-in, stereo-out insert cannot go on a stereo path", in->name);
                    goto failed;
                }
                char *n2 = fmt("%s.%s.right", st->name, in->name);
                char *n1 = fmt("%s.%s.left", st->name, in->name);
                if (!n1 || !n2) { free(n1); free(n2); goto oom; }
                sg.node[0] = add_node(pb, in->cls, n1);
                sg.node[1] = add_node(pb, in->cls, n2);
                free(n1); free(n2);
                sg.doubled = 1;
                out_w = 2;
            } else {
                char *n1 = fmt("%s.%s", st->name, in->name);
                if (!n1) goto oom;
                sg.node[0] = add_node(pb, in->cls, n1);
                free(n1);
                out_w = in->cls->num_outputs >= 2 ? 2 : 1;
            }
            ins_node[2 * i] = sg.node[0];
            ins_node[2 * i + 1] = sg.node[1];
            if (first && (st->kind == K_MASTER || st->kind == K_BUS)) {
                c->entry = sg;
                c->has_entry_insert = 1;
            } else {
                connect_into(pb, &sg, cur);
            }
            first = 0;
            cur = sg.doubled ? (tap_t){ sg.node[0], 0, sg.node[1], 0, 2 }
                             : (tap_t){ sg.node[0], 0, sg.node[0], out_w == 2 ? 1 : 0, out_w };
            c->width = out_w;
        }
        c->channel = add_node(pb, &bk_channel_class, st->name);
        bk_patch_set(pb, c->channel, BK_CHANNEL_SOURCE, c->width == 2 ? BK_CHANNEL_STEREO : BK_CHANNEL_MONO);
        for (int k = 0; k < BK_MIXER_NUM_CONTROLS - 1; k++)
            bk_patch_set(pb, c->channel, k_control_param[k], st->ctrl[k]);
        stage_t chs = { { c->channel, -1 }, 0, c->width };
        if (first && (st->kind == K_MASTER || st->kind == K_BUS)) c->entry = chs;
        else connect_into(pb, &chs, cur);
    }

    /* routing: post-fader to the parent, the master to the outputs */
    int out_l = bk_patch_add_output(pb, "out_left", "Out L");
    int out_r = bk_patch_add_output(pb, "out_right", "Out R");
    for (int s = 0; s < ns; s++) {
        tap_t post = { cs[s].channel, 0, cs[s].channel, 1, 2 };
        if (s == BK_MIXER_MASTER) {
            bk_patch_connect(pb, cs[s].channel, 0, BK_PATCH_IO, out_l);
            bk_patch_connect(pb, cs[s].channel, 1, BK_PATCH_IO, out_r);
        } else {
            connect_into(pb, &cs[b->strips[s].parent].entry, post);
        }
    }
    int *send_node = (int *)malloc((size_t)(b->num_sends + 1) * sizeof(int));
    if (!send_node) goto oom;
    for (int i = 0; i < b->num_sends; i++) {
        const m_send *sd = &b->sends[i];
        char *n = fmt("%s.send.%s", b->strips[sd->from].name, b->strips[sd->bus].name);
        if (!n) { free(send_node); goto oom; }
        int sn = add_node(pb, &bk_channel_class, n);
        free(n);
        send_node[i] = sn;
        bk_patch_set(pb, sn, BK_CHANNEL_LEVEL, sd->db);
        bk_patch_set(pb, sn, BK_CHANNEL_METER, BK_CHANNEL_METER_OFF);
        int ch = cs[sd->from].channel, o = sd->pre ? 2 : 0;
        stage_t sst = { { sn, -1 }, 0, 2 };
        connect_into(pb, &sst, (tap_t){ ch, o, ch, o + 1, 2 });
        connect_into(pb, &cs[sd->bus].entry, (tap_t){ sn, 0, sn, 1, 2 });
    }
    /* sidechains: the key strip's channel into the insert's key inputs */
    for (int i = 0; i < b->num_keys; i++) {
        const m_key *k = &b->keys[i];
        const bk_unit_class *ic = b->inserts[k->insert].cls;
        const int main_in = bk_unit_main_inputs(ic), nkey = ic->num_inputs - main_in;
        const int ch = cs[k->from].channel, o = k->pre ? 2 : 0;
        const int n0 = ins_node[2 * k->insert], n1 = ins_node[2 * k->insert + 1];
        if (n1 >= 0) {                     /* a mono insert doubled: one side each */
            bk_patch_connect(pb, ch, o, n0, main_in);
            bk_patch_connect(pb, ch, o + 1, n1, main_in);
        } else if (nkey >= 2) {
            bk_patch_connect(pb, ch, o, n0, main_in);
            bk_patch_connect(pb, ch, o + 1, n0, main_in + 1);
        } else {                           /* one key input: left + right */
            bk_patch_connect(pb, ch, o, n0, main_in);
            bk_patch_connect(pb, ch, o + 1, n0, main_in);
        }
        for (int p = 0; p < ic->num_params; p++)
            if (strcmp(ic->params[p].id, "sidechain") == 0) {
                bk_patch_set(pb, n0, p, ic->params[p].max);
                if (n1 >= 0) bk_patch_set(pb, n1, p, ic->params[p].max);
            }
    }
    for (int i = 0; i < b->num_sets; i++) {
        const m_set *st = &b->sets[i];
        if (st->is_source) {
            bk_patch_set(pb, cs[st->handle].source, st->param, st->value);
        } else {
            bk_patch_set(pb, ins_node[2 * st->handle], st->param, st->value);
            if (ins_node[2 * st->handle + 1] >= 0)
                bk_patch_set(pb, ins_node[2 * st->handle + 1], st->param, st->value);
        }
    }

    /* params: the mixer's list, and the patch params behind it */
    int max_params = ns * (BK_MIXER_NUM_CONTROLS + 1) + b->num_sends + b->num_exposes + 5;
    d->to_patch = (int *)malloc((size_t)max_params * sizeof(int));
    d->solo_strip = (int *)malloc((size_t)max_params * sizeof(int));
    d->strings = (char **)calloc((size_t)(2 * max_params + 2), sizeof(char *));
    d->control = (int *)malloc((size_t)ns * BK_MIXER_NUM_CONTROLS * sizeof(int));
    d->solo_mute = (int *)malloc((size_t)ns * sizeof(int));
    d->send_param = (int *)malloc((size_t)(b->num_sends + 1) * sizeof(int));
    float *solo_def = (float *)calloc((size_t)max_params, sizeof(float));
    if (!d->to_patch || !d->solo_strip || !d->strings || !d->control || !d->solo_mute ||
        !d->send_param || !solo_def) { free(send_node); free(solo_def); goto oom; }
    int np = 0, npatch = 0;
#define KEEP(s) (d->strings[d->num_strings++] = (s))
    for (int s = 0; s < ns; s++) {
        const m_strip *st = &b->strips[s];
        for (int k = 0; k < BK_MIXER_NUM_CONTROLS; k++) {
            int *slot = &d->control[s * BK_MIXER_NUM_CONTROLS + k];
            *slot = -1;
            if (k == BK_MIXER_SOLO) {
                if (s == BK_MIXER_MASTER) continue;
                d->to_patch[np] = -1;
                d->solo_strip[np] = s;
                solo_def[np] = st->ctrl[k];
                *slot = np++;
                continue;
            }
            char *id = fmt("%s.%s", st->name, k_control_ids[k]);
            char *nm = fmt("%s %s", st->name, k_control_names[k]);
            if (!id || !nm) { free(id); free(nm); free(send_node); free(solo_def); goto oom; }
            bk_patch_expose(pb, id, nm, cs[s].channel, k_control_param[k]);
            free(id); free(nm);
            d->to_patch[np] = npatch++;
            d->solo_strip[np] = -1;
            *slot = np++;
        }
        d->solo_mute[s] = -1;
        if (st->kind == K_SOURCE || st->kind == K_INPUT) {
            char *id = fmt("%s.solo_mute", st->name);
            if (!id) { free(send_node); free(solo_def); goto oom; }
            bk_patch_expose(pb, id, id, cs[s].channel, BK_CHANNEL_SOLO_MUTE);
            free(id);
            d->solo_mute[s] = npatch++;
        }
    }
    for (int i = 0; i < b->num_sends; i++) {
        const m_send *sd = &b->sends[i];
        char *id = fmt("%s.send.%s", b->strips[sd->from].name, b->strips[sd->bus].name);
        char *nm = fmt("%s Send %s", b->strips[sd->from].name, b->strips[sd->bus].name);
        if (!id || !nm) { free(id); free(nm); free(send_node); free(solo_def); goto oom; }
        bk_patch_expose(pb, id, nm, send_node[i], BK_CHANNEL_LEVEL);
        free(id); free(nm);
        d->to_patch[np] = npatch++;
        d->solo_strip[np] = -1;
        d->send_param[i] = np++;
    }
    free(send_node);
    for (int i = 0; i < b->num_exposes; i++) {
        const m_expose *e = &b->exposes[i];
        const bk_unit_class *c = target_class(b, e->is_source, e->handle);
        const bk_param_info *pi = &c->params[e->param];
        char *id, *nm;
        int node, node2 = -1;
        if (e->is_source) {
            const char *sn = b->strips[e->handle].name;
            id = fmt("%s.source.%s", sn, pi->id);
            nm = fmt("%s %s", sn, pi->name);
            node = cs[e->handle].source;
        } else {
            const m_insert *in = &b->inserts[e->handle];
            const char *sn = b->strips[in->strip].name;
            id = fmt("%s.%s.%s", sn, in->name, pi->id);
            nm = fmt("%s %s %s", sn, in->name, pi->name);
            node = ins_node[2 * e->handle];
            node2 = ins_node[2 * e->handle + 1];
        }
        if (!id || !nm) { free(id); free(nm); free(solo_def); goto oom; }
        int ex = bk_patch_expose(pb, id, nm, node, e->param);
        if (ex >= 0 && node2 >= 0) bk_patch_expose_also(pb, ex, node2, e->param, 0.0f, 1.0f);
        free(id); free(nm);
        d->to_patch[np] = npatch++;
        d->solo_strip[np] = -1;
        np++;
    }

    /* metering settings: one param each, shared by every strip */
    static const int k_meter_params[5] = { BK_CHANNEL_METER, BK_CHANNEL_METER_FALL,
        BK_CHANNEL_METER_HOLD, BK_CHANNEL_METER_WINDOW, BK_CHANNEL_METER_CLIP };
    static const char *const k_meter_ids[5] = { "meter.mode", "meter.fall", "meter.hold",
        "meter.window", "meter.clip" };
    static const char *const k_meter_names[5] = { "Metering", "Meter Fall", "Meter Hold",
        "Meter RMS Window", "Meter Clip Level" };
    for (int k = 0; k < 5; k++) {
        int ex = bk_patch_expose(pb, k_meter_ids[k], k_meter_names[k], cs[0].channel, k_meter_params[k]);
        for (int s = 1; s < ns && ex >= 0; s++)
            bk_patch_expose_also(pb, ex, cs[s].channel, k_meter_params[k], 0.0f, 1.0f);
        d->to_patch[np] = npatch++;
        d->solo_strip[np] = -1;
        np++;
    }

    const bk_unit_class *patch = bk_patch_build(pb);
    if (!patch) {
        fail(b, "patch", bk_patch_error(pb));
        free(solo_def);
        goto failed;
    }
    pb = NULL;   /* consumed */
    d->patch = patch;

    d->params = (bk_param_info *)calloc((size_t)(np ? np : 1), sizeof(bk_param_info));
    d->parent = (int *)malloc((size_t)ns * sizeof(int));
    d->kind = (int *)malloc((size_t)ns * sizeof(int));
    d->source_node = (int *)malloc((size_t)ns * sizeof(int));
    d->channel_node = (int *)malloc((size_t)ns * sizeof(int));
    d->insert_node = (int *)malloc(2 * (size_t)(b->num_inserts + 1) * sizeof(int));
    d->sends = (m_send *)malloc((size_t)(b->num_sends + 1) * sizeof(m_send));
    d->id = dup_str(b->id);
    d->name = dup_str(b->name);
    if (!d->params || !d->parent || !d->kind || !d->source_node || !d->channel_node || !d->insert_node || !d->sends || !d->id || !d->name) {
        free(solo_def);
        goto oom;
    }
    for (int i = 0; i < np; i++) {
        if (d->to_patch[i] >= 0) {
            d->params[i] = patch->params[d->to_patch[i]];
            continue;
        }
        const char *sn = b->strips[d->solo_strip[i]].name;
        char *id = fmt("%s.solo", sn), *nm = fmt("%s Solo", sn);
        if (!id || !nm) { free(id); free(nm); free(solo_def); goto oom; }
        KEEP(id);
        KEEP(nm);
        d->params[i] = (bk_param_info){ id, nm, "",
            "Solo: while any strip is soloed, only soloed channels and the channels "
            "inside soloed buses are heard (buses and effect returns keep playing).",
            BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, solo_def[i], 0, NULL };
    }
    free(solo_def);
    for (int s = 0; s < ns; s++) {
        d->parent[s] = b->strips[s].parent;
        d->kind[s] = b->strips[s].kind;
        d->source_node[s] = cs[s].source;
        d->channel_node[s] = cs[s].channel;
    }
    memcpy(d->sends, b->sends, (size_t)b->num_sends * sizeof(m_send));
    memcpy(d->insert_node, ins_node, 2 * (size_t)b->num_inserts * sizeof(int));
    d->num_inserts = b->num_inserts;
    d->num_sends = b->num_sends;
    d->num_strips = ns;

    d->cls.id = d->id;
    d->cls.name = d->name;
    d->cls.category = "mixer";
    d->cls.description = "A mix: channel strips, sub-mix buses, send buses and a master (bk_mixer).";
    d->cls.references = NULL;
    d->cls.num_inputs = patch->num_inputs;
    d->cls.num_outputs = patch->num_outputs;
    d->cls.inputs = patch->inputs;
    d->cls.outputs = patch->outputs;
    d->cls.num_params = np;
    d->cls.params = d->params;
    d->cls.state_size = sizeof(mixer_inst);
    d->cls.flags = patch->flags & BK_UNIT_SELF_NOISE;
    d->cls.memory_size = m_memory_size;
    d->cls.init = m_init;
    d->cls.reset = m_reset;
    d->cls.set_param = m_set_param;
    d->cls.get_param = m_get;
    d->cls.process = m_process;
    d->cls.active = m_active;
    d->cls.seed = m_seed;
    d->cls.event = m_event;
    d->cls.transport = patch->transport ? m_transport : NULL;

    free(cs);
    free(ins_node);
    bk_mixer_builder_free(b);
    return &d->cls;

oom:
    fail(b, "out of memory", NULL);
failed:
    bk_patch_builder_free(pb);
    free(cs);
    free(ins_node);
    free_def(d);
    return NULL;
}
