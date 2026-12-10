/*
 * bk_library — see include/bekkr/library.h and docs/format.md.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Built classes are cached per item, in the order they were finished
 * (an item's dependencies always finish first), and freed in reverse.
 * Every builder copies the names it is given, so the document can be
 * edited while classes built from it are alive.
 */
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/chord_instruments.h"
#include "bekkr/library.h"
#include "bekkr/mixer.h"
#include "bekkr/patch.h"
#include "bekkr/poly.h"
#include "bekkr/sfx.h"
#include "bekkr/sfx_recipes.h"
#include "library_internal.h"

/* ── Small helpers ────────────────────────────────────────────────── */

char *bkl_dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

int bkl_fail(bk_library *lib, const char *path, const char *fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(lib->error, sizeof(lib->error), "%s: %s", path, msg);
    return 0;
}

void bkl_warn(bk_library *lib, const char *path, const char *fmt, ...) {
    char line[512], msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    int n = snprintf(line, sizeof(line), "%s: %s\n", path, msg);
    if (n <= 0) return;
    if (lib->warnings && strstr(lib->warnings, line)) return;   /* once each */
    char *w = (char *)realloc(lib->warnings, lib->nwarn + (size_t)n + 1);
    if (!w) return;
    memcpy(w + lib->nwarn, line, (size_t)n + 1);
    lib->warnings = w;
    lib->nwarn += (size_t)n;
}

/* Warns about keys of `obj` not in the NULL-terminated `known` ("ui" is
 * always allowed). */
void bkl_check_keys(bk_library *lib, const bk_json *obj, const char *path, const char *const *known) {
    for (int i = 0; i < bk_json_size(obj); i++) {
        const char *k = bk_json_key(obj, i);
        if (!k || strcmp(k, "ui") == 0) continue;
        int ok = 0;
        for (const char *const *q = known; *q && !ok; q++) ok = strcmp(*q, k) == 0;
        if (!ok) bkl_warn(lib, path, "unknown key '%s' (ignored)", k);
    }
}

int bkl_valid_name(const char *s) {
    if (!s || !*s || strlen(s) > 64) return 0;
    for (; *s; s++)
        if (!(isalnum((unsigned char)*s) || *s == '_' || *s == '-')) return 0;
    return 1;
}

int bkl_is_number(const bk_json *v) { return bk_json_type_of(v) == BK_JSON_NUMBER; }

/* A number field, `def` if missing; 0 (and an error) if present but not
 * a number. */
int bkl_num_field(bk_library *lib, const bk_json *obj, const char *key, double def, double *out,
                     const char *path) {
    const bk_json *v = bk_json_get(obj, key);
    if (!v) { *out = def; return 1; }
    if (!bkl_is_number(v)) return bkl_fail(lib, path, "'%s' must be a number", key);
    *out = bk_json_number(v, def);
    return 1;
}

int bkl_bool_field(bk_library *lib, const bk_json *obj, const char *key, int def, int *out, const char *path) {
    const bk_json *v = bk_json_get(obj, key);
    if (!v) { *out = def; return 1; }
    if (bk_json_type_of(v) == BK_JSON_BOOL) { *out = bk_json_boolean(v, def); return 1; }
    if (bkl_is_number(v)) { *out = bk_json_number(v, 0) != 0.0; return 1; }
    return bkl_fail(lib, path, "'%s' must be true or false", key);
}

int bkl_str_eq_ci(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = (char)tolower((unsigned char)*a), y = (char)tolower((unsigned char)*b);
        if (x == '_' || x == '-') x = ' ';
        if (y == '_' || y == '-') y = ' ';
        if (x != y) return 0;
    }
    return *a == *b;
}

/* The value for param `pi` from JSON: a number, true / false, or an enum
 * choice by name. */
int bkl_param_value(bk_library *lib, const bk_param_info *pi, const bk_json *v, float *out, const char *path) {
    switch (bk_json_type_of(v)) {
    case BK_JSON_NUMBER: {
        double x = bk_json_number(v, 0.0);
        if (x < pi->min || x > pi->max)
            bkl_warn(lib, path, "%g is outside %s's range %g .. %g (clamped)", x, pi->id, pi->min, pi->max);
        *out = (float)x;
        return 1;
    }
    case BK_JSON_BOOL:
        *out = bk_json_boolean(v, 0) ? 1.0f : 0.0f;
        return 1;
    case BK_JSON_STRING:
        for (int i = 0; i < pi->num_choices; i++)
            if (bkl_str_eq_ci(pi->choices[i], bk_json_string(v, ""))) { *out = (float)i; return 1; }
        if (pi->num_choices) {
            char opts[256] = "";
            for (int i = 0; i < pi->num_choices; i++) {
                strncat(opts, i ? ", " : "", sizeof(opts) - strlen(opts) - 1);
                strncat(opts, pi->choices[i], sizeof(opts) - strlen(opts) - 1);
            }
            return bkl_fail(lib, path, "'%s' isn't a choice of %s (%s)", bk_json_string(v, ""), pi->id, opts);
        }
        return bkl_fail(lib, path, "%s takes a number", pi->id);
    default:
        return bkl_fail(lib, path, "%s takes a number", pi->id);
    }
}

/* What set_param would make of v: clamped, whole for ints and enums. */
static float clamp_param(const bk_param_info *pi, float v) {
    if (pi->type != BK_PARAM_FLOAT) v = floorf(v + 0.5f);
    return v < pi->min ? pi->min : v > pi->max ? pi->max : v;
}

int bkl_param_index(bk_library *lib, const bk_unit_class *cls, const char *id, const char *what, const char *path) {
    int i = bk_param_find(cls, id);
    if (i < 0) bkl_fail(lib, path, "%s has no param '%s'", what, id);
    return i;
}

/* ── The cache ────────────────────────────────────────────────────── */

entry_t *bkl_cached(bk_library *lib, const char *name) {
    for (int i = 0; i < lib->ncache; i++)
        if (strcmp(lib->cache[i].name, name) == 0) return &lib->cache[i];
    return NULL;
}

int bkl_own(entry_t *e, const bk_unit_class *cls, bkl_free_fn f) {
    if (!cls) return 1;
    if (e->nowned == e->capowned) {
        int cap = e->capowned ? e->capowned * 2 : 4;
        owned_t *n = (owned_t *)realloc(e->owned, (size_t)cap * sizeof(owned_t));
        if (!n) { f(cls); return 0; }
        e->owned = n;
        e->capowned = cap;
    }
    e->owned[e->nowned++] = (owned_t){ cls, f };
    return 1;
}

static void entry_free(entry_t *e) {
    for (int i = e->nowned - 1; i >= 0; i--) e->owned[i].release(e->owned[i].cls);
    for (int i = 0; i < e->nstrips; i++) free(e->strips[i]);
    free(e->strips);
    free(e->owned);
    free(e->name);
    memset(e, 0, sizeof(*e));
}

static entry_t *add_entry(bk_library *lib, entry_t *e) {
    if (lib->ncache == lib->capcache) {
        int cap = lib->capcache ? lib->capcache * 2 : 16;
        entry_t *n = (entry_t *)realloc(lib->cache, (size_t)cap * sizeof(entry_t));
        if (!n) { entry_free(e); return NULL; }
        lib->cache = n;
        lib->capcache = cap;
    }
    lib->cache[lib->ncache] = *e;
    return &lib->cache[lib->ncache++];
}

/* ── A class with its own defaults ────────────────────────────────── */
/* For unit, preset, sampler and poly items with "params": the inner
 * class, renamed, setting those params as it initializes. */

typedef struct {
    bk_unit_class cls;   /* must be first */
    const bk_unit_class *inner;
    bk_param_info *params;
    int *idx;
    float *val;
    int n;
    char *id, *name;
} wrap_t;

static bk_status w_init(const bk_unit_class *c, void *u, float sr, void *mem, size_t size) {
    const wrap_t *w = (const wrap_t *)c;
    bk_status st = w->inner->init(w->inner, u, sr, mem, size);
    if (st != BK_OK) return st;
    for (int i = 0; i < w->n; i++) w->inner->set_param(u, w->idx[i], w->val[i]);
    return BK_OK;
}

static size_t w_memory(const bk_unit_class *c, float sr) {
    const wrap_t *w = (const wrap_t *)c;
    return w->inner->memory_size(w->inner, sr);
}

static void w_free(const bk_unit_class *c) {
    wrap_t *w = (wrap_t *)c;
    if (!w) return;
    free(w->params); free(w->idx); free(w->val); free(w->id); free(w->name);
    free(w);
}

/* `inner` under the item's name, with its "params" as defaults. */
static const bk_unit_class *with_defaults(bk_library *lib, entry_t *e, const bk_unit_class *inner,
                                          const bk_json *item, const char *name, const char *path) {
    const bk_json *params = bk_json_get(item, "params");
    const char *display = bk_json_string(bk_json_get(item, "name"), NULL);
    if (!params && !display) return inner;
    if (params && bk_json_type_of(params) != BK_JSON_OBJECT) return bkl_fail(lib, path, "'params' must be an object"), NULL;
    wrap_t *w = (wrap_t *)calloc(1, sizeof(*w));
    int n = bk_json_size(params);
    if (!w) return bkl_fail(lib, path, "out of memory"), NULL;
    w->params = (bk_param_info *)malloc((size_t)(inner->num_params ? inner->num_params : 1) * sizeof(bk_param_info));
    w->idx = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
    w->val = (float *)malloc((size_t)(n ? n : 1) * sizeof(float));
    w->id = bkl_dup_str(name);
    w->name = bkl_dup_str(display ? display : inner->name);
    if (!w->params || !w->idx || !w->val || !w->id || !w->name) { w_free(&w->cls); return bkl_fail(lib, path, "out of memory"), NULL; }
    if (inner->num_params) memcpy(w->params, inner->params, (size_t)inner->num_params * sizeof(bk_param_info));
    char p2[320];
    snprintf(p2, sizeof(p2), "%s.params", path);
    for (int i = 0; i < n; i++) {
        int k = bkl_param_index(lib, inner, bk_json_key(params, i), inner->id, p2);
        float v;
        if (k < 0 || !bkl_param_value(lib, &inner->params[k], bk_json_at(params, i), &v, p2)) { w_free(&w->cls); return NULL; }
        w->idx[w->n] = k;
        w->val[w->n++] = v;
        w->params[k].def = clamp_param(&inner->params[k], v);
    }
    w->inner = inner;
    w->cls = *inner;
    w->cls.id = w->id;
    w->cls.name = w->name;
    w->cls.params = w->params;
    w->cls.init = w_init;
    if (inner->memory_size) w->cls.memory_size = w_memory;
    if (!bkl_own(e, &w->cls, w_free)) return bkl_fail(lib, path, "out of memory"), NULL;
    return &w->cls;
}

/* ── Resolving names ──────────────────────────────────────────────── */

/* A unit by name: an item of the library, a built-in unit, or the
 * resolver's. */
static const bk_unit_class *unit_ref(bk_library *lib, const bk_json *ref, const char *path) {
    const char *name = bk_json_string(ref, NULL);
    if (!name) return bkl_fail(lib, path, "expected the name of a unit or item"), NULL;
    if (bk_library_item(lib, name)) return bkl_item_class(lib, name);
    const bk_unit_class *c = bk_unit_find(name);
    if (!c && lib->res.unit) c = lib->res.unit(lib->res.user, name);
    if (!c) bkl_fail(lib, path, "no unit or item named '%s'", name);
    return c;
}

/* ── unit, preset, sampler, poly ──────────────────────────────────── */

static const char *const k_unit_keys[] = { "kind", "unit", "name", "params", NULL };
static const char *const k_preset_keys[] = { "kind", "preset", "name", "params", NULL };
static const char *const k_sampler_keys[] = { "kind", "sample", "name", "params", NULL };
static const char *const k_poly_keys[] = { "kind", "voice", "voices", "name", "params", NULL };

static const bk_unit_class *build_unit(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                       const char *path) {
    bkl_check_keys(lib, item, path, k_unit_keys);
    char p2[320];
    snprintf(p2, sizeof(p2), "%s.unit", path);
    const bk_unit_class *inner = unit_ref(lib, bk_json_get(item, "unit"), p2);
    return inner ? with_defaults(lib, e, inner, item, name, path) : NULL;
}

static void free_patch(const bk_unit_class *c) { bk_patch_class_free(c); }
static void free_chord(const bk_unit_class *c) { bk_chord_instrument_free(c); }
static void free_recipe(const bk_unit_class *c) { bk_sfx_recipe_free(c); }
static void free_sampler(const bk_unit_class *c) { bk_sampler_class_free(c); }
static void free_poly(const bk_unit_class *c) { bk_poly_class_free(c); }
static void free_mixer(const bk_unit_class *c) { bk_mixer_class_free(c); }
static void free_sfx(const bk_unit_class *c) { bk_sfx_class_free(c); }

/* A preset class by name, owned by `e`. */
static const bk_unit_class *preset(bk_library *lib, entry_t *e, const char *p, const char *path) {
    const bk_unit_class *c = NULL;
    bkl_free_fn f = free_chord;
    if (strcmp(p, "pad") == 0) c = bk_pad_build();
    else if (strcmp(p, "bell") == 0) c = bk_bell_build();
    else if (strcmp(p, "noise_chord") == 0) c = bk_noise_chord_build();
    else if (strcmp(p, "pad_voice") == 0) { c = bk_pad_voice_build(); f = free_patch; }
    else if (strcmp(p, "bell_voice") == 0) { c = bk_bell_voice_build(); f = free_patch; }
    else if (strcmp(p, "noise_chord_voice") == 0) { c = bk_noise_chord_voice_build(); f = free_patch; }
    else if (strncmp(p, "sfx_", 4) == 0) {
        for (int r = 0; r < BK_SFX_NUM_RECIPES; r++)
            if (strcmp(p + 4, bk_sfx_recipe_name((bk_sfx_recipe)r)) == 0) { c = bk_sfx_recipe_build((bk_sfx_recipe)r); f = free_recipe; }
    }
    if (!c) return bkl_fail(lib, path, "no preset '%s'", p), NULL;
    if (!bkl_own(e, c, f)) return bkl_fail(lib, path, "out of memory"), NULL;
    return c;
}

static const bk_unit_class *build_preset(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                         const char *path) {
    bkl_check_keys(lib, item, path, k_preset_keys);
    const char *p = bk_json_string(bk_json_get(item, "preset"), NULL);
    if (!p) return bkl_fail(lib, path, "'preset' must name one"), NULL;
    const bk_unit_class *c = preset(lib, e, p, path);
    return c ? with_defaults(lib, e, c, item, name, path) : NULL;
}

static const bk_unit_class *build_sampler(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                          const char *path) {
    bkl_check_keys(lib, item, path, k_sampler_keys);
    const char *sname = bk_json_string(bk_json_get(item, "sample"), NULL);
    if (!sname) return bkl_fail(lib, path, "'sample' must name one"), NULL;
    const bk_sample *smp = lib->res.sample ? lib->res.sample(lib->res.user, sname) : NULL;
    if (!smp) return bkl_fail(lib, path, "sample '%s' not found", sname), NULL;
    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    const bk_unit_class *c = bk_sampler_build(smp, name, display);
    if (!c) return bkl_fail(lib, path, "sample '%s' can't be played", sname), NULL;
    if (!bkl_own(e, c, free_sampler)) return bkl_fail(lib, path, "out of memory"), NULL;
    const bk_json *params = bk_json_get(item, "params");
    if (!params) return c;
    bk_json *shim = bk_json_object();
    if (!shim) return bkl_fail(lib, path, "out of memory"), NULL;
    bk_json_set(shim, "params", bk_json_clone(params));
    const bk_unit_class *w = with_defaults(lib, e, c, shim, name, path);
    bk_json_free(shim);
    return w;
}

static const bk_unit_class *build_poly(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                       const char *path) {
    bkl_check_keys(lib, item, path, k_poly_keys);
    char p2[320];
    snprintf(p2, sizeof(p2), "%s.voice", path);
    const bk_unit_class *voice = unit_ref(lib, bk_json_get(item, "voice"), p2);
    if (!voice) return NULL;
    double n;
    if (!bkl_num_field(lib, item, "voices", 8.0, &n, path)) return NULL;
    if (n < 1 || n > BK_POLY_MAX_VOICES) return bkl_fail(lib, path, "'voices' must be 1 .. %d", BK_POLY_MAX_VOICES), NULL;
    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    const bk_unit_class *c = bk_poly_build(voice, (int)n, name, display);
    if (!c) return bkl_fail(lib, path, "'%s' can't be played polyphonically (it needs notes)", voice->id), NULL;
    if (!bkl_own(e, c, free_poly)) return bkl_fail(lib, path, "out of memory"), NULL;
    const bk_json *params = bk_json_get(item, "params");
    if (!params) return c;
    bk_json *shim = bk_json_object();
    if (!shim) return bkl_fail(lib, path, "out of memory"), NULL;
    bk_json_set(shim, "params", bk_json_clone(params));
    const bk_unit_class *w = with_defaults(lib, e, c, shim, name, path);
    bk_json_free(shim);
    return w;
}

/* ── patch ────────────────────────────────────────────────────────── */

static const char *const k_patch_keys[] = { "kind", "name", "category", "description", "references", "nodes",
                                            "inputs", "outputs", "wires", "mods", "params", NULL };
static const char *const k_node_keys[] = { "unit", "params", "notes", "zone", NULL };
static const char *const k_zone_keys[] = { "key_lo", "key_hi", "vel_lo", "vel_hi", "key_fade", "vel_fade",
                                           "transpose", "detune", "delay", NULL };

typedef struct {
    const bk_json *nodes;                    /* the item's nodes object */
    const bk_unit_class *cls[256];           /* per node */
    const bk_json *inputs, *outputs;
} patch_ctx;

/* "node.port" → node index (BK_PATCH_IO for "patch") and port index. */
static int port_ref(bk_library *lib, const patch_ctx *pc, const char *ref, int output, int *node, int *port,
                    const char *path) {
    const char *dot = ref ? strchr(ref, '.') : NULL;
    if (!dot) return bkl_fail(lib, path, "'%s' should be \"node.port\"", ref ? ref : "");
    char nm[96];
    size_t n = (size_t)(dot - ref);
    if (n >= sizeof(nm)) return bkl_fail(lib, path, "name too long in '%s'", ref);
    memcpy(nm, ref, n);
    nm[n] = 0;
    const char *pid = dot + 1;
    if (strcmp(nm, "patch") == 0) {
        /* the patch's own ports: as a wire's source, its inputs */
        const bk_json *list = output ? pc->inputs : pc->outputs;
        for (int i = 0; i < bk_json_size(list); i++) {
            const bk_json *p = bk_json_at(list, i);
            const char *id = bk_json_string(p, NULL);
            if (!id) id = bk_json_string(bk_json_get(p, "id"), "");
            if (strcmp(id, pid) == 0) { *node = BK_PATCH_IO; *port = i; return 1; }
        }
        return bkl_fail(lib, path, "the patch has no %s '%s'", output ? "input" : "output", pid);
    }
    int k = bk_json_find(pc->nodes, nm);
    if (k < 0) return bkl_fail(lib, path, "no node '%s'", nm);
    const bk_unit_class *c = pc->cls[k];
    int count = output ? c->num_outputs : c->num_inputs;
    for (int i = 0; i < count; i++) {
        const bk_port_info *pi = output ? bk_unit_output(c, i) : bk_unit_input(c, i);
        if (pi && strcmp(pi->id, pid) == 0) { *node = k; *port = i; return 1; }
    }
    char *end;
    long i = strtol(pid, &end, 10);
    if (*pid && !*end && i >= 0 && i < count) { *node = k; *port = (int)i; return 1; }
    return bkl_fail(lib, path, "node '%s' (%s) has no %s '%s'", nm, c->id, output ? "output" : "input", pid);
}

/* "node.param" → node index and param index. */
static int param_ref(bk_library *lib, const patch_ctx *pc, const char *ref, int *node, int *param, const char *path) {
    const char *dot = ref ? strchr(ref, '.') : NULL;
    if (!dot) return bkl_fail(lib, path, "'%s' should be \"node.param\"", ref ? ref : "");
    char nm[96];
    size_t n = (size_t)(dot - ref);
    if (n >= sizeof(nm)) return bkl_fail(lib, path, "name too long in '%s'", ref);
    memcpy(nm, ref, n);
    nm[n] = 0;
    int k = bk_json_find(pc->nodes, nm);
    if (k < 0) return bkl_fail(lib, path, "no node '%s'", nm);
    int i = bk_param_find(pc->cls[k], dot + 1);
    if (i < 0) return bkl_fail(lib, path, "node '%s' (%s) has no param '%s'", nm, pc->cls[k]->id, dot + 1);
    *node = k;
    *param = i;
    return 1;
}

static int port_kind(const char *s, bk_port_kind *out) {
    if (!s || strcmp(s, "audio") == 0) *out = BK_PORT_AUDIO;
    else if (strcmp(s, "control") == 0) *out = BK_PORT_CONTROL;
    else if (strcmp(s, "key") == 0) *out = BK_PORT_KEY;
    else return 0;
    return 1;
}

static int patch_ports(bk_library *lib, bk_patch_builder *b, const bk_json *list, int output, const char *path) {
    if (list && bk_json_type_of(list) != BK_JSON_ARRAY) return bkl_fail(lib, path, "must be a list");
    for (int i = 0; i < bk_json_size(list); i++) {
        const bk_json *p = bk_json_at(list, i);
        char p2[320];
        snprintf(p2, sizeof(p2), "%s.%d", path, i);
        int r;
        if (bk_json_string(p, NULL)) {
            const char *id = bk_json_string(p, "");
            r = output ? bk_patch_add_output(b, id, id) : bk_patch_add_input(b, id, id);
        } else {
            static const char *const keys[] = { "id", "name", "kind", "min", "max", "unit", "description", NULL };
            bkl_check_keys(lib, p, p2, keys);
            bk_port_info info;
            memset(&info, 0, sizeof(info));
            info.id = bk_json_string(bk_json_get(p, "id"), NULL);
            if (!info.id) return bkl_fail(lib, p2, "a port needs an 'id'");
            info.name = bk_json_string(bk_json_get(p, "name"), info.id);
            info.unit = bk_json_string(bk_json_get(p, "unit"), "");
            info.description = bk_json_string(bk_json_get(p, "description"), "");
            if (!port_kind(bk_json_string(bk_json_get(p, "kind"), NULL), &info.kind))
                return bkl_fail(lib, p2, "'kind' must be audio, control or key");
            double lo, hi;
            int bipolar_default = info.kind != BK_PORT_CONTROL;
            if (!bkl_num_field(lib, p, "min", bipolar_default ? -1.0 : 0.0, &lo, p2) ||
                !bkl_num_field(lib, p, "max", 1.0, &hi, p2))
                return 0;
            info.min = (float)lo;
            info.max = (float)hi;
            r = bk_patch_add_port(b, output, &info);
        }
        if (r < 0) return bkl_fail(lib, p2, "%s", bk_patch_error(b));
    }
    return 1;
}

static const bk_unit_class *build_patch(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                        const char *path) {
    bkl_check_keys(lib, item, path, k_patch_keys);
    patch_ctx pc;
    memset(&pc, 0, sizeof(pc));
    pc.nodes = bk_json_get(item, "nodes");
    pc.inputs = bk_json_get(item, "inputs");
    pc.outputs = bk_json_get(item, "outputs");
    char p2[320], p3[400];
    if (bk_json_type_of(pc.nodes) != BK_JSON_OBJECT) return bkl_fail(lib, path, "'nodes' must be an object"), NULL;
    if (bk_json_size(pc.nodes) > 256) return bkl_fail(lib, path, "too many nodes"), NULL;
    /* resolve node classes first (may build other items) */
    for (int k = 0; k < bk_json_size(pc.nodes); k++) {
        const bk_json *nd = bk_json_at(pc.nodes, k);
        snprintf(p2, sizeof(p2), "%s.nodes.%s", path, bk_json_key(pc.nodes, k));
        if (!bkl_valid_name(bk_json_key(pc.nodes, k)) || strcmp(bk_json_key(pc.nodes, k), "patch") == 0)
            return bkl_fail(lib, p2, "node names are letters, digits, '_' and '-' (and not \"patch\")"), NULL;
        if (bk_json_type_of(nd) == BK_JSON_STRING) {
            pc.cls[k] = unit_ref(lib, nd, p2);
        } else {
            bkl_check_keys(lib, nd, p2, k_node_keys);
            snprintf(p3, sizeof(p3), "%s.unit", p2);
            pc.cls[k] = unit_ref(lib, bk_json_get(nd, "unit"), p3);
        }
        if (!pc.cls[k]) return NULL;
    }
    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    bk_patch_builder *b = bk_patch_builder_new(name, display);
    if (!b) return bkl_fail(lib, path, "out of memory"), NULL;
#define PFAIL(p, ...) do { bkl_fail(lib, p, __VA_ARGS__); bk_patch_builder_free(b); return NULL; } while (0)
    const char *cat = bk_json_string(bk_json_get(item, "category"), NULL);
    const char *desc = bk_json_string(bk_json_get(item, "description"), NULL);
    if (cat || desc) bk_patch_describe(b, cat ? cat : "patch", desc ? desc : "");
    const char *refs = bk_json_string(bk_json_get(item, "references"), NULL);
    if (refs) bk_patch_set_references(b, refs);
    for (int k = 0; k < bk_json_size(pc.nodes); k++) {
        const bk_json *nd = bk_json_at(pc.nodes, k);
        snprintf(p2, sizeof(p2), "%s.nodes.%s", path, bk_json_key(pc.nodes, k));
        if (bk_patch_add(b, pc.cls[k], bk_json_key(pc.nodes, k)) != k) PFAIL(p2, "%s", bk_patch_error(b));
        const bk_json *params = bk_json_get(nd, "params");
        snprintf(p3, sizeof(p3), "%s.params", p2);
        for (int i = 0; i < bk_json_size(params); i++) {
            int pi = bkl_param_index(lib, pc.cls[k], bk_json_key(params, i), pc.cls[k]->id, p3);
            float v;
            if (pi < 0 || !bkl_param_value(lib, &pc.cls[k]->params[pi], bk_json_at(params, i), &v, p3)) {
                bk_patch_builder_free(b);
                return NULL;
            }
            bk_patch_set(b, k, pi, v);
        }
        const bk_json *notes = bk_json_get(nd, "notes");
        if (notes && bk_patch_route_notes(b, k, bk_json_boolean(notes, 1)) != BK_OK) PFAIL(p2, "%s", bk_patch_error(b));
        const bk_json *z = bk_json_get(nd, "zone");
        if (z) {
            snprintf(p3, sizeof(p3), "%s.zone", p2);
            bkl_check_keys(lib, z, p3, k_zone_keys);
            bk_note_zone zone = BK_NOTE_ZONE_ALL;
            double v[9];
            const float defs[9] = { zone.key_lo, zone.key_hi, zone.vel_lo, zone.vel_hi, zone.key_fade, zone.vel_fade,
                                    zone.transpose, zone.detune, zone.delay };
            for (int i = 0; i < 9; i++)
                if (!bkl_num_field(lib, z, k_zone_keys[i], defs[i], &v[i], p3)) { bk_patch_builder_free(b); return NULL; }
            zone = (bk_note_zone){ (float)v[0], (float)v[1], (float)v[2], (float)v[3], (float)v[4], (float)v[5],
                                   (float)v[6], (float)v[7], (float)v[8] };
            if (bk_patch_note_zone(b, k, &zone) != BK_OK) PFAIL(p3, "%s", bk_patch_error(b));
        }
    }
    snprintf(p2, sizeof(p2), "%s.inputs", path);
    if (!patch_ports(lib, b, pc.inputs, 0, p2)) { bk_patch_builder_free(b); return NULL; }
    snprintf(p2, sizeof(p2), "%s.outputs", path);
    if (!patch_ports(lib, b, pc.outputs, 1, p2)) { bk_patch_builder_free(b); return NULL; }
    const bk_json *wires = bk_json_get(item, "wires");
    for (int i = 0; i < bk_json_size(wires); i++) {
        const bk_json *w = bk_json_at(wires, i);
        snprintf(p2, sizeof(p2), "%s.wires.%d", path, i);
        int sn, so, dn, di;
        if (bk_json_size(w) != 2) PFAIL(p2, "a wire is [\"from.port\", \"to.port\"]");
        if (!port_ref(lib, &pc, bk_json_string(bk_json_at(w, 0), NULL), 1, &sn, &so, p2) ||
            !port_ref(lib, &pc, bk_json_string(bk_json_at(w, 1), NULL), 0, &dn, &di, p2)) {
            bk_patch_builder_free(b);
            return NULL;
        }
        if (bk_patch_connect(b, sn, so, dn, di) != BK_OK) PFAIL(p2, "%s", bk_patch_error(b));
    }
    const bk_json *mods = bk_json_get(item, "mods");
    for (int i = 0; i < bk_json_size(mods); i++) {
        const bk_json *m = bk_json_at(mods, i);
        snprintf(p2, sizeof(p2), "%s.mods.%d", path, i);
        int sn, so, dn, dp;
        if (bk_json_size(m) != 3 || !bkl_is_number(bk_json_at(m, 2)))
            PFAIL(p2, "a modulation is [\"from.port\", \"node.param\", depth]");
        if (!port_ref(lib, &pc, bk_json_string(bk_json_at(m, 0), NULL), 1, &sn, &so, p2) ||
            !param_ref(lib, &pc, bk_json_string(bk_json_at(m, 1), NULL), &dn, &dp, p2)) {
            bk_patch_builder_free(b);
            return NULL;
        }
        if (bk_patch_modulate(b, sn, so, dn, dp, (float)bk_json_number(bk_json_at(m, 2), 0)) != BK_OK)
            PFAIL(p2, "%s", bk_patch_error(b));
    }
    const bk_json *exposed = bk_json_get(item, "params");
    for (int i = 0; i < bk_json_size(exposed); i++) {
        const bk_json *x = bk_json_at(exposed, i);
        static const char *const keys[] = { "id", "name", "param", "also", NULL };
        snprintf(p2, sizeof(p2), "%s.params.%d", path, i);
        bkl_check_keys(lib, x, p2, keys);
        const char *id = bk_json_string(bk_json_get(x, "id"), NULL);
        int n, p;
        if (!id) PFAIL(p2, "an exposed param needs an 'id'");
        if (!param_ref(lib, &pc, bk_json_string(bk_json_get(x, "param"), NULL), &n, &p, p2)) { bk_patch_builder_free(b); return NULL; }
        int ex = bk_patch_expose(b, id, bk_json_string(bk_json_get(x, "name"), id), n, p);
        if (ex < 0) PFAIL(p2, "%s", bk_patch_error(b));
        const bk_json *also = bk_json_get(x, "also");
        for (int j = 0; j < bk_json_size(also); j++) {
            const bk_json *a = bk_json_at(also, j);
            snprintf(p3, sizeof(p3), "%s.also.%d", p2, j);
            if (bk_json_size(a) != 3 || !bkl_is_number(bk_json_at(a, 1)) || !bkl_is_number(bk_json_at(a, 2)))
                PFAIL(p3, "an also is [\"node.param\", from, to]");
            if (!param_ref(lib, &pc, bk_json_string(bk_json_at(a, 0), NULL), &n, &p, p3)) { bk_patch_builder_free(b); return NULL; }
            if (bk_patch_expose_also(b, ex, n, p, (float)bk_json_number(bk_json_at(a, 1), 0),
                                     (float)bk_json_number(bk_json_at(a, 2), 1)) != BK_OK)
                PFAIL(p3, "%s", bk_patch_error(b));
        }
    }
#undef PFAIL
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) {
        bkl_fail(lib, path, "%s", bk_patch_error(b));
        bk_patch_builder_free(b);
        return NULL;
    }
    if (!bkl_own(e, c, free_patch)) return bkl_fail(lib, path, "out of memory"), NULL;
    return c;
}

/* ── mixer ────────────────────────────────────────────────────────── */

static const char *const k_mixer_keys[] = { "kind", "name", "strips", NULL };
static const char *const k_strip_keys[] = { "source", "input", "bus", "to", "params", "expose", "inserts", "sends",
                                            "trim", "polarity", "pan", "level", "mute", "solo", NULL };
static const char *const k_insert_keys[] = { "unit", "params", "expose", "key", "key_pre", NULL };
static const char *const k_controls[BK_MIXER_NUM_CONTROLS] = { "trim", "polarity", "pan", "level", "mute", "solo" };

int bkl_strip_of(const entry_t *e, const char *name) {
    for (int i = 0; i < e->nstrips; i++)
        if (strcmp(e->strips[i], name) == 0) return i;
    return -1;
}

static int name_strip(entry_t *e, int index, const char *name) {
    if (index >= e->nstrips) {
        char **n = (char **)realloc(e->strips, (size_t)(index + 1) * sizeof(char *));
        if (!n) return 0;
        for (int i = e->nstrips; i <= index; i++) n[i] = NULL;
        e->strips = n;
        e->nstrips = index + 1;
    }
    free(e->strips[index]);
    e->strips[index] = bkl_dup_str(name);
    return e->strips[index] != NULL;
}

static const bk_unit_class *build_mixer(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                        const char *path) {
    bkl_check_keys(lib, item, path, k_mixer_keys);
    const bk_json *strips = bk_json_get(item, "strips");
    char p2[320], p3[400], p4[480];
    if (strips && bk_json_type_of(strips) != BK_JSON_OBJECT) return bkl_fail(lib, path, "'strips' must be an object"), NULL;
    const int ns = bk_json_size(strips);
    /* sources first: they may build other items */
    const bk_unit_class *src[256] = { NULL };
    if (ns > 256) return bkl_fail(lib, path, "too many strips"), NULL;
    for (int i = 0; i < ns; i++) {
        const bk_json *st = bk_json_at(strips, i);
        snprintf(p2, sizeof(p2), "%s.strips.%s", path, bk_json_key(strips, i));
        bkl_check_keys(lib, st, p2, k_strip_keys);
        if (bk_json_get(st, "source")) {
            snprintf(p3, sizeof(p3), "%s.source", p2);
            if (!(src[i] = unit_ref(lib, bk_json_get(st, "source"), p3))) return NULL;
        }
        const bk_json *ins = bk_json_get(st, "inserts");
        for (int j = 0; j < bk_json_size(ins); j++) {
            snprintf(p3, sizeof(p3), "%s.inserts.%s.unit", p2, bk_json_key(ins, j));
            if (!unit_ref(lib, bk_json_get(bk_json_at(ins, j), "unit"), p3)) return NULL;
        }
    }
    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    bk_mixer_builder *b = bk_mixer_builder_new(name, display);
    if (!b) return bkl_fail(lib, path, "out of memory"), NULL;
#define MFAIL(p, ...) do { bkl_fail(lib, p, __VA_ARGS__); bk_mixer_builder_free(b); return NULL; } while (0)
    int index[256];
    for (int i = 0; i < ns; i++) index[i] = strcmp(bk_json_key(strips, i), "master") == 0 ? BK_MIXER_MASTER : -1;
    if (!name_strip(e, 0, "master")) MFAIL(path, "out of memory");
    /* buses, each after the bus it feeds */
    for (int placed = 1; placed;) {
        placed = 0;
        for (int i = 0; i < ns; i++) {
            const bk_json *st = bk_json_at(strips, i);
            if (index[i] >= 0 || bk_json_get(st, "source") || bk_json_get(st, "input")) continue;
            const char *to = bk_json_string(bk_json_get(st, "to"), "master");
            int parent = bkl_strip_of(e, to);
            if (parent < 0) continue;
            snprintf(p2, sizeof(p2), "%s.strips.%s", path, bk_json_key(strips, i));
            index[i] = bk_mixer_add_bus(b, bk_json_key(strips, i), parent);
            if (index[i] < 0) MFAIL(p2, "%s", bk_mixer_error(b));
            if (!name_strip(e, index[i], bk_json_key(strips, i))) MFAIL(path, "out of memory");
            placed = 1;
        }
    }
    for (int i = 0; i < ns; i++) {
        const bk_json *st = bk_json_at(strips, i);
        if (index[i] >= 0) continue;
        snprintf(p2, sizeof(p2), "%s.strips.%s", path, bk_json_key(strips, i));
        const char *to = bk_json_string(bk_json_get(st, "to"), "master");
        int parent = bkl_strip_of(e, to);
        if (parent < 0) MFAIL(p2, "'to': no bus '%s'%s", to, src[i] || bk_json_get(st, "input") ? "" : " (or the buses feed each other)");
        if (src[i]) {
            index[i] = bk_mixer_add_source(b, bk_json_key(strips, i), src[i], parent);
        } else {
            double ch;
            if (!bkl_num_field(lib, st, "input", 2.0, &ch, p2)) { bk_mixer_builder_free(b); return NULL; }
            index[i] = bk_mixer_add_input(b, bk_json_key(strips, i), (int)ch, parent);
        }
        if (index[i] < 0) MFAIL(p2, "%s", bk_mixer_error(b));
        if (!name_strip(e, index[i], bk_json_key(strips, i))) MFAIL(path, "out of memory");
    }
    /* each strip's settings, inserts and sends */
    int keyed_insert[256], keyed_strip[256], nkeyed = 0;
    int key_pre[256];
    for (int i = 0; i < ns; i++) {
        const bk_json *st = bk_json_at(strips, i);
        snprintf(p2, sizeof(p2), "%s.strips.%s", path, bk_json_key(strips, i));
        for (int c = 0; c < BK_MIXER_NUM_CONTROLS; c++) {
            const bk_json *v = bk_json_get(st, k_controls[c]);
            if (!v) continue;
            double x = bk_json_type_of(v) == BK_JSON_BOOL ? (double)bk_json_boolean(v, 0) : bk_json_number(v, NAN);
            if (!isfinite(x)) MFAIL(p2, "'%s' must be a number%s", k_controls[c], c == 1 || c >= 4 ? " or true / false" : "");
            if (bk_mixer_set(b, index[i], (bk_mixer_control)c, (float)x) != BK_OK) MFAIL(p2, "%s", bk_mixer_error(b));
        }
        const bk_json *params = bk_json_get(st, "params");
        if (params && !src[i]) MFAIL(p2, "'params' are for a source's unit");
        snprintf(p3, sizeof(p3), "%s.params", p2);
        for (int j = 0; j < bk_json_size(params); j++) {
            int pi = bkl_param_index(lib, src[i], bk_json_key(params, j), src[i]->id, p3);
            float v;
            if (pi < 0 || !bkl_param_value(lib, &src[i]->params[pi], bk_json_at(params, j), &v, p3)) { bk_mixer_builder_free(b); return NULL; }
            if (bk_mixer_source_set(b, index[i], pi, v) != BK_OK) MFAIL(p3, "%s", bk_mixer_error(b));
        }
        const bk_json *expose = bk_json_get(st, "expose");
        if (expose && !src[i]) MFAIL(p2, "'expose' is for a source's unit");
        snprintf(p3, sizeof(p3), "%s.expose", p2);
        for (int j = 0; j < bk_json_size(expose); j++) {
            int pi = bkl_param_index(lib, src[i], bk_json_string(bk_json_at(expose, j), ""), src[i]->id, p3);
            if (pi < 0) { bk_mixer_builder_free(b); return NULL; }
            if (bk_mixer_expose_source(b, index[i], pi) != BK_OK) MFAIL(p3, "%s", bk_mixer_error(b));
        }
        const bk_json *ins = bk_json_get(st, "inserts");
        for (int j = 0; j < bk_json_size(ins); j++) {
            const bk_json *in = bk_json_at(ins, j);
            snprintf(p3, sizeof(p3), "%s.inserts.%s", p2, bk_json_key(ins, j));
            bkl_check_keys(lib, in, p3, k_insert_keys);
            const bk_unit_class *ic = unit_ref(lib, bk_json_get(in, "unit"), p3);
            if (!ic) { bk_mixer_builder_free(b); return NULL; }
            int h = bk_mixer_insert(b, index[i], ic, bk_json_key(ins, j));
            if (h < 0) MFAIL(p3, "%s", bk_mixer_error(b));
            const bk_json *ip = bk_json_get(in, "params");
            snprintf(p4, sizeof(p4), "%s.params", p3);
            for (int q = 0; q < bk_json_size(ip); q++) {
                int pi = bkl_param_index(lib, ic, bk_json_key(ip, q), ic->id, p4);
                float v;
                if (pi < 0 || !bkl_param_value(lib, &ic->params[pi], bk_json_at(ip, q), &v, p4)) { bk_mixer_builder_free(b); return NULL; }
                if (bk_mixer_insert_set(b, h, pi, v) != BK_OK) MFAIL(p4, "%s", bk_mixer_error(b));
            }
            const bk_json *ix = bk_json_get(in, "expose");
            snprintf(p4, sizeof(p4), "%s.expose", p3);
            for (int q = 0; q < bk_json_size(ix); q++) {
                int pi = bkl_param_index(lib, ic, bk_json_string(bk_json_at(ix, q), ""), ic->id, p4);
                if (pi < 0) { bk_mixer_builder_free(b); return NULL; }
                if (bk_mixer_expose_insert(b, h, pi) != BK_OK) MFAIL(p4, "%s", bk_mixer_error(b));
            }
            const bk_json *key = bk_json_get(in, "key");
            if (key) {
                int ks = bkl_strip_of(e, bk_json_string(key, ""));
                if (ks < 0) MFAIL(p3, "'key': no strip '%s'", bk_json_string(key, ""));
                int pre;
                if (!bkl_bool_field(lib, in, "key_pre", 0, &pre, p3)) { bk_mixer_builder_free(b); return NULL; }
                if (nkeyed >= 256) MFAIL(p3, "too many sidechains");
                keyed_insert[nkeyed] = h;
                keyed_strip[nkeyed] = ks;
                key_pre[nkeyed++] = pre;
            }
        }
    }
    for (int i = 0; i < ns; i++) {   /* sends, once every bus exists */
        const bk_json *sends = bk_json_get(bk_json_at(strips, i), "sends");
        for (int j = 0; j < bk_json_size(sends); j++) {
            const bk_json *sd = bk_json_at(sends, j);
            snprintf(p3, sizeof(p3), "%s.strips.%s.sends.%s", path, bk_json_key(strips, i), bk_json_key(sends, j));
            int bus = bkl_strip_of(e, bk_json_key(sends, j));
            if (bus < 0) MFAIL(p3, "no bus '%s'", bk_json_key(sends, j));
            double level = bk_json_number(sd, NAN);
            int pre = 0;
            if (bk_json_type_of(sd) == BK_JSON_OBJECT) {
                static const char *const keys[] = { "level", "pre", NULL };
                bkl_check_keys(lib, sd, p3, keys);
                if (!bkl_num_field(lib, sd, "level", 0.0, &level, p3) || !bkl_bool_field(lib, sd, "pre", 0, &pre, p3)) {
                    bk_mixer_builder_free(b);
                    return NULL;
                }
            }
            if (!isfinite(level)) MFAIL(p3, "a send is a level in dB, or { \"level\": dB, \"pre\": true }");
            if (bk_mixer_send(b, index[i], bus, (float)level, pre) != BK_OK) MFAIL(p3, "%s", bk_mixer_error(b));
        }
    }
    for (int k = 0; k < nkeyed; k++)
        if (bk_mixer_sidechain(b, keyed_insert[k], keyed_strip[k], key_pre[k]) != BK_OK)
            MFAIL(path, "sidechain: %s", bk_mixer_error(b));
#undef MFAIL
    const bk_unit_class *c = bk_mixer_build(b);
    if (!c) {
        bkl_fail(lib, path, "%s", bk_mixer_error(b));
        bk_mixer_builder_free(b);
        return NULL;
    }
    if (!bkl_own(e, c, free_mixer)) return bkl_fail(lib, path, "out of memory"), NULL;
    return c;
}

/* ── sfx ──────────────────────────────────────────────────────────── */

static const char *const k_sfx_keys[] = { "kind", "name", "voices", "effects", NULL };
static const char *const k_effect_keys[] = { "voice", "recipe", "key", "level", "max_instances", "cooldown", "priority",
                                             "pitch_spread", "level_spread", "length", "tail", "spatial", "musical",
                                             NULL };

static const bk_unit_class *build_sfx(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                      const char *path) {
    bkl_check_keys(lib, item, path, k_sfx_keys);
    const bk_json *fx = bk_json_get(item, "effects");
    char p2[320], p3[400];
    double voices;
    if (!bkl_num_field(lib, item, "voices", 24.0, &voices, path)) return NULL;
    if (voices < 1 || voices > BK_SFX_MAX_VOICES) return bkl_fail(lib, path, "'voices' must be 1 .. %d", BK_SFX_MAX_VOICES), NULL;
    const char *display = bk_json_string(bk_json_get(item, "name"), name);
    bk_sfx_builder *b = bk_sfx_builder_new(name, display, (int)voices);
    if (!b) return bkl_fail(lib, path, "out of memory"), NULL;
    for (int i = 0; i < bk_json_size(fx); i++) {
        const bk_json *d = bk_json_at(fx, i);
        snprintf(p2, sizeof(p2), "%s.effects.%s", path, bk_json_key(fx, i));
        bkl_check_keys(lib, d, p2, k_effect_keys);
        bk_sfx_def def = BK_SFX_DEF_DEFAULT;
        const char *recipe = bk_json_string(bk_json_get(d, "recipe"), NULL);
        if (recipe) {
            int r = 0;
            while (r < BK_SFX_NUM_RECIPES && strcmp(recipe, bk_sfx_recipe_name((bk_sfx_recipe)r)) != 0) r++;
            if (r == BK_SFX_NUM_RECIPES) { bkl_fail(lib, p2, "no recipe '%s'", recipe); bk_sfx_builder_free(b); return NULL; }
            const bk_unit_class *v = bk_sfx_recipe_build((bk_sfx_recipe)r);
            if (!v || !bkl_own(e, v, free_recipe)) { bkl_fail(lib, p2, "out of memory"); bk_sfx_builder_free(b); return NULL; }
            def = bk_sfx_recipe_def((bk_sfx_recipe)r, v);
        }
        if (bk_json_get(d, "voice")) {
            snprintf(p3, sizeof(p3), "%s.voice", p2);
            if (!(def.voice = unit_ref(lib, bk_json_get(d, "voice"), p3))) { bk_sfx_builder_free(b); return NULL; }
        }
        if (!def.voice) { bkl_fail(lib, p2, "an effect needs a 'voice' or a 'recipe'"); bk_sfx_builder_free(b); return NULL; }
        double key, level, inst, cool, prio, ps, ls, len, tail;
        int spatial, musical;
        if (!bkl_num_field(lib, d, "key", def.key, &key, p2) || !bkl_num_field(lib, d, "level", def.level, &level, p2) ||
            !bkl_num_field(lib, d, "max_instances", def.max_instances, &inst, p2) ||
            !bkl_num_field(lib, d, "cooldown", def.cooldown, &cool, p2) ||
            !bkl_num_field(lib, d, "priority", def.priority, &prio, p2) ||
            !bkl_num_field(lib, d, "pitch_spread", def.pitch_spread, &ps, p2) ||
            !bkl_num_field(lib, d, "level_spread", def.level_spread, &ls, p2) ||
            !bkl_num_field(lib, d, "length", def.length, &len, p2) || !bkl_num_field(lib, d, "tail", def.tail, &tail, p2) ||
            !bkl_bool_field(lib, d, "spatial", def.spatial, &spatial, p2) ||
            !bkl_bool_field(lib, d, "musical", def.musical, &musical, p2)) {
            bk_sfx_builder_free(b);
            return NULL;
        }
        def.key = (float)key; def.level = (float)level; def.max_instances = (int)inst; def.cooldown = (float)cool;
        def.priority = (int)prio; def.pitch_spread = (float)ps; def.level_spread = (float)ls; def.length = (float)len;
        def.tail = (float)tail; def.spatial = spatial; def.musical = musical;
        if (bk_sfx_add(b, bk_json_key(fx, i), &def) < 0) {
            bkl_fail(lib, p2, "%s", bk_sfx_error(b));
            bk_sfx_builder_free(b);
            return NULL;
        }
    }
    const bk_unit_class *c = bk_sfx_build(b);
    if (!c) {
        bkl_fail(lib, path, "%s", bk_sfx_error(b));
        bk_sfx_builder_free(b);
        return NULL;
    }
    if (!bkl_own(e, c, free_sfx)) return bkl_fail(lib, path, "out of memory"), NULL;
    return c;
}

/* ── Items to classes ─────────────────────────────────────────────── */

const char *bkl_kind_of(const bk_json *item) { return bk_json_string(bk_json_get(item, "kind"), ""); }

const bk_unit_class *bkl_item_class(bk_library *lib, const char *name) {
    entry_t *hit = bkl_cached(lib, name);
    if (hit) return hit->cls;
    const bk_json *item = bk_library_item(lib, name);
    char path[256];
    snprintf(path, sizeof(path), "items.%s", name);
    if (!item) return bkl_fail(lib, "items", "no item '%s'", name), NULL;
    if (!bkl_valid_name(name)) return bkl_fail(lib, path, "item names are letters, digits, '_' and '-'"), NULL;
    for (int i = 0; i < lib->depth; i++)
        if (strcmp(lib->building[i], name) == 0) return bkl_fail(lib, path, "uses itself (through '%s')", lib->building[lib->depth - 1]), NULL;
    if (lib->depth >= 64) return bkl_fail(lib, path, "items nest too deeply"), NULL;
    const char *kind = bkl_kind_of(item);
    typedef const bk_unit_class *(*builder)(bk_library *, entry_t *, const bk_json *, const char *, const char *);
    builder f = NULL;
    if (strcmp(kind, "unit") == 0) f = build_unit;
    else if (strcmp(kind, "preset") == 0) f = build_preset;
    else if (strcmp(kind, "sampler") == 0) f = build_sampler;
    else if (strcmp(kind, "patch") == 0) f = build_patch;
    else if (strcmp(kind, "poly") == 0) f = build_poly;
    else if (strcmp(kind, "mixer") == 0) f = build_mixer;
    else if (strcmp(kind, "sfx") == 0) f = build_sfx;
    else if (strcmp(kind, "synth") == 0) f = bkl_build_synth;
    else if (strcmp(kind, "sequence") == 0 || strcmp(kind, "engine") == 0 || strcmp(kind, "score") == 0)
        return bkl_fail(lib, path, "a %s isn't a unit", kind), NULL;
    else
        return bkl_fail(lib, path, "unknown kind '%s'", kind), NULL;
    entry_t e;
    memset(&e, 0, sizeof(e));
    lib->building[lib->depth++] = (char *)name;
    const bk_unit_class *c = f(lib, &e, item, name, path);
    lib->depth--;
    if (!c) { entry_free(&e); return NULL; }
    e.cls = c;
    e.name = bkl_dup_str(name);
    if (!e.name) { entry_free(&e); return bkl_fail(lib, path, "out of memory"), NULL; }
    return add_entry(lib, &e) ? c : (bkl_fail(lib, path, "out of memory"), NULL);
}

const bk_unit_class *bk_library_class(bk_library *lib, const char *name) {
    if (!lib || !name) return NULL;
    lib->error[0] = 0;
    lib->depth = 0;
    return bkl_item_class(lib, name);
}

/* ── Sequences ────────────────────────────────────────────────────── */

static const char *const k_seq_keys[] = { "kind", "length", "mixer", "notes", "lanes", "harmony", NULL };

/* Event target by name (a strip of `mix`) or number. */
int bkl_target_of(bk_library *lib, const bk_json *v, const entry_t *mix, const char *path, int *out) {
    if (!v) { *out = 0; return 1; }
    if (bkl_is_number(v)) { *out = (int)bk_json_number(v, 0); return 1; }
    const char *s = bk_json_string(v, NULL);
    if (!s) return bkl_fail(lib, path, "a target is a strip name or a number");
    if (!mix) return bkl_fail(lib, path, "target '%s' needs the sequence's \"mixer\"", s);
    int i = bkl_strip_of(mix, s);
    if (i < 0) return bkl_fail(lib, path, "no strip '%s'", s);
    *out = i;
    return 1;
}

int bkl_pitch_class(const bk_json *v, int *out) {
    if (bkl_is_number(v)) { *out = (((int)bk_json_number(v, 0) % 12) + 12) % 12; return 1; }
    const char *s = bk_json_string(v, NULL);
    static const char letters[] = "CDEFGAB";
    static const int base[] = { 0, 2, 4, 5, 7, 9, 11 };
    if (!s || !*s) return 0;
    const char *l = strchr(letters, toupper((unsigned char)s[0]));
    if (!l) return 0;
    int pc = base[l - letters];
    for (s++; *s; s++) {
        if (*s == '#') pc++;
        else if (*s == 'b') pc--;
        else return 0;
    }
    *out = ((pc % 12) + 12) % 12;
    return 1;
}

int bkl_scale_of(const bk_json *v, int *out) {
    if (bkl_is_number(v)) { *out = (int)bk_json_number(v, 0); return *out >= 0 && *out < BK_SCALE_COUNT; }
    const char *s = bk_json_string(v, NULL);
    for (int i = 0; s && i < BK_SCALE_COUNT; i++)
        if (bkl_str_eq_ci(s, bk_scale_name((bk_scale)i))) { *out = i; return 1; }
    return 0;
}

int bkl_mixer_of(bk_library *lib, const bk_json *item, const char *path, const char **mixer,
                 const entry_t **mix) {
    char p2[320];
    *mixer = bk_json_string(bk_json_get(item, "mixer"), NULL);
    *mix = NULL;
    if (!*mixer) return 1;
    snprintf(p2, sizeof(p2), "%s.mixer", path);
    const bk_json *m = bk_library_item(lib, *mixer);
    if (!m || strcmp(bkl_kind_of(m), "mixer") != 0) return bkl_fail(lib, p2, "no mixer item '%s'", *mixer);
    if (!bkl_item_class(lib, *mixer)) return 0;
    *mix = bkl_cached(lib, *mixer);
    return 1;
}

int bkl_lane(bk_library *lib, bk_sequence *s, const bk_json *obj, const char *mixer, const entry_t *mix,
             const char *path) {
    int target, param;
    if (!bkl_target_of(lib, bk_json_get(obj, "target"), mix, path, &target)) return -1;
    const bk_json *pv = bk_json_get(obj, "param");
    if (bkl_is_number(pv)) {
        param = (int)bk_json_number(pv, 0);
    } else {
        const char *pid = bk_json_string(pv, NULL);
        if (!pid) return bkl_fail(lib, path, "'param' is a param id or index") - 1;
        if (!mix) return bkl_fail(lib, path, "param '%s' needs a \"mixer\"", pid) - 1;
        const bk_unit_class *mc = bkl_item_class(lib, mixer);
        const bk_unit_class *tc = target == 0 ? mc : bk_mixer_source_class(mc, target);
        if (!tc) return bkl_fail(lib, path, "strip %d has no unit to automate", target) - 1;
        if ((param = bkl_param_index(lib, tc, pid, target == 0 ? mixer : tc->id, path)) < 0) return -1;
    }
    int lane = bk_sequence_lane(s, target, param);
    if (lane < 0) return bkl_fail(lib, path, "too many lanes") - 1;
    return lane;
}

static int sequence_into(bk_library *lib, bk_sequence *s, const bk_json *item, const char *path) {
    char p2[320], p3[400];
    const entry_t *mix = NULL;
    const char *mixer = NULL;
    if (!bkl_mixer_of(lib, item, path, &mixer, &mix)) return 0;
    const bk_json *notes = bk_json_get(item, "notes");
    for (int i = 0; i < bk_json_size(notes); i++) {
        const bk_json *n = bk_json_at(notes, i);
        snprintf(p2, sizeof(p2), "%s.notes.%d", path, i);
        int sz = bk_json_size(n), target;
        if (bk_json_type_of(n) != BK_JSON_ARRAY || sz < 4 || sz > 5 || !bkl_is_number(bk_json_at(n, 0)) ||
            !bkl_is_number(bk_json_at(n, 1)) || !bkl_is_number(bk_json_at(n, 2)) || !bkl_is_number(bk_json_at(n, 3)))
            return bkl_fail(lib, p2, "a note is [start, length, key, velocity, target]");
        if (!bkl_target_of(lib, bk_json_at(n, 4), mix, p2, &target)) return 0;
        bk_status st = bk_sequence_add_note(s, bk_json_number(bk_json_at(n, 0), 0), bk_json_number(bk_json_at(n, 1), 0),
                                            (float)bk_json_number(bk_json_at(n, 2), 0),
                                            (float)bk_json_number(bk_json_at(n, 3), 0), target);
        if (st != BK_OK) return bkl_fail(lib, p2, "not a valid note");
    }
    const bk_json *lanes = bk_json_get(item, "lanes");
    for (int i = 0; i < bk_json_size(lanes); i++) {
        const bk_json *l = bk_json_at(lanes, i);
        static const char *const keys[] = { "target", "param", "points", NULL };
        snprintf(p2, sizeof(p2), "%s.lanes.%d", path, i);
        bkl_check_keys(lib, l, p2, keys);
        int lane = bkl_lane(lib, s, l, mixer, mix, p2);
        if (lane < 0) return 0;
        const bk_json *pts = bk_json_get(l, "points");
        for (int j = 0; j < bk_json_size(pts); j++) {
            const bk_json *p = bk_json_at(pts, j);
            snprintf(p3, sizeof(p3), "%s.points.%d", p2, j);
            int sz = bk_json_size(p);
            if (sz < 2 || sz > 3 || !bkl_is_number(bk_json_at(p, 0)) || !bkl_is_number(bk_json_at(p, 1)))
                return bkl_fail(lib, p3, "a point is [beat, value, \"step\" | \"linear\" | \"smooth\"]");
            const char *cv = bk_json_string(bk_json_at(p, 2), "linear");
            bk_seq_curve curve = strcmp(cv, "step") == 0 ? BK_SEQ_STEP : strcmp(cv, "smooth") == 0 ? BK_SEQ_SMOOTH
                                 : BK_SEQ_LINEAR;
            if (strcmp(cv, "step") && strcmp(cv, "smooth") && strcmp(cv, "linear"))
                return bkl_fail(lib, p3, "curve '%s': step, linear or smooth", cv);
            if (bk_sequence_add_point(s, lane, bk_json_number(bk_json_at(p, 0), 0),
                                      (float)bk_json_number(bk_json_at(p, 1), 0), curve) != BK_OK)
                return bkl_fail(lib, p3, "not a valid point");
        }
    }
    const bk_json *harm = bk_json_get(item, "harmony");
    for (int i = 0; i < bk_json_size(harm); i++) {
        const bk_json *h = bk_json_at(harm, i);
        static const char *const keys[] = { "beat", "key", "scale", "chord", NULL };
        snprintf(p2, sizeof(p2), "%s.harmony.%d", path, i);
        bkl_check_keys(lib, h, p2, keys);
        bk_harmony hm;
        memset(&hm, 0, sizeof(hm));
        double beat;
        if (!bkl_num_field(lib, h, "beat", 0.0, &beat, p2)) return 0;
        if (bk_json_get(h, "key") && !bkl_pitch_class(bk_json_get(h, "key"), &hm.key))
            return bkl_fail(lib, p2, "'key' is a note name (\"F#\") or 0 .. 11");
        if (bk_json_get(h, "scale") && !bkl_scale_of(bk_json_get(h, "scale"), &hm.scale))
            return bkl_fail(lib, p2, "no scale '%s'", bk_json_string(bk_json_get(h, "scale"), "?"));
        const bk_json *ch = bk_json_get(h, "chord");
        for (int j = 0; j < bk_json_size(ch) && j < BK_HARMONY_MAX_CHORD; j++) {
            if (!bkl_is_number(bk_json_at(ch, j))) return bkl_fail(lib, p2, "'chord' is a list of notes");
            hm.chord[hm.chord_size++] = (int)bk_json_number(bk_json_at(ch, j), 0);
        }
        if (bk_sequence_add_harmony(s, beat, &hm) != BK_OK) return bkl_fail(lib, p2, "not a valid harmony marker");
    }
    return 1;
}

bk_sequence *bkl_sequence_of(bk_library *lib, const char *name) {
    const bk_json *item = bk_library_item(lib, name);
    char path[256];
    snprintf(path, sizeof(path), "items.%s", name);
    if (!item) return bkl_fail(lib, "items", "no item '%s'", name), NULL;
    if (strcmp(bkl_kind_of(item), "score") == 0) return bkl_compose(lib, name, 0);
    if (strcmp(bkl_kind_of(item), "sequence") != 0) return bkl_fail(lib, path, "not a sequence or score"), NULL;
    bkl_check_keys(lib, item, path, k_seq_keys);
    double len;
    if (!bkl_num_field(lib, item, "length", 16.0, &len, path)) return NULL;
    if (!(len > 0.0)) return bkl_fail(lib, path, "'length' must be > 0"), NULL;
    bk_sequence *s = bk_sequence_new(len);
    if (!s) return bkl_fail(lib, path, "out of memory"), NULL;
    if (!sequence_into(lib, s, item, path)) { bk_sequence_free(s); return NULL; }
    return s;
}

bk_sequence *bk_library_sequence(bk_library *lib, const char *name) {
    if (!lib || !name) return NULL;
    lib->error[0] = 0;
    lib->depth = 0;
    return bkl_sequence_of(lib, name);
}

/* ── Engines ──────────────────────────────────────────────────────── */

static const char *const k_engine_keys[] = { "kind", "root", "tempo", "signature", "players", "macros", "harmony",
                                             "play", NULL };
static const char *const k_player_keys[] = { "sequence", "score", "loop", "origin", NULL };
static const char *const k_map_keys[] = { "param", "strip", "density", "from", "to", "lo", "hi", "shape", NULL };

bk_engine *bk_library_engine(bk_library *lib, const char *name, float sample_rate) {
    if (!lib || !name) return NULL;
    lib->error[0] = 0;
    lib->depth = 0;
    const bk_json *item = bk_library_item(lib, name);
    char path[256], p2[320], p3[400];
    snprintf(path, sizeof(path), "items.%s", name);
    if (!item) return bkl_fail(lib, "items", "no item '%s'", name), NULL;
    if (strcmp(bkl_kind_of(item), "engine") != 0) return bkl_fail(lib, path, "not an engine"), NULL;
    bkl_check_keys(lib, item, path, k_engine_keys);
    const char *root = bk_json_string(bk_json_get(item, "root"), NULL);
    snprintf(p2, sizeof(p2), "%s.root", path);
    if (!root) return bkl_fail(lib, p2, "an engine needs a 'root' item"), NULL;
    const bk_unit_class *rc = bkl_item_class(lib, root);
    if (!rc) return NULL;
    const entry_t *mix = strcmp(bkl_kind_of(bk_library_item(lib, root)), "mixer") == 0 ? bkl_cached(lib, root) : NULL;
    double tempo;
    if (!bkl_num_field(lib, item, "tempo", 120.0, &tempo, path)) return NULL;
    if (!(tempo > 0.0)) return bkl_fail(lib, path, "'tempo' must be > 0"), NULL;
    const bk_json *sig = bk_json_get(item, "signature");
    if (sig && (bk_json_size(sig) != 2 || !bkl_is_number(bk_json_at(sig, 0)) || !bkl_is_number(bk_json_at(sig, 1))))
        return bkl_fail(lib, path, "'signature' is [beats per bar, beat unit]"), NULL;
    const bk_json *players = bk_json_get(item, "players"), *macros = bk_json_get(item, "macros");
    if (bk_json_size(players) > BK_ENGINE_MAX_PLAYERS) return bkl_fail(lib, path, "too many players"), NULL;
    if (bk_json_size(macros) > BK_ENGINE_MAX_MACROS) return bkl_fail(lib, path, "too many macros"), NULL;
    /* build every sequence before making the engine, so errors leave nothing behind */
    bk_sequence *start[BK_ENGINE_MAX_PLAYERS] = { NULL };
    for (int i = 0; i < bk_json_size(players); i++) {
        const bk_json *p = bk_json_at(players, i);
        snprintf(p2, sizeof(p2), "%s.players.%s", path, bk_json_key(players, i));
        bkl_check_keys(lib, p, p2, k_player_keys);
        const char *sq = bk_json_string(bk_json_get(p, "sequence"), NULL);
        if (sq && bk_json_get(p, "score")) {
            for (int j = 0; j < i; j++) bk_sequence_free(start[j]);
            return bkl_fail(lib, p2, "a player starts with a \"sequence\" or a \"score\", not both"), NULL;
        }
        if (sq && !(start[i] = bkl_sequence_of(lib, sq))) {
            char inner[512];
            snprintf(inner, sizeof(inner), "%s", lib->error);
            for (int j = 0; j < i; j++) bk_sequence_free(start[j]);
            return bkl_fail(lib, p2, "%s", inner), NULL;
        }
    }
    bk_engine *e = bk_engine_new(rc, sample_rate);
    if (!e) {
        for (int j = 0; j < BK_ENGINE_MAX_PLAYERS; j++) bk_sequence_free(start[j]);
        return bkl_fail(lib, path, "can't make an engine (out of memory?)"), NULL;
    }
#define EFAIL(p, ...) do { bkl_fail(lib, p, __VA_ARGS__); goto bad; } while (0)
    bk_engine_tempo(e, tempo, BK_NOW);
    if (sig) bk_engine_time_signature(e, (int)bk_json_number(bk_json_at(sig, 0), 4), (int)bk_json_number(bk_json_at(sig, 1), 4));
    for (int i = 0; i < bk_json_size(players); i++) {
        const bk_json *p = bk_json_at(players, i);
        snprintf(p2, sizeof(p2), "%s.players.%s", path, bk_json_key(players, i));
        int pl = bk_engine_add_player(e), loop;
        double origin;
        if (pl != i) EFAIL(p2, "can't add a player");
        if (!bkl_bool_field(lib, p, "loop", 1, &loop, p2) || !bkl_num_field(lib, p, "origin", 0.0, &origin, p2)) goto bad;
        if (!loop) bk_engine_player_loop(e, pl, 0);
        if (origin != 0.0) bk_engine_player_origin(e, pl, origin);
        if (start[i]) { bk_engine_queue(e, pl, start[i], BK_NOW); start[i] = NULL; }
    }
    bkl_follow_clear(lib, e);   /* a new engine where an old one was */
    for (int i = 0; i < bk_json_size(players); i++) {
        const bk_json *sc = bk_json_get(bk_json_at(players, i), "score");
        if (!sc) continue;
        snprintf(p2, sizeof(p2), "%s.players.%s.score", path, bk_json_key(players, i));
        if (!bk_json_string(sc, NULL)) EFAIL(p2, "'score' names a score item");
        if (!bk_library_play_score(lib, e, i, bk_json_string(sc, ""), BK_NOW)) goto bad;
    }
    const bk_json *hp = bk_json_get(item, "harmony");
    if (hp) {
        int pl = bk_json_type_of(hp) == BK_JSON_NULL ? -1 : bk_json_find(players, bk_json_string(hp, ""));
        if (pl < 0 && bk_json_type_of(hp) != BK_JSON_NULL) EFAIL(path, "'harmony': no player '%s'", bk_json_string(hp, "?"));
        bk_engine_harmony_player(e, pl);
    }
    for (int i = 0; i < bk_json_size(macros); i++) {
        const bk_json *m = bk_json_at(macros, i);
        static const char *const keys[] = { "value", "maps", NULL };
        snprintf(p2, sizeof(p2), "%s.macros.%s", path, bk_json_key(macros, i));
        bkl_check_keys(lib, m, p2, keys);
        double v0;
        if (!bkl_num_field(lib, m, "value", 0.0, &v0, p2)) goto bad;
        if (bk_engine_add_macro(e, (float)v0) != i) EFAIL(p2, "can't add a macro");
        const bk_json *maps = bk_json_get(m, "maps");
        for (int j = 0; j < bk_json_size(maps); j++) {
            const bk_json *mp = bk_json_at(maps, j);
            snprintf(p3, sizeof(p3), "%s.maps.%d", p2, j);
            bkl_check_keys(lib, mp, p3, k_map_keys);
            bk_macro_map map;
            memset(&map, 0, sizeof(map));
            double from, to, lo, hi;
            if (!bkl_num_field(lib, mp, "from", 0.0, &from, p3) || !bkl_num_field(lib, mp, "to", 1.0, &to, p3) ||
                !bkl_num_field(lib, mp, "lo", 0.0, &lo, p3) || !bkl_num_field(lib, mp, "hi", 1.0, &hi, p3))
                goto bad;
            map.from = (float)from; map.to = (float)to; map.lo = (float)lo; map.hi = (float)hi;
            const char *shape = bk_json_string(bk_json_get(mp, "shape"), "linear");
            if (strcmp(shape, "linear") == 0) map.shape = BK_MACRO_LINEAR;
            else if (strcmp(shape, "exp") == 0) map.shape = BK_MACRO_EXP;
            else if (strcmp(shape, "fade") == 0) map.shape = BK_MACRO_FADE;
            else EFAIL(p3, "shape '%s': linear, exp or fade", shape);
            const bk_json *dens = bk_json_get(mp, "density");
            if (dens) {
                map.kind = BK_MACRO_DENSITY;
                map.target = bk_json_find(players, bk_json_string(dens, ""));
                if (map.target < 0) EFAIL(p3, "'density': no player '%s'", bk_json_string(dens, "?"));
                const bk_json *st = bk_json_get(mp, "strip");
                if (!st) map.param = -1;
                else if (!bkl_target_of(lib, st, mix, p3, &map.param)) goto bad;
            } else {
                map.kind = BK_MACRO_PARAM;
                const bk_json *st = bk_json_get(mp, "strip");
                const char *pid = bk_json_string(bk_json_get(mp, "param"), NULL);
                if (!pid) EFAIL(p3, "a map needs a 'param' (or a 'density')");
                if (!bkl_target_of(lib, st, mix, p3, &map.target)) goto bad;
                const bk_unit_class *tc = map.target == 0 ? rc : mix ? bk_mixer_source_class(rc, map.target) : NULL;
                if (!tc) EFAIL(p3, "strip %d has no unit to control", map.target);
                if ((map.param = bkl_param_index(lib, tc, pid, map.target == 0 ? root : tc->id, p3)) < 0) goto bad;
            }
            if (bk_engine_macro_map(e, i, &map) != BK_OK) EFAIL(p3, "not a valid mapping (from <= to, within 0 .. 1)");
        }
    }
    int play;
    if (!bkl_bool_field(lib, item, "play", 0, &play, path)) goto bad;
    if (play) bk_engine_play(e, 1);
#undef EFAIL
    return e;
bad:
    for (int j = 0; j < BK_ENGINE_MAX_PLAYERS; j++) bk_sequence_free(start[j]);
    bkl_follow_clear(lib, e);
    bk_engine_free(e);
    return NULL;
}

/* ── The library ──────────────────────────────────────────────────── */

static bk_library *make(bk_json *doc, const bk_library_resolver *r) {
    bk_library *lib = (bk_library *)calloc(1, sizeof(*lib));
    if (!lib) { bk_json_free(doc); return NULL; }
    lib->doc = doc;
    if (r) lib->res = *r;
    return lib;
}

bk_library *bk_library_new(const bk_library_resolver *resolver) {
    bk_json *doc = bk_json_object();
    if (!doc || !bk_json_set_number(doc, "bekkr", BK_LIBRARY_VERSION) || !bk_json_set(doc, "items", bk_json_object())) {
        bk_json_free(doc);
        return NULL;
    }
    return make(doc, resolver);
}

bk_library *bk_library_load(const char *text, size_t len, const bk_library_resolver *resolver, bk_json_error *err) {
    bk_json *doc = bk_json_parse(text, len, err);
    if (!doc) return NULL;
    const char *why = NULL;
    double version = bk_json_number(bk_json_get(doc, "bekkr"), -1.0);
    if (bk_json_type_of(doc) != BK_JSON_OBJECT) why = "a library is an object";
    else if (version < 0) why = "not a bekkr library (no \"bekkr\": version)";
    else if (version > BK_LIBRARY_VERSION) why = "made by a newer version of bekkr";
    else if (bk_json_type_of(bk_json_get(doc, "items")) != BK_JSON_OBJECT) why = "'items' must be an object";
    if (why) {
        if (err) {
            err->line = 1;
            err->column = 1;
            snprintf(err->message, sizeof(err->message), "%s", why);
        }
        bk_json_free(doc);
        return NULL;
    }
    return make(doc, resolver);
}

void bk_library_reset(bk_library *lib) {
    if (!lib) return;
    for (int i = lib->ncache - 1; i >= 0; i--) entry_free(&lib->cache[i]);
    lib->ncache = 0;
    bkl_follow_clear(lib, NULL);
    free(lib->warnings);
    lib->warnings = NULL;
    lib->nwarn = 0;
}

void bk_library_free(bk_library *lib) {
    if (!lib) return;
    bk_library_reset(lib);
    free(lib->cache);
    bk_json_free(lib->doc);
    free(lib);
}

bk_json *bk_library_doc(bk_library *lib) { return lib ? lib->doc : NULL; }

bk_json *bk_library_item(bk_library *lib, const char *name) {
    return lib && name ? bk_json_get(bk_json_get(lib->doc, "items"), name) : NULL;
}

char *bk_library_save(const bk_library *lib, size_t *len) { return lib ? bk_json_write(lib->doc, 1, len) : NULL; }

const char *bk_library_error(const bk_library *lib) { return lib ? lib->error : "no library"; }
const char *bk_library_warnings(const bk_library *lib) { return lib && lib->warnings ? lib->warnings : ""; }

int bk_library_check(bk_library *lib, char *report, size_t size) {
    if (!lib) return -1;
    if (report && size) report[0] = 0;
    const bk_json *items = bk_json_get(lib->doc, "items");
    int failed = 0;
    for (int i = 0; i < bk_json_size(items); i++) {
        const char *name = bk_json_key(items, i), *kind = bkl_kind_of(bk_json_at(items, i));
        int ok;
        if (strcmp(kind, "sequence") == 0 || strcmp(kind, "score") == 0) {
            bk_sequence *s = bk_library_sequence(lib, name);
            ok = s != NULL;
            bk_sequence_free(s);
        } else if (strcmp(kind, "engine") == 0) {
            bk_engine *e = bk_library_engine(lib, name, 48000.0f);
            ok = e != NULL;
            if (e) bkl_follow_clear(lib, e);
            bk_engine_free(e);
        } else {
            ok = bk_library_class(lib, name) != NULL;
        }
        if (!ok) {
            failed++;
            if (report && size) {
                size_t n = strlen(report);
                snprintf(report + n, size - n, "%s\n", lib->error);
            }
        }
    }
    return failed;
}

int bk_library_strip(bk_library *lib, const char *mixer, const char *strip) {
    if (!lib || !mixer || !strip) return -1;
    const bk_json *m = bk_library_item(lib, mixer);
    if (!m || strcmp(bkl_kind_of(m), "mixer") != 0 || !bk_library_class(lib, mixer)) return -1;
    return bkl_strip_of(bkl_cached(lib, mixer), strip);
}

int bk_library_player(bk_library *lib, const char *engine, const char *player) {
    const bk_json *e = bk_library_item(lib, engine);
    return e && strcmp(bkl_kind_of(e), "engine") == 0 ? bk_json_find(bk_json_get(e, "players"), player) : -1;
}

int bk_library_macro(bk_library *lib, const char *engine, const char *macro) {
    const bk_json *e = bk_library_item(lib, engine);
    return e && strcmp(bkl_kind_of(e), "engine") == 0 ? bk_json_find(bk_json_get(e, "macros"), macro) : -1;
}

int bk_library_effect(bk_library *lib, const char *sfx, const char *effect) {
    const bk_json *s = bk_library_item(lib, sfx);
    if (!s || strcmp(bkl_kind_of(s), "sfx") != 0) return -1;
    return bk_sfx_effect(bk_library_class(lib, sfx), effect);
}
