/*
 * bk_patch: build a unit class from a graph of units.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Building compiles the builder's lists into a `patch_def`, whose first
 * member is the bk_unit_class handed out, so every class hook can recover
 * the definition from its `cls` / instance. Running is sample-by-sample:
 *
 *   vals[]   one float per patch input and per node output, holding the
 *            most recent value. A node reads its sources from here; a
 *            source that has not yet run this sample still holds last
 *            sample's value, which is exactly the one-sample delay a
 *            feedback loop needs. No special casing.
 *
 * Instance layout: the unit struct is a small header (patch_inst); every
 * array and every node's state and memory live in the external memory
 * block, so an instance never allocates.
 */
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "bekkr/patch.h"

/* ── Builder ──────────────────────────────────────────────────────── */

typedef struct {
    const bk_unit_class *cls;
    char  *name;
    float *base;        /* num_params base values */
    int    notes;       /* receives note_on/note_off */
    int    has_zone;
    bk_note_zone zone;
} b_node;

typedef struct { int src, src_out, dst, dst_in; } b_wire;
typedef struct { int src, src_out, dst, param; float depth; } b_mod;
typedef struct { char *id, *name; int node, param; } b_expose;
typedef struct { int exposed, node, param; float from, to; } b_map;
typedef struct { bk_port_info info; } b_port;

struct bk_patch_builder {
    char *id, *name, *category, *description, *references;
    b_node   *nodes;   int num_nodes, cap_nodes;
    b_wire   *wires;   int num_wires, cap_wires;
    b_mod    *mods;    int num_mods, cap_mods;
    b_expose *exposed; int num_exposed, cap_exposed;
    b_map    *maps;    int num_maps, cap_maps;
    b_port   *ports[2]; int num_ports[2], cap_ports[2];   /* [0] inputs, [1] outputs */
    char error[160];
};

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static int fail(bk_patch_builder *b, const char *msg, int arg) {
    if (b && !b->error[0]) {
        if (arg >= 0) {
            /* small formatter: avoids pulling in stdio */
            char num[16]; int k = 0; char tmp[16]; int v = arg;
            do { tmp[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 15);
            for (int i = 0; i < k; i++) num[i] = tmp[k - 1 - i];
            num[k] = 0;
            size_t ml = strlen(msg), nl = strlen(num);
            if (ml + nl + 2 > sizeof(b->error)) ml = sizeof(b->error) - nl - 2;
            memcpy(b->error, msg, ml);
            b->error[ml] = ' ';
            memcpy(b->error + ml + 1, num, nl + 1);
        } else {
            size_t ml = strlen(msg);
            if (ml >= sizeof(b->error)) ml = sizeof(b->error) - 1;
            memcpy(b->error, msg, ml);
            b->error[ml] = 0;
        }
    }
    return -1;
}

/* Grow `*arr` (elements of `size` bytes) to hold one more. */
static int grow(void **arr, int *cap, int count, size_t size) {
    if (count < *cap) return 1;
    int nc = *cap ? *cap * 2 : 8;
    void *na = realloc(*arr, (size_t)nc * size);
    if (!na) return 0;
    *arr = na;
    *cap = nc;
    return 1;
}

#define GROW(b, arr, num, cap) grow((void **)&(b)->arr, &(b)->cap, (b)->num, sizeof(*(b)->arr))

bk_patch_builder *bk_patch_builder_new(const char *id, const char *name) {
    if (!id || !id[0]) return NULL;
    bk_patch_builder *b = (bk_patch_builder *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->id = dup_str(id);
    b->name = dup_str(name ? name : id);
    if (!b->id || !b->name) { bk_patch_builder_free(b); return NULL; }
    return b;
}

void bk_patch_builder_free(bk_patch_builder *b) {
    if (!b) return;
    for (int i = 0; i < b->num_nodes; i++) { free(b->nodes[i].name); free(b->nodes[i].base); }
    for (int i = 0; i < b->num_exposed; i++) { free(b->exposed[i].id); free(b->exposed[i].name); }
    for (int d = 0; d < 2; d++) {
        for (int i = 0; i < b->num_ports[d]; i++) {
            free((char *)b->ports[d][i].info.id);
            free((char *)b->ports[d][i].info.name);
            free((char *)b->ports[d][i].info.unit);
            free((char *)b->ports[d][i].info.description);
        }
        free(b->ports[d]);
    }
    free(b->nodes); free(b->wires); free(b->mods); free(b->exposed); free(b->maps);
    free(b->id); free(b->name); free(b->category); free(b->description); free(b->references);
    free(b);
}

const char *bk_patch_error(const bk_patch_builder *b) {
    return b ? b->error : "no builder";
}

void bk_patch_describe(bk_patch_builder *b, const char *category, const char *description) {
    if (!b) return;
    if (category) { free(b->category); b->category = dup_str(category); }
    if (description) { free(b->description); b->description = dup_str(description); }
}

void bk_patch_set_references(bk_patch_builder *b, const char *references) {
    if (!b || !references) return;
    free(b->references);
    b->references = dup_str(references);
}

int bk_patch_add(bk_patch_builder *b, const bk_unit_class *cls, const char *name) {
    if (!b || b->error[0]) return -1;
    if (!cls || !cls->init || !cls->process || !cls->set_param)
        return fail(b, "bk_patch_add: invalid class for node", b->num_nodes);
    if (!GROW(b, nodes, num_nodes, cap_nodes)) return fail(b, "out of memory", -1);
    b_node *n = &b->nodes[b->num_nodes];
    memset(n, 0, sizeof(*n));
    n->cls = cls;
    n->name = dup_str(name ? name : cls->id);
    n->base = (float *)calloc((size_t)(cls->num_params ? cls->num_params : 1), sizeof(float));
    if (!n->name || !n->base) { free(n->name); free(n->base); return fail(b, "out of memory", -1); }
    for (int i = 0; i < cls->num_params; i++) n->base[i] = cls->params[i].def;
    n->notes = (cls->note_on || cls->note_off) ? 1 : 0;
    return b->num_nodes++;
}

static int valid_node(const bk_patch_builder *b, int node) {
    return node >= 0 && node < b->num_nodes;
}

bk_status bk_patch_set(bk_patch_builder *b, int node, int param, float value) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (!valid_node(b, node)) { fail(b, "bk_patch_set: no node", node); return BK_ERR_ARGUMENT; }
    const bk_unit_class *c = b->nodes[node].cls;
    if (param < 0 || param >= c->num_params) {
        fail(b, "bk_patch_set: no such param on node", node);
        return BK_ERR_ARGUMENT;
    }
    b->nodes[node].base[param] = bk_param_sanitize(&c->params[param], value);
    return BK_OK;
}

int bk_patch_add_port(bk_patch_builder *b, int is_output, const bk_port_info *info) {
    if (!b || b->error[0]) return -1;
    int d = is_output ? 1 : 0;
    if (!info || !info->id || !info->id[0] || !(info->max > info->min))
        return fail(b, "bk_patch_add_port: incomplete port description", -1);
    if (b->num_ports[d] >= 8) return fail(b, "bk_patch_add_port: too many ports", -1);
    if (!grow((void **)&b->ports[d], &b->cap_ports[d], b->num_ports[d], sizeof(b_port)))
        return fail(b, "out of memory", -1);
    b_port *p = &b->ports[d][b->num_ports[d]];
    p->info = *info;
    p->info.id = dup_str(info->id);
    p->info.name = dup_str(info->name ? info->name : info->id);
    p->info.unit = dup_str(info->unit ? info->unit : "");
    p->info.description = dup_str(info->description ? info->description : "");
    if (!p->info.id || !p->info.name || !p->info.unit || !p->info.description) {
        free((char *)p->info.id); free((char *)p->info.name);
        free((char *)p->info.unit); free((char *)p->info.description);
        return fail(b, "out of memory", -1);
    }
    return b->num_ports[d]++;
}

int bk_patch_add_input(bk_patch_builder *b, const char *id, const char *name) {
    bk_port_info p = { id, name, "", "Audio input.", BK_PORT_AUDIO, -1.0f, 1.0f };
    return bk_patch_add_port(b, 0, &p);
}

int bk_patch_add_output(bk_patch_builder *b, const char *id, const char *name) {
    bk_port_info p = { id, name, "", "Audio output.", BK_PORT_AUDIO, -1.0f, 1.0f };
    return bk_patch_add_port(b, 1, &p);
}

/* A source is a node output or a patch input; returns 1 if it exists. */
static int valid_source(const bk_patch_builder *b, int node, int out) {
    if (node == BK_PATCH_IO) return out >= 0 && out < b->num_ports[0];
    return valid_node(b, node) && out >= 0 && out < b->nodes[node].cls->num_outputs;
}

bk_status bk_patch_connect(bk_patch_builder *b, int src_node, int src_out,
                           int dst_node, int dst_in) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (!valid_source(b, src_node, src_out)) {
        fail(b, "bk_patch_connect: no such source on node", src_node);
        return BK_ERR_ARGUMENT;
    }
    int ok = (dst_node == BK_PATCH_IO) ? (dst_in >= 0 && dst_in < b->num_ports[1])
           : (valid_node(b, dst_node) && dst_in >= 0 && dst_in < b->nodes[dst_node].cls->num_inputs);
    if (!ok) { fail(b, "bk_patch_connect: no such input on node", dst_node); return BK_ERR_ARGUMENT; }
    if (!GROW(b, wires, num_wires, cap_wires)) { fail(b, "out of memory", -1); return BK_ERR_ARGUMENT; }
    b_wire w = { src_node, src_out, dst_node, dst_in };
    b->wires[b->num_wires++] = w;
    return BK_OK;
}

bk_status bk_patch_modulate(bk_patch_builder *b, int src_node, int src_out,
                            int dst_node, int dst_param, float depth) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (!valid_source(b, src_node, src_out)) {
        fail(b, "bk_patch_modulate: no such source on node", src_node);
        return BK_ERR_ARGUMENT;
    }
    if (!valid_node(b, dst_node) || dst_param < 0 || dst_param >= b->nodes[dst_node].cls->num_params) {
        fail(b, "bk_patch_modulate: no such param on node", dst_node);
        return BK_ERR_ARGUMENT;
    }
    if (!(depth == depth)) { fail(b, "bk_patch_modulate: depth is NaN", -1); return BK_ERR_ARGUMENT; }
    if (!GROW(b, mods, num_mods, cap_mods)) { fail(b, "out of memory", -1); return BK_ERR_ARGUMENT; }
    b_mod m = { src_node, src_out, dst_node, dst_param, depth };
    b->mods[b->num_mods++] = m;
    return BK_OK;
}

static int param_taken(const bk_patch_builder *b, int node, int param) {
    for (int i = 0; i < b->num_exposed; i++)
        if (b->exposed[i].node == node && b->exposed[i].param == param) return 1;
    for (int i = 0; i < b->num_maps; i++)
        if (b->maps[i].node == node && b->maps[i].param == param) return 1;
    return 0;
}

int bk_patch_expose(bk_patch_builder *b, const char *id, const char *name, int node, int param) {
    if (!b || b->error[0]) return -1;
    if (!id || !id[0]) return fail(b, "bk_patch_expose: missing id", -1);
    if (!valid_node(b, node) || param < 0 || param >= b->nodes[node].cls->num_params)
        return fail(b, "bk_patch_expose: no such param on node", node);
    for (int i = 0; i < b->num_exposed; i++) {
        if (strcmp(b->exposed[i].id, id) == 0)
            return fail(b, "bk_patch_expose: duplicate param id", -1);
    }
    if (param_taken(b, node, param))
        return fail(b, "bk_patch_expose: param already exposed on node", node);
    if (!GROW(b, exposed, num_exposed, cap_exposed)) return fail(b, "out of memory", -1);
    b_expose *e = &b->exposed[b->num_exposed];
    e->id = dup_str(id);
    e->name = dup_str(name ? name : id);
    e->node = node;
    e->param = param;
    if (!e->id || !e->name) { free(e->id); free(e->name); return fail(b, "out of memory", -1); }
    return b->num_exposed++;
}

bk_status bk_patch_expose_also(bk_patch_builder *b, int exposed, int node, int param,
                               float from, float to) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (exposed < 0 || exposed >= b->num_exposed) {
        fail(b, "bk_patch_expose_also: no such exposed param", exposed);
        return BK_ERR_ARGUMENT;
    }
    if (!valid_node(b, node) || param < 0 || param >= b->nodes[node].cls->num_params) {
        fail(b, "bk_patch_expose_also: no such param on node", node);
        return BK_ERR_ARGUMENT;
    }
    if (param_taken(b, node, param)) {
        fail(b, "bk_patch_expose_also: param already exposed on node", node);
        return BK_ERR_ARGUMENT;
    }
    if (!(from == from) || !(to == to)) { fail(b, "bk_patch_expose_also: NaN mapping", -1); return BK_ERR_ARGUMENT; }
    if (!GROW(b, maps, num_maps, cap_maps)) { fail(b, "out of memory", -1); return BK_ERR_ARGUMENT; }
    b_map m = { exposed, node, param, from, to };
    b->maps[b->num_maps++] = m;
    return BK_OK;
}

bk_status bk_patch_route_notes(bk_patch_builder *b, int node, int enabled) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (!valid_node(b, node)) { fail(b, "bk_patch_route_notes: no node", node); return BK_ERR_ARGUMENT; }
    const bk_unit_class *c = b->nodes[node].cls;
    b->nodes[node].notes = enabled && (c->note_on || c->note_off);
    return BK_OK;
}

bk_status bk_patch_note_zone(bk_patch_builder *b, int node, const bk_note_zone *z) {
    if (!b || b->error[0]) return BK_ERR_ARGUMENT;
    if (!valid_node(b, node)) { fail(b, "bk_patch_note_zone: no node", node); return BK_ERR_ARGUMENT; }
    const bk_unit_class *c = b->nodes[node].cls;
    if (!c->note_on) { fail(b, "bk_patch_note_zone: node takes no notes", node); return BK_ERR_ARGUMENT; }
    if (!z || !(z->key_lo <= z->key_hi) || !(z->vel_lo <= z->vel_hi) || !(z->key_fade >= 0.0f) ||
        !(z->vel_fade >= 0.0f) || !(z->delay >= 0.0f && z->delay <= 10.0f) ||
        !(z->transpose == z->transpose) || !(z->detune == z->detune)) {
        fail(b, "bk_patch_note_zone: invalid zone for node", node);
        return BK_ERR_ARGUMENT;
    }
    b->nodes[node].has_zone = 1;
    b->nodes[node].zone = *z;
    b->nodes[node].notes = 1;
    return BK_OK;
}

/* ── Compiled definition ──────────────────────────────────────────── */

typedef struct {
    int   val;          /* index into vals[] */
    float scale, offset; /* source value → modulation units (-1..1 or 0..1) */
    float depth;
} c_mod_src;

typedef struct {
    int node, param;
    int base;           /* index into base[] */
    int pushed;         /* index into pushed[] */
    int first, count;   /* range in mod_srcs */
} c_mod_target;

typedef struct { int src_val, dst; } c_wire;   /* dst: index into scratch (node in) or patch output */

typedef struct {
    const bk_unit_class *cls;
    int notes;
    int out_val;        /* first output's index in vals[] */
    int in_scratch;     /* first input's index in scratch[] */
    int base;           /* first param's index in base[] */
    int wire_first, wire_count;   /* incoming wires (c_wire.dst = input index) */
    int mod_first, mod_count;     /* range in targets */
    uint32_t seed;      /* default seed for nodes with a seed hook */
    int has_zone;
    bk_note_zone zone;
    float pitch_ratio;  /* transpose and detune as a frequency ratio */
    int polyphonic;     /* zone fades scale velocity instead of output */
    int skippable;      /* note-driven source: skip while idle */
    unsigned audio_mask;  /* outputs a zone fade applies to */
} c_node;

#define PENDING 8   /* delayed notes waiting per node */
typedef struct { float f, v; int32_t left; } pending_t;

typedef struct patch_def {
    bk_unit_class cls;  /* must be first */
    char *id, *name, *category, *description, *references;
    bk_param_info *params;
    char **param_strings;  /* exposed ids/names, owned */
    bk_port_info *ports[2];
    int num_ports[2];
    int num_nodes;
    c_node *nodes;
    int *order;
    c_wire *wires;          /* node wires grouped by node */
    c_wire *out_wires; int num_out_wires;
    c_mod_target *targets; int num_targets;
    c_mod_src *mod_srcs;
    int *exposed_base;      /* per exposed param: index into base[] */
    int *exposed_target;    /* per exposed param: target index or -1 */
    int *exposed_node, *exposed_param;
    struct c_map { int exposed, node, param, base, target; float from, to; } *maps;
    int num_maps;
    int num_vals, num_scratch, num_base;
    float *node_base;       /* build-time base value of every node param */
} patch_def;

typedef struct {
    const patch_def *d;
    float  *vals, *scratch, *base, *pushed;
    float **in_ptrs, **out_ptrs;
    void  **states;
    float  *zone_gain;          /* per node: fade of its current note */
    int32_t *delay;             /* per node: start delay in samples */
    int    *npend;              /* per node: delayed notes waiting */
    unsigned char *skipped;     /* per node: idle, outputs zeroed */
    pending_t *pend;            /* per node: PENDING slots */
    bk_held_notes held;         /* notes received and not yet released */
} patch_inst;

#define ALIGN16(x) (((x) + 15u) & ~(size_t)15u)

/* Memory layout for one instance at `sr`. Fills offsets when `off` is
 * given; returns the total size. */
typedef struct {
    size_t vals, scratch, base, pushed, in_ptrs, out_ptrs, states;
    size_t zgain, delay, npend, skipped, pend;
    size_t *node_state, *node_mem, *node_mem_size;
} layout_t;

static size_t layout(const patch_def *d, float sr, layout_t *off) {
    size_t at = 0;
    size_t v = at;  at = ALIGN16(at + (size_t)d->num_vals * sizeof(float));
    size_t s = at;  at = ALIGN16(at + (size_t)d->num_scratch * sizeof(float));
    size_t b = at;  at = ALIGN16(at + (size_t)d->num_base * sizeof(float));
    size_t p = at;  at = ALIGN16(at + (size_t)d->num_targets * sizeof(float));
    size_t ip = at; at = ALIGN16(at + (size_t)d->num_scratch * sizeof(float *));
    size_t op = at; at = ALIGN16(at + (size_t)d->num_vals * sizeof(float *));
    size_t st = at; at = ALIGN16(at + (size_t)d->num_nodes * sizeof(void *));
    size_t zg = at; at = ALIGN16(at + (size_t)d->num_nodes * sizeof(float));
    size_t dl = at; at = ALIGN16(at + (size_t)d->num_nodes * sizeof(int32_t));
    size_t np = at; at = ALIGN16(at + (size_t)d->num_nodes * sizeof(int));
    size_t sk = at; at = ALIGN16(at + (size_t)d->num_nodes);
    size_t pd = at; at = ALIGN16(at + (size_t)d->num_nodes * PENDING * sizeof(pending_t));
    if (off) {
        off->vals = v; off->scratch = s; off->base = b; off->pushed = p;
        off->in_ptrs = ip; off->out_ptrs = op; off->states = st;
        off->zgain = zg; off->delay = dl; off->npend = np; off->skipped = sk; off->pend = pd;
    }
    for (int k = 0; k < d->num_nodes; k++) {
        const bk_unit_class *c = d->nodes[k].cls;
        if (off) off->node_state[k] = at;
        at = ALIGN16(at + c->state_size);
        size_t m = c->memory_size ? c->memory_size(c, sr) : 0;
        if (off) { off->node_mem[k] = at; off->node_mem_size[k] = m; }
        at = ALIGN16(at + m);
    }
    return at;
}

static const patch_def *def_of(const bk_unit_class *cls) { return (const patch_def *)cls; }

/* ── Class hooks ──────────────────────────────────────────────────── */

static size_t p_memory_size(const bk_unit_class *cls, float sr) {
    if (!cls || !(sr > 0.0f)) return 0;
    return layout(def_of(cls), sr, NULL);
}

static void p_reset(void *u);

static void push_base(patch_inst *p) {
    const patch_def *d = p->d;
    for (int k = 0; k < d->num_nodes; k++) {
        const c_node *n = &d->nodes[k];
        for (int i = 0; i < n->cls->num_params; i++)
            n->cls->set_param(p->states[k], i, p->base[n->base + i]);
    }
    for (int t = 0; t < d->num_targets; t++)
        p->pushed[t] = p->base[d->targets[t].base];
}

static bk_status p_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    if (!cls || !u || !(sr > 0.0f)) return BK_ERR_ARGUMENT;
    const patch_def *d = def_of(cls);
    size_t need = layout(d, sr, NULL);
    if (!mem) return BK_ERR_ARGUMENT;
    if (size < need) return BK_ERR_MEMORY_SIZE;

    size_t nn = (size_t)(d->num_nodes ? d->num_nodes : 1);
    size_t stack_off[3 * 64];
    size_t *heap = NULL, *offs = stack_off;
    if (nn > 64) {   /* only very large patches; init is not real-time */
        heap = (size_t *)malloc(3 * nn * sizeof(size_t));
        if (!heap) return BK_ERR_ARGUMENT;
        offs = heap;
    }
    layout_t lo;
    lo.node_state = offs; lo.node_mem = offs + nn; lo.node_mem_size = offs + 2 * nn;
    layout(d, sr, &lo);

    unsigned char *m = (unsigned char *)mem;
    patch_inst *p = (patch_inst *)u;
    p->d = d;
    p->vals = (float *)(m + lo.vals);
    p->scratch = (float *)(m + lo.scratch);
    p->base = (float *)(m + lo.base);
    p->pushed = (float *)(m + lo.pushed);
    p->in_ptrs = (float **)(m + lo.in_ptrs);
    p->out_ptrs = (float **)(m + lo.out_ptrs);
    p->states = (void **)(m + lo.states);
    p->zone_gain = (float *)(m + lo.zgain);
    p->delay = (int32_t *)(m + lo.delay);
    p->npend = (int *)(m + lo.npend);
    p->skipped = m + lo.skipped;
    p->pend = (pending_t *)(m + lo.pend);
    for (int k = 0; k < d->num_nodes; k++)
        p->delay[k] = d->nodes[k].has_zone ? (int32_t)(d->nodes[k].zone.delay * sr + 0.5f) : 0;

    bk_status st = BK_OK;
    for (int k = 0; k < d->num_nodes && st == BK_OK; k++) {
        const c_node *n = &d->nodes[k];
        p->states[k] = m + lo.node_state[k];
        memset(p->states[k], 0, n->cls->state_size);
        void *nm = lo.node_mem_size[k] ? (void *)(m + lo.node_mem[k]) : NULL;
        st = n->cls->init(n->cls, p->states[k], sr, nm, lo.node_mem_size[k]);
        for (int i = 0; i < n->cls->num_inputs; i++) p->in_ptrs[n->in_scratch + i] = &p->scratch[n->in_scratch + i];
        for (int i = 0; i < n->cls->num_outputs; i++) p->out_ptrs[n->out_val + i] = &p->vals[n->out_val + i];
    }
    free(heap);
    if (st != BK_OK) return st;

    /* Base values start at the build-time values (for exposed params
     * these are also their declared defaults). */
    memcpy(p->base, d->node_base, (size_t)d->num_base * sizeof(float));
    for (int k = 0; k < d->num_nodes; k++)
        if (d->nodes[k].cls->seed) d->nodes[k].cls->seed(p->states[k], d->nodes[k].seed);
    push_base(p);
    p_reset(u);
    return BK_OK;
}

static void p_reset(void *u) {
    patch_inst *p = (patch_inst *)u;
    const patch_def *d = p->d;
    /* a fresh start: params that notes moved (an oscillator's frequency,
     * which glide would start from) go back to their base values first */
    push_base(p);
    for (int k = 0; k < d->num_nodes; k++)
        if (d->nodes[k].cls->reset) d->nodes[k].cls->reset(p->states[k]);
    memset(p->vals, 0, (size_t)d->num_vals * sizeof(float));
    memset(p->scratch, 0, (size_t)d->num_scratch * sizeof(float));
    p->held.count = 0;
    for (int k = 0; k < d->num_nodes; k++) {
        p->zone_gain[k] = 1.0f;
        p->npend[k] = 0;
        p->skipped[k] = 0;
    }
    for (int t = 0; t < d->num_targets; t++) {
        const c_mod_target *tg = &d->targets[t];
        float v = p->base[tg->base];
        if (p->pushed[t] != v) {
            d->nodes[tg->node].cls->set_param(p->states[tg->node], tg->param, v);
            p->pushed[t] = v;
        }
    }
}

static void p_set_param(void *u, int param, float value) {
    patch_inst *p = (patch_inst *)u;
    const patch_def *d = p->d;
    if (param < 0 || param >= d->cls.num_params) return;
    float v = bk_param_sanitize(&d->params[param], value);
    int bi = d->exposed_base[param];
    if (p->base[bi] == v) return;
    p->base[bi] = v;
    /* Unmodulated params go straight to the node; modulated ones are
     * recomputed from the new base on the next sample. */
    if (d->exposed_target[param] < 0) {
        int k = d->exposed_node[param];
        d->nodes[k].cls->set_param(p->states[k], d->exposed_param[param], v);
    }
    /* Further targets follow along their own ranges and curves. */
    if (d->num_maps) {
        float n = bk_param_to_normalized(&d->params[param], v);
        for (int i = 0; i < d->num_maps; i++) {
            const struct c_map *m = &d->maps[i];
            if (m->exposed != param) continue;
            const bk_param_info *ti = &d->nodes[m->node].cls->params[m->param];
            float tv = bk_param_from_normalized(ti, m->from + n * (m->to - m->from));
            p->base[m->base] = tv;
            if (m->target < 0) d->nodes[m->node].cls->set_param(p->states[m->node], m->param, tv);
        }
    }
}

static float p_get_param(const void *u, int param) {
    const patch_inst *p = (const patch_inst *)u;
    const patch_def *d = p->d;
    if (param < 0 || param >= d->cls.num_params) return 0.0f;
    return p->base[d->exposed_base[param]];
}

static void fire_pending(patch_inst *p, int k);

static void p_process(void *u, const float *const *in, float *const *out, int frames) {
    patch_inst *p = (patch_inst *)u;
    const patch_def *d = p->d;
    const int nin = d->num_ports[0], nout = d->num_ports[1];
    for (int i = 0; i < frames; i++) {
        for (int c = 0; c < nin; c++) p->vals[c] = in ? in[c][i] : 0.0f;
        for (int o = 0; o < d->num_nodes; o++) {
            int k = d->order[o];
            const c_node *n = &d->nodes[k];
            if (p->npend[k]) fire_pending(p, k);
            /* A note-driven source that is idle costs nothing. */
            if (n->skippable && !p->npend[k] && !n->cls->active(p->states[k])) {
                if (!p->skipped[k]) {
                    for (int c = 0; c < n->cls->num_outputs; c++) p->vals[n->out_val + c] = 0.0f;
                    p->skipped[k] = 1;
                }
                continue;
            }
            p->skipped[k] = 0;
            /* inputs: sum of wired sources */
            float *sc = &p->scratch[n->in_scratch];
            for (int c = 0; c < n->cls->num_inputs; c++) sc[c] = 0.0f;
            for (int w = 0; w < n->wire_count; w++) {
                const c_wire *cw = &d->wires[n->wire_first + w];
                sc[cw->dst] += p->vals[cw->src_val];
            }
            /* modulated params */
            for (int t = 0; t < n->mod_count; t++) {
                int ti = n->mod_first + t;
                const c_mod_target *tg = &d->targets[ti];
                float amount = 0.0f;
                for (int s = 0; s < tg->count; s++) {
                    const c_mod_src *ms = &d->mod_srcs[tg->first + s];
                    amount += ms->depth * (p->vals[ms->val] * ms->scale + ms->offset);
                }
                float v = bk_param_modulate(&n->cls->params[tg->param], p->base[tg->base], amount);
                if (v != p->pushed[ti]) {
                    n->cls->set_param(p->states[k], tg->param, v);
                    p->pushed[ti] = v;
                }
            }
            n->cls->process(p->states[k], (const float *const *)&p->in_ptrs[n->in_scratch],
                            &p->out_ptrs[n->out_val], 1);
            if (n->audio_mask && p->zone_gain[k] != 1.0f)
                for (int c = 0; c < n->cls->num_outputs; c++)
                    if (n->audio_mask & (1u << c)) p->vals[n->out_val + c] *= p->zone_gain[k];
        }
        for (int c = 0; c < nout; c++) out[c][i] = 0.0f;
        for (int w = 0; w < d->num_out_wires; w++)
            out[d->out_wires[w].dst][i] += p->vals[d->out_wires[w].src_val];
    }
}

/* Fade gain of `x` inside [lo, hi] with `fade`-wide edges; 0 outside.
 * An edge at the end of the whole scale [lo_all, hi_all] does not fade:
 * a layer covering velocities up to 1 is at full level at 1. */
static float zone_fade(float x, float lo, float hi, float fade, float lo_all, float hi_all) {
    if (x < lo || x > hi) return 0.0f;
    if (fade <= 0.0f) return 1.0f;
    float g = lo > lo_all ? (x - lo) / fade : 1.0f;
    float h = hi < hi_all ? (hi - x) / fade : 1.0f;
    if (h < g) g = h;
    return g < 1.0f ? g : 1.0f;
}

static void node_note_on(patch_inst *p, int k, float f, float v) {
    const c_node *n = &p->d->nodes[k];
    p->skipped[k] = 0;
    n->cls->note_on(p->states[k], f, v);
}

static void fire_pending(patch_inst *p, int k) {
    pending_t *q = &p->pend[k * PENDING];
    for (int i = 0; i < p->npend[k]; ) {
        if (--q[i].left > 0) { i++; continue; }
        node_note_on(p, k, q[i].f, q[i].v);
        q[i] = q[--p->npend[k]];
    }
}

static void p_note_on(void *u, float hz, float vel) {
    patch_inst *p = (patch_inst *)u;
    bk_held_add(&p->held, hz);
    for (int k = 0; k < p->d->num_nodes; k++) {
        const c_node *n = &p->d->nodes[k];
        if (!n->notes || !n->cls->note_on) continue;
        if (!n->has_zone) { node_note_on(p, k, hz, vel); continue; }
        const bk_note_zone *z = &n->zone;
        float key = 69.0f + 12.0f * log2f(hz / 440.0f);
        float g = zone_fade(key, z->key_lo, z->key_hi, z->key_fade, 0.0f, 127.0f) *
                  zone_fade(vel, z->vel_lo, z->vel_hi, z->vel_fade, 0.0f, 1.0f);
        if (g <= 0.0f) continue;
        float f = hz * n->pitch_ratio, v = vel;
        if (n->polyphonic) v *= g;
        else p->zone_gain[k] = g;
        if (p->delay[k] > 0) {
            pending_t *q = &p->pend[k * PENDING];
            if (p->npend[k] == PENDING) {            /* full: drop the oldest */
                memmove(q, q + 1, (PENDING - 1) * sizeof(pending_t));
                p->npend[k]--;
            }
            q[p->npend[k]].f = f;
            q[p->npend[k]].v = v;
            q[p->npend[k]].left = p->delay[k];
            p->npend[k]++;
        } else {
            node_note_on(p, k, f, v);
        }
    }
}

static void p_note_off(void *u, float hz) {
    patch_inst *p = (patch_inst *)u;
    bk_held_remove(&p->held, hz);
    for (int k = 0; k < p->d->num_nodes; k++) {
        const c_node *n = &p->d->nodes[k];
        if (!n->notes) continue;
        float f = n->has_zone ? hz * n->pitch_ratio : hz;
        /* a note released before its delayed start never sounds */
        pending_t *q = &p->pend[k * PENDING];
        int cancelled = 0;
        for (int i = 0; i < p->npend[k]; i++)
            if (bk_same_note(q[i].f, f)) { q[i] = q[--p->npend[k]]; cancelled = 1; break; }
        if (!cancelled && n->cls->note_off) n->cls->note_off(p->states[k], f);
    }
}

/* All notes off: release every note the patch still holds (which reaches
 * plain units through their note_off), and pass the event on to nodes
 * that handle events themselves (a poly inside). */
static void all_notes_off(patch_inst *p) {
    while (p->held.count > 0) p_note_off(p, p->held.note[p->held.count - 1]);
    const patch_def *d = p->d;
    bk_event e = { 0, BK_EVENT_ALL_NOTES_OFF, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f };
    for (int k = 0; k < d->num_nodes; k++) {
        p->npend[k] = 0;
        if (d->nodes[k].notes && d->nodes[k].cls->event) d->nodes[k].cls->event(p->states[k], &e);
    }
}

static void p_event(void *u, const bk_event *e) {
    patch_inst *p = (patch_inst *)u;
    switch (e->type) {
    case BK_EVENT_NOTE_ON: if (p->d->cls.note_on) p_note_on(u, e->value, e->velocity); break;
    case BK_EVENT_NOTE_OFF: if (p->d->cls.note_off) p_note_off(u, e->value); break;
    case BK_EVENT_PARAM: p_set_param(u, e->param, e->value); break;
    case BK_EVENT_ALL_NOTES_OFF: all_notes_off(p); break;
    default: break;
    }
}

static void p_transport(void *u, const bk_transport *t) {
    patch_inst *p = (patch_inst *)u;
    const patch_def *d = p->d;
    for (int k = 0; k < d->num_nodes; k++)
        if (d->nodes[k].cls->transport) d->nodes[k].cls->transport(p->states[k], t);
}

static int p_active(const void *u) {
    const patch_inst *p = (const patch_inst *)u;
    for (int k = 0; k < p->d->num_nodes; k++) {
        const c_node *n = &p->d->nodes[k];
        if (p->npend[k]) return 1;
        if (n->cls->active && n->cls->active(p->states[k])) return 1;
    }
    return 0;
}

static void p_seed(void *u, uint32_t seed) {
    patch_inst *p = (patch_inst *)u;
    for (int k = 0; k < p->d->num_nodes; k++) {
        const c_node *n = &p->d->nodes[k];
        if (!n->cls->seed) continue;
        /* 0 restores each node's own default; otherwise decorrelate the
         * nodes from one patch seed. */
        uint32_t s = seed ? seed * 0x9E3779B1u + (uint32_t)k * 0x85EBCA6Bu + 1u : n->seed;
        if (seed && s == 0) s = 1;
        n->cls->seed(p->states[k], s);
    }
}

/* ── Build ────────────────────────────────────────────────────────── */

static void def_free(patch_def *d) {
    if (!d) return;
    free(d->node_base);
    if (d->param_strings) for (int i = 0; i < 2 * d->cls.num_params; i++) free(d->param_strings[i]);
    free(d->param_strings);
    for (int dir = 0; dir < 2; dir++) {
        for (int i = 0; i < d->num_ports[dir]; i++) {
            free((char *)d->ports[dir][i].id); free((char *)d->ports[dir][i].name);
            free((char *)d->ports[dir][i].unit); free((char *)d->ports[dir][i].description);
        }
        free(d->ports[dir]);
    }
    free(d->id); free(d->name); free(d->category); free(d->description); free(d->references);
    free(d->params); free(d->nodes); free(d->order); free(d->wires); free(d->out_wires);
    free(d->targets); free(d->mod_srcs);
    free(d->exposed_base); free(d->exposed_target); free(d->exposed_node); free(d->exposed_param);
    free(d->maps);
    free(d);
}

void bk_patch_class_free(const bk_unit_class *cls) {
    if (cls && cls->init == p_init) def_free((patch_def *)cls);
}

/* Dependency order: repeatedly take the lowest-numbered node whose
 * sources have all been placed; if a loop leaves none, take the lowest
 * remaining node (its unplaced sources are then read one sample late). */
static int topo_order(const bk_patch_builder *b, int *order) {
    int n = b->num_nodes;
    char *placed = (char *)calloc((size_t)(n ? n : 1), 1);
    if (!placed) return 0;
    for (int o = 0; o < n; o++) {
        int pick = -1;
        for (int k = 0; k < n && pick < 0; k++) {
            if (placed[k]) continue;
            int ready = 1;
            for (int w = 0; w < b->num_wires && ready; w++) {
                const b_wire *bw = &b->wires[w];
                if (bw->dst == k && bw->src >= 0 && bw->src != k && !placed[bw->src]) ready = 0;
            }
            for (int m = 0; m < b->num_mods && ready; m++) {
                const b_mod *bm = &b->mods[m];
                if (bm->dst == k && bm->src >= 0 && bm->src != k && !placed[bm->src]) ready = 0;
            }
            if (ready) pick = k;
        }
        if (pick < 0) for (int k = 0; k < n && pick < 0; k++) if (!placed[k]) pick = k;
        placed[pick] = 1;
        order[o] = pick;
    }
    free(placed);
    return 1;
}

/* Map a source port's declared range to the modulation scale: bipolar
 * ranges to -1..1 by their extent, unipolar ones to 0..1. */
static void mod_scale(const bk_port_info *p, float *scale, float *offset) {
    if (p->min < 0.0f) {
        float ext = fabsf(p->min) > fabsf(p->max) ? fabsf(p->min) : fabsf(p->max);
        *scale = 1.0f / ext;
        *offset = 0.0f;
    } else {
        *scale = 1.0f / (p->max - p->min);
        *offset = -p->min * *scale;
    }
}

static const bk_port_info *source_port(const bk_patch_builder *b, int node, int out) {
    return node == BK_PATCH_IO ? &b->ports[0][out].info : bk_unit_output(b->nodes[node].cls, out);
}

const bk_unit_class *bk_patch_build(bk_patch_builder *b) {
    if (!b) return NULL;
    if (b->error[0]) return NULL;
    if (b->num_nodes == 0) { fail(b, "bk_patch_build: patch has no nodes", -1); return NULL; }
    if (b->num_ports[1] == 0) { fail(b, "bk_patch_build: patch has no outputs", -1); return NULL; }

    patch_def *d = (patch_def *)calloc(1, sizeof(*d));
    if (!d) { fail(b, "out of memory", -1); return NULL; }
    int nn = b->num_nodes, ne = b->num_exposed;

    d->id = dup_str(b->id);
    d->name = dup_str(b->name);
    d->category = dup_str(b->category ? b->category : "patch");
    d->description = dup_str(b->description ? b->description : "A patch of units.");
    d->references = b->references ? dup_str(b->references) : NULL;
    d->num_nodes = nn;
    d->nodes = (c_node *)calloc((size_t)nn, sizeof(c_node));
    d->order = (int *)calloc((size_t)nn, sizeof(int));
    d->wires = (c_wire *)calloc((size_t)(b->num_wires + 1), sizeof(c_wire));
    d->out_wires = (c_wire *)calloc((size_t)(b->num_wires + 1), sizeof(c_wire));
    d->targets = (c_mod_target *)calloc((size_t)(b->num_mods + 1), sizeof(c_mod_target));
    d->mod_srcs = (c_mod_src *)calloc((size_t)(b->num_mods + 1), sizeof(c_mod_src));
    d->params = (bk_param_info *)calloc((size_t)(ne + 1), sizeof(bk_param_info));
    d->param_strings = (char **)calloc((size_t)(2 * ne + 1), sizeof(char *));
    d->exposed_base = (int *)calloc((size_t)(ne + 1), sizeof(int));
    d->exposed_target = (int *)calloc((size_t)(ne + 1), sizeof(int));
    d->exposed_node = (int *)calloc((size_t)(ne + 1), sizeof(int));
    d->exposed_param = (int *)calloc((size_t)(ne + 1), sizeof(int));
    int oom = !d->id || !d->name || !d->category || !d->description || !d->nodes || !d->order ||
              !d->wires || !d->out_wires || !d->targets || !d->mod_srcs || !d->params ||
              !d->param_strings || !d->exposed_base || !d->exposed_target ||
              !d->exposed_node || !d->exposed_param;

    /* Ports (copied; the builder keeps its own). */
    for (int dir = 0; dir < 2 && !oom; dir++) {
        int np = b->num_ports[dir];
        d->num_ports[dir] = 0;
        d->ports[dir] = (bk_port_info *)calloc((size_t)(np + 1), sizeof(bk_port_info));
        if (!d->ports[dir]) { oom = 1; break; }
        for (int i = 0; i < np; i++) {
            const bk_port_info *s = &b->ports[dir][i].info;
            bk_port_info *t = &d->ports[dir][i];
            *t = *s;
            t->id = dup_str(s->id); t->name = dup_str(s->name);
            t->unit = dup_str(s->unit); t->description = dup_str(s->description);
            d->num_ports[dir]++;
            if (!t->id || !t->name || !t->unit || !t->description) { oom = 1; break; }
        }
    }

    /* Value, scratch and base indices. */
    int nv = b->num_ports[0], ns = 0, nb = 0;
    for (int k = 0; k < nn && !oom; k++) {
        c_node *n = &d->nodes[k];
        n->cls = b->nodes[k].cls;
        n->notes = b->nodes[k].notes;
        n->has_zone = b->nodes[k].has_zone;
        n->zone = b->nodes[k].zone;
        n->pitch_ratio = n->has_zone
            ? powf(2.0f, (n->zone.transpose + n->zone.detune / 100.0f) / 12.0f) : 1.0f;
        n->polyphonic = (n->cls->flags & BK_UNIT_POLYPHONIC) != 0;
        n->audio_mask = 0;
        if (n->has_zone && !n->polyphonic)
            for (int c = 0; c < n->cls->num_outputs && c < 32; c++)
                if (bk_unit_output(n->cls, c)->kind == BK_PORT_AUDIO) n->audio_mask |= 1u << c;
        n->out_val = nv;   nv += n->cls->num_outputs;
        n->in_scratch = ns; ns += n->cls->num_inputs;
        n->base = nb;      nb += n->cls->num_params;
        n->seed = 0x2545F491u * (uint32_t)(k + 1);
    }
    d->num_vals = nv; d->num_scratch = ns; d->num_base = nb;
    d->node_base = (float *)calloc((size_t)(nb + 1), sizeof(float));
    if (!d->node_base) oom = 1;
    if (oom) { def_free(d); fail(b, "out of memory", -1); return NULL; }
    for (int k = 0; k < nn; k++)
        memcpy(&d->node_base[d->nodes[k].base], b->nodes[k].base,
               (size_t)d->nodes[k].cls->num_params * sizeof(float));

    /* Wires grouped by destination node; patch outputs separately. */
    int wi = 0;
    for (int k = 0; k < nn; k++) {
        d->nodes[k].wire_first = wi;
        for (int w = 0; w < b->num_wires; w++) {
            const b_wire *bw = &b->wires[w];
            if (bw->dst != k) continue;
            d->wires[wi].src_val = bw->src == BK_PATCH_IO ? bw->src_out
                                                         : d->nodes[bw->src].out_val + bw->src_out;
            d->wires[wi].dst = bw->dst_in;
            wi++;
        }
        d->nodes[k].wire_count = wi - d->nodes[k].wire_first;
        /* A note-driven source with nothing wired in makes no sound of
         * its own once idle, so it can be skipped then. */
        d->nodes[k].skippable = d->nodes[k].notes && d->nodes[k].cls->active &&
                                d->nodes[k].wire_count == 0;
    }
    for (int w = 0; w < b->num_wires; w++) {
        const b_wire *bw = &b->wires[w];
        if (bw->dst != BK_PATCH_IO) continue;
        c_wire *cw = &d->out_wires[d->num_out_wires++];
        cw->src_val = bw->src == BK_PATCH_IO ? bw->src_out : d->nodes[bw->src].out_val + bw->src_out;
        cw->dst = bw->dst_in;
    }

    /* Modulation targets grouped by node, then param; sources per target. */
    int ti = 0, si = 0;
    for (int k = 0; k < nn; k++) {
        d->nodes[k].mod_first = ti;
        for (int prm = 0; prm < d->nodes[k].cls->num_params; prm++) {
            int first = si;
            for (int m = 0; m < b->num_mods; m++) {
                const b_mod *bm = &b->mods[m];
                if (bm->dst != k || bm->param != prm) continue;
                c_mod_src *ms = &d->mod_srcs[si++];
                ms->val = bm->src == BK_PATCH_IO ? bm->src_out : d->nodes[bm->src].out_val + bm->src_out;
                ms->depth = bm->depth;
                mod_scale(source_port(b, bm->src, bm->src_out), &ms->scale, &ms->offset);
            }
            if (si == first) continue;
            c_mod_target *t = &d->targets[ti];
            t->node = k; t->param = prm; t->base = d->nodes[k].base + prm;
            t->pushed = ti; t->first = first; t->count = si - first;
            ti++;
        }
        d->nodes[k].mod_count = ti - d->nodes[k].mod_first;
    }
    d->num_targets = ti;

    /* Exposed params mirror their target's description. */
    for (int e = 0; e < ne; e++) {
        const b_expose *be = &b->exposed[e];
        const bk_param_info *src = &d->nodes[be->node].cls->params[be->param];
        bk_param_info *t = &d->params[e];
        *t = *src;
        d->param_strings[2 * e] = dup_str(be->id);
        d->param_strings[2 * e + 1] = dup_str(be->name);
        d->cls.num_params = e + 1;   /* so def_free releases strings so far */
        if (!d->param_strings[2 * e] || !d->param_strings[2 * e + 1]) {
            def_free(d); fail(b, "out of memory", -1); return NULL;
        }
        t->id = d->param_strings[2 * e];
        t->name = d->param_strings[2 * e + 1];
        t->def = b->nodes[be->node].base[be->param];
        d->exposed_node[e] = be->node;
        d->exposed_param[e] = be->param;
        d->exposed_base[e] = d->nodes[be->node].base + be->param;
        d->exposed_target[e] = -1;
        for (int t2 = 0; t2 < d->num_targets; t2++)
            if (d->targets[t2].node == be->node && d->targets[t2].param == be->param)
                d->exposed_target[e] = t2;
    }

    d->maps = (struct c_map *)calloc((size_t)(b->num_maps + 1), sizeof(struct c_map));
    if (!d->maps) { def_free(d); fail(b, "out of memory", -1); return NULL; }
    for (int i = 0; i < b->num_maps; i++) {
        const b_map *bm = &b->maps[i];
        struct c_map *m = &d->maps[d->num_maps++];
        m->exposed = bm->exposed; m->node = bm->node; m->param = bm->param;
        m->from = bm->from; m->to = bm->to;
        m->base = d->nodes[bm->node].base + bm->param;
        m->target = -1;
        for (int t2 = 0; t2 < d->num_targets; t2++)
            if (d->targets[t2].node == bm->node && d->targets[t2].param == bm->param) m->target = t2;
        /* start where the exposed param's default puts it */
        float n = bk_param_to_normalized(&d->params[bm->exposed], d->params[bm->exposed].def);
        d->node_base[m->base] = bk_param_from_normalized(
            &d->nodes[bm->node].cls->params[bm->param], bm->from + n * (bm->to - bm->from));
    }

    if (!topo_order(b, d->order)) { def_free(d); fail(b, "out of memory", -1); return NULL; }

    /* The class. */
    int any_notes = 0, any_active = 0, any_seed = 0, any_transport = 0;
    unsigned flags = 0;
    for (int k = 0; k < nn; k++) {
        const bk_unit_class *c = d->nodes[k].cls;
        if (d->nodes[k].notes) any_notes = 1;
        if (c->active) any_active = 1;
        if (c->seed) any_seed = 1;
        if (c->transport) any_transport = 1;
        flags |= c->flags & (BK_UNIT_SELF_NOISE | BK_UNIT_POLYPHONIC);
    }
    bk_unit_class *c = &d->cls;
    c->id = d->id;
    c->name = d->name;
    c->category = d->category;
    c->description = d->description;
    c->references = d->references;
    c->num_inputs = d->num_ports[0];
    c->num_outputs = d->num_ports[1];
    c->inputs = d->num_ports[0] ? d->ports[0] : NULL;
    c->outputs = d->ports[1];
    c->num_params = ne;
    c->params = d->params;
    c->state_size = sizeof(patch_inst);
    c->flags = flags;
    c->memory_size = p_memory_size;
    c->init = p_init;
    c->reset = p_reset;
    c->set_param = p_set_param;
    c->get_param = p_get_param;
    c->process = p_process;
    c->note_on = any_notes ? p_note_on : NULL;
    c->note_off = any_notes ? p_note_off : NULL;
    c->active = any_active ? p_active : NULL;
    c->seed = any_seed ? p_seed : NULL;
    c->event = p_event;
    c->transport = any_transport ? p_transport : NULL;

    bk_patch_builder_free(b);
    return c;
}

/* ── Instance access ──────────────────────────────────────────────── */

const bk_unit_class *bk_patch_node_class(const bk_unit_class *cls, int node) {
    if (!cls || cls->init != p_init) return NULL;
    const patch_def *d = def_of(cls);
    return (node >= 0 && node < d->num_nodes) ? d->nodes[node].cls : NULL;
}

void *bk_patch_node(const bk_unit_class *cls, void *patch, int node) {
    if (!patch || !bk_patch_node_class(cls, node)) return NULL;
    return ((patch_inst *)patch)->states[node];
}
