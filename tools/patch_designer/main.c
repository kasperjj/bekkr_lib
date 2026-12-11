/*
 * patch_designer — edit the synth items of a bekkr library file with a
 * synth-style panel, hearing every change while it plays.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   patch_designer [library.json]
 *
 * Play with the computer keyboard (Z..M and Q..P rows; arrows change
 * octave and velocity), the piano strip, or a loop. Drag a modulation
 * source (a panel's title, a pill or a macro's handle) onto a knob to
 * modulate it. Cmd/Ctrl+S saves, Cmd/Ctrl+Z undoes, Shift too redoes.
 *
 * Every knob is a param of the built synth, so turning one only sends a
 * param to the engine. Choices (types, routing, octaves, the matrix,
 * effects) build the synth again, and the new one takes over at the
 * next audio block.
 *
 * The document is the library; the app keeps nothing else, and undo is
 * a stack of copies of it.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"
#include "raylib.h"
#include "ui.h"

#ifndef PD_SOURCE_DIR
#define PD_SOURCE_DIR "."
#endif

#define SR 48000.0f
#define BLOCK 512
#define MAX_SYNTHS 128
#define MAX_UNDO 200

#define ALOAD(p)     __atomic_load_n(&(p), __ATOMIC_ACQUIRE)
#define ASTORE(p, v) __atomic_store_n(&(p), (v), __ATOMIC_RELEASE)
#define AXCHG(p, v)  __atomic_exchange_n(&(p), (v), __ATOMIC_ACQ_REL)

/* ── Builds and the audio thread ──────────────────────────────────── */

typedef struct build {
    bk_library *lib;
    const bk_unit_class *cls;
    bk_engine *eng;
    int player;
    struct build *next;
} build_t;

static build_t *g_live;               /* the one notes and params go to */
static build_t *g_builds;             /* every build alive, g_live included */
static bk_engine *g_next;             /* handed to the audio thread */
static bk_engine *g_ack;              /* what the audio thread runs */
static bk_engine *g_cur_audio;        /* audio thread only */
static float g_master = 0.8f;

#define SCOPE_N 4096
static float g_scope[SCOPE_N];
static unsigned g_scope_pos;
static float g_peak;

static void audio_cb(void *buffer, unsigned int frames) {
    bk_engine *n = AXCHG(g_next, (bk_engine *)NULL);
    if (n) {
        g_cur_audio = n;
        ASTORE(g_ack, n);
    }
    float *out = (float *)buffer;
    static float L[BLOCK], R[BLOCK];
    float *planes[2] = { L, R };
    float master = g_master, peak = 0.0f;
    unsigned pos = g_scope_pos;
    while (frames > 0) {
        int k = frames > BLOCK ? BLOCK : (int)frames;
        if (g_cur_audio) bk_engine_process(g_cur_audio, NULL, planes, k);
        else memset(L, 0, sizeof(L)), memset(R, 0, sizeof(R));
        for (int i = 0; i < k; i++) {
            float l = L[i] * master, r = R[i] * master;
            if (!(l == l)) l = 0.0f;
            if (!(r == r)) r = 0.0f;
            l = l > 1.0f ? 1.0f : l < -1.0f ? -1.0f : l;
            r = r > 1.0f ? 1.0f : r < -1.0f ? -1.0f : r;
            *out++ = l;
            *out++ = r;
            g_scope[pos++ & (SCOPE_N - 1)] = 0.5f * (l + r);
            float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            if (a > peak) peak = a;
        }
        frames -= (unsigned)k;
    }
    ASTORE(g_scope_pos, pos);
    if (peak > g_peak) g_peak = peak;
}

/* ── State ────────────────────────────────────────────────────────── */

static bk_library *g_doc;             /* the file being edited; never built */
static char g_path[1024];
static char g_cur[64];                /* the synth being edited */
static int g_dirty;
static char g_status[512];
static int g_status_bad;
static double g_status_time;

static bk_library *g_loops;
static int g_loop = 0;                /* 0: none */
static char g_loop_names[32][64];
static char g_loop_titles[32][64];
static const char *g_loop_list[32];
static int g_num_loops;
static int g_playing;
static int g_tempo = 110;

static bk_json *g_undo[MAX_UNDO], *g_redo[MAX_UNDO], *g_last;
static int g_nundo, g_nredo;

static int g_tab;
static int g_mod_tab;                 /* env2, env3, lfo1, lfo2 */
static int g_octave = 4;              /* lower keyboard row starts at C(octave - 1) */
static float g_velocity = 0.8f;

static void status(int bad, const char *fmt, const char *a) {
    snprintf(g_status, sizeof(g_status), fmt, a);
    g_status_bad = bad;
    g_status_time = GetTime();
}

/* ── The document ─────────────────────────────────────────────────── */

static bk_json *items(void) { return bk_json_get(bk_library_doc(g_doc), "items"); }
static bk_json *item(void) { return bk_library_item(g_doc, g_cur); }

static int is_synth(const bk_json *it) { return strcmp(bk_json_string(bk_json_get(it, "kind"), ""), "synth") == 0; }

/* The object at `path` under the item ("osc_a", "fx.2", "macros.macro1"),
 * creating missing objects if `create`. */
static bk_json *obj_at(const char *path, int create) {
    bk_json *o = item();
    char seg[64];
    const char *p = path;
    while (o && p && *p) {
        size_t n = strcspn(p, ".");
        if (n >= sizeof(seg)) return NULL;
        memcpy(seg, p, n);
        seg[n] = 0;
        p += n + (p[n] == '.');
        if (bk_json_type_of(o) == BK_JSON_ARRAY) {
            o = bk_json_at(o, atoi(seg));
            continue;
        }
        bk_json *c = bk_json_get(o, seg);
        if (!c && create) c = bk_json_set(o, seg, bk_json_object());
        o = c;
    }
    return o;
}

static int ci_eq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        int x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static float json_value(const bk_json *v, const bk_param_info *info) {
    if (!v) return info->def;
    if (bk_json_type_of(v) == BK_JSON_STRING) {
        for (int i = 0; i < info->num_choices; i++)
            if (ci_eq(info->choices[i], bk_json_string(v, ""))) return (float)i;
        return info->def;
    }
    if (bk_json_type_of(v) == BK_JSON_BOOL) return bk_json_boolean(v, 0) ? 1.0f : 0.0f;
    return clampf((float)bk_json_number(v, info->def), info->min, info->max);
}

static float doc_get(const char *path, const char *key, const bk_param_info *info) {
    return json_value(bk_json_get(obj_at(path, 0), key), info);
}

static double tidy(double x) {
    if (x == 0.0 || !isfinite(x)) return 0.0;
    double p = pow(10.0, floor(log10(fabs(x))) - 3.0);
    return round(x / p) * p;
}

static void json_put(bk_json *o, const char *key, const bk_param_info *info, float v) {
    if (!o) return;
    if (info->type == BK_PARAM_ENUM && info->choices) bk_json_set_string(o, key, info->choices[(int)lroundf(v)]);
    else if (info->type == BK_PARAM_BOOL) bk_json_set_bool(o, key, v >= 0.5f);
    else if (info->type == BK_PARAM_INT) bk_json_set_number(o, key, (double)lroundf(v));
    else bk_json_set_number(o, key, tidy(v));
    g_dirty = 1;
}

static void doc_put(const char *path, const char *key, const bk_param_info *info, float v) {
    json_put(obj_at(path, 1), key, info, v);
}

/* ── Undo ─────────────────────────────────────────────────────────── */

static void stack_push(bk_json **st, int *n, bk_json *v) {
    if (*n == MAX_UNDO) {
        bk_json_free(st[0]);
        memmove(st, st + 1, (MAX_UNDO - 1) * sizeof(*st));
        (*n)--;
    }
    st[(*n)++] = v;
}

static void stack_clear(bk_json **st, int *n) {
    while (*n > 0) bk_json_free(st[--*n]);
}

/* Call after a change is complete: it becomes one undo step. */
static void commit(void) {
    bk_json *doc = bk_library_doc(g_doc);
    if (g_last && bk_json_equal(doc, g_last)) return;
    if (g_last) stack_push(g_undo, &g_nundo, g_last);
    g_last = bk_json_clone(doc);
    stack_clear(g_redo, &g_nredo);
}

static void restore(bk_json *snap) {
    bk_json *doc = bk_library_doc(g_doc);
    while (bk_json_size(doc) > 0) bk_json_remove_at(doc, 0);
    for (int i = 0; i < bk_json_size(snap); i++) bk_json_set(doc, bk_json_key(snap, i), bk_json_clone(bk_json_at(snap, i)));
    g_dirty = 1;
}

/* ── Building and transport ───────────────────────────────────────── */

static int loop_is_score(int i) {
    bk_json *it = bk_library_item(g_loops, g_loop_names[i]);
    return strcmp(bk_json_string(bk_json_get(it, "kind"), ""), "score") == 0;
}

static void start_loop(build_t *b, double when) {
    if (!b || g_loop <= 0) return;
    const char *name = g_loop_names[g_loop];
    if (loop_is_score(g_loop)) {
        bk_library_play_score(g_loops, b->eng, b->player, name, when);
    } else {
        bk_library_play_score(g_loops, b->eng, b->player, NULL, 0);
        bk_sequence *s = bk_library_sequence(g_loops, name);
        if (s && !bk_engine_queue(b->eng, b->player, s, when)) bk_sequence_free(s);
    }
}

static void set_playing(int on) {
    g_playing = on;
    if (!g_live) return;
    if (on) {
        bk_engine_seek(g_live->eng, 0.0);
        bk_engine_tempo(g_live->eng, g_tempo, BK_NOW);
        start_loop(g_live, BK_NOW);
        bk_engine_play(g_live->eng, 1);
    } else {
        bk_engine_play(g_live->eng, 0);
        bk_library_play_score(g_loops, g_live->eng, g_live->player, NULL, 0);
        bk_engine_seek(g_live->eng, 0.0);
    }
}

static void free_build(build_t *b) {
    bk_library_play_score(g_loops, b->eng, b->player, NULL, 0);
    bk_engine_free(b->eng);
    bk_library_free(b->lib);
    free(b);
}

/* Frees the builds the audio thread can no longer be running. */
static void collect_builds(void) {
    bk_engine *ack = ALOAD(g_ack);
    build_t **pp = &g_builds;
    while (*pp) {
        build_t *b = *pp;
        if (b != g_live && b->eng != ack) {
            *pp = b->next;
            free_build(b);
        } else {
            pp = &b->next;
        }
    }
}

static char g_build_error[512], g_build_warn[512];

/* Builds the current synth and hands it to the audio thread. */
static void rebuild(void) {
    bk_json *it = item();
    if (!it) return;
    bk_json *root = bk_json_object();
    bk_json_set_number(root, "bekkr", 1);
    bk_json_set(bk_json_set(root, "items", bk_json_object()), g_cur, bk_json_clone(it));
    size_t n;
    char *txt = bk_json_write(root, 0, &n);
    bk_json_free(root);
    bk_library *lib = bk_library_load(txt, n, NULL, NULL);
    free(txt);
    const bk_unit_class *cls = lib ? bk_library_class(lib, g_cur) : NULL;
    if (!cls) {
        snprintf(g_build_error, sizeof(g_build_error), "%s", lib ? bk_library_error(lib) : "out of memory");
        status(1, "%s", g_build_error);
        bk_library_free(lib);
        return;
    }
    g_build_error[0] = 0;
    snprintf(g_build_warn, sizeof(g_build_warn), "%s", bk_library_warnings(lib));
    if (g_build_warn[0]) {
        char *nl = strchr(g_build_warn, '\n');
        if (nl) *nl = 0;
        status(1, "%s", g_build_warn);
    }
    build_t *b = (build_t *)calloc(1, sizeof(build_t));
    b->lib = lib;
    b->cls = cls;
    b->eng = bk_engine_new(cls, SR);
    if (!b->eng) {
        bk_library_free(lib);
        free(b);
        status(1, "%s", "out of memory");
        return;
    }
    b->player = bk_engine_add_player(b->eng);
    bk_engine_player_loop(b->eng, b->player, 1);
    bk_engine_tempo(b->eng, g_tempo, BK_NOW);
    if (g_playing && g_live) {
        bk_music_time t;
        bk_engine_time(g_live->eng, &t);
        bk_library_play_score(g_loops, g_live->eng, g_live->player, NULL, 0);
        bk_engine_seek(b->eng, t.beat);
        start_loop(b, BK_NOW);
        bk_engine_play(b->eng, 1);
    }
    b->next = g_builds;
    g_builds = b;
    g_live = b;
    AXCHG(g_next, b->eng);   /* an engine it displaces never ran; collect_builds frees it */
}

/* A param the built synth has: set it now. */
static void live_set(const char *id, float v) {
    if (!g_live) return;
    int p = bk_param_find(g_live->cls, id);
    if (p >= 0) bk_engine_param(g_live->eng, 0, p, v, BK_NOW);
}

/* A change to what the synth is made of. */
static void structural(void) {
    g_dirty = 1;
    commit();
    rebuild();
}

/* ── Files ────────────────────────────────────────────────────────── */

static const char *k_init_synth =
    "{ \"kind\": \"synth\", \"osc_a\": { \"type\": \"basic\", \"waveform\": \"saw\" },"
    "  \"filter1\": { \"type\": \"hp\", \"cutoff\": 20 }, \"filter2\": { \"type\": \"lp24\", \"cutoff\": 8000 },"
    "  \"amp\": { \"attack\": 0.005, \"decay\": 0.3, \"sustain\": 0.8, \"release\": 0.25 } }";

static bk_json *init_synth(void) { return bk_json_parse(k_init_synth, strlen(k_init_synth), NULL); }

static int synth_names(char names[][64], int max) {
    int n = 0;
    bk_json *its = items();
    for (int i = 0; i < bk_json_size(its) && n < max; i++)
        if (is_synth(bk_json_at(its, i))) snprintf(names[n++], 64, "%s", bk_json_key(its, i));
    return n;
}

static void select_synth(const char *name) {
    snprintf(g_cur, sizeof(g_cur), "%s", name);
    rebuild();
}

static void reset_history(void) {
    stack_clear(g_undo, &g_nundo);
    stack_clear(g_redo, &g_nredo);
    bk_json_free(g_last);
    g_last = bk_json_clone(bk_library_doc(g_doc));
}

static int open_file(const char *path) {
    bk_library *lib = NULL;
    if (FileExists(path)) {
        int n = 0;
        unsigned char *data = LoadFileData(path, &n);
        bk_json_error err;
        memset(&err, 0, sizeof(err));
        lib = data ? bk_library_load((const char *)data, (size_t)n, NULL, &err) : NULL;
        UnloadFileData(data);
        if (!lib) {
            char m[700];
            snprintf(m, sizeof(m), "can't open %s: line %d: %s", path, err.line, err.message);
            status(1, "%s", m);
            return 0;
        }
    } else {
        lib = bk_library_new(NULL);
    }
    if (g_doc) bk_library_free(g_doc);
    g_doc = lib;
    snprintf(g_path, sizeof(g_path), "%s", path);
    char names[1][64];
    if (synth_names(names, 1) == 0) {
        bk_json_set(items(), "init", init_synth());
        snprintf(names[0], 64, "init");
    }
    g_dirty = 0;
    reset_history();
    select_synth(names[0]);
    status(0, "opened %s", path);
    return 1;
}

static void save_file(void) {
    size_t n;
    char *txt = bk_library_save(g_doc, &n);
    if (txt && SaveFileText(g_path, txt)) {
        g_dirty = 0;
        status(0, "saved %s", g_path);
    } else {
        status(1, "couldn't save %s", g_path);
    }
    free(txt);
}

static void load_loops(void) {
    const char *paths[] = { "loops.json", NULL, NULL };
    char a[1024], b[1024];
    snprintf(a, sizeof(a), "%sloops.json", GetApplicationDirectory());
    snprintf(b, sizeof(b), "%s/tools/patch_designer/loops.json", PD_SOURCE_DIR);
    paths[1] = a;
    paths[2] = b;
    for (int i = 0; i < 3 && !g_loops; i++) {
        if (!FileExists(paths[i])) continue;
        int n = 0;
        unsigned char *data = LoadFileData(paths[i], &n);
        if (data) g_loops = bk_library_load((const char *)data, (size_t)n, NULL, NULL);
        UnloadFileData(data);
    }
    if (!g_loops) g_loops = bk_library_new(NULL);
    snprintf(g_loop_names[0], 64, "-");
    snprintf(g_loop_titles[0], 64, "No loop");
    g_num_loops = 1;
    bk_json *its = bk_json_get(bk_library_doc(g_loops), "items");
    for (int i = 0; i < bk_json_size(its) && g_num_loops < 32; i++) {
        snprintf(g_loop_names[g_num_loops], 64, "%s", bk_json_key(its, i));
        snprintf(g_loop_titles[g_num_loops], 64, "%s",
                 bk_json_string(bk_json_path(bk_json_at(its, i), "ui.title"), bk_json_key(its, i)));
        g_num_loops++;
    }
    for (int i = 0; i < g_num_loops; i++) g_loop_list[i] = g_loop_titles[i];
}

/* ── Values and knobs ─────────────────────────────────────────────── */

static void fmt_value(const bk_param_info *info, float v, char *buf, size_t n) {
    const char *u = info->unit ? info->unit : "";
    if (info->type == BK_PARAM_ENUM && info->choices) { snprintf(buf, n, "%s", info->choices[(int)lroundf(v)]); return; }
    if (info->type == BK_PARAM_BOOL) { snprintf(buf, n, "%s", v >= 0.5f ? "On" : "Off"); return; }
    if (info->type == BK_PARAM_INT) { snprintf(buf, n, "%d%s%s", (int)lroundf(v), *u ? " " : "", u); return; }
    if (strcmp(u, "Hz") == 0 && v >= 1000.0f) { snprintf(buf, n, "%.2f kHz", v / 1000.0f); return; }
    if (strcmp(u, "s") == 0 && v < 1.0f) { snprintf(buf, n, "%.0f ms", v * 1000.0f); return; }
    float a = fabsf(v);
    const char *f = a >= 100 ? "%.0f%s%s" : a >= 10 ? "%.1f%s%s" : "%.2f%s%s";
    snprintf(buf, n, f, v, *u ? " " : "", u);
}

static const char *const k_source_names[] = { "Amp", "Env 2", "Env 3", "LFO 1", "LFO 2", "Velocity", "Key", "Random",
                                              "Macro 1", "Macro 2", "Macro 3", "Macro 4" };

static Color source_color(const char *s) {
    if (!s) return UI.text;
    if (strncmp(s, "env", 3) == 0 || strcmp(s, "amp") == 0) return UI.env;
    if (strncmp(s, "lfo", 3) == 0) return UI.lfo;
    if (strncmp(s, "macro", 5) == 0) return UI.macro;
    return UI.voice;
}

static int source_index(const char *s) {
    for (int i = 0; i < bk_synth_source_count(); i++)
        if (strcmp(bk_synth_source(i), s) == 0) return i;
    return -1;
}

/* Whether a knob can be a modulation target. */
static int modulatable(const char *id) {
    return strncmp(id, "voice.", 6) != 0 && strncmp(id, "mod", 3) != 0 && strncmp(id, "macro", 5) != 0 &&
           strncmp(id, "filters.", 8) != 0;
}

static void add_mod(const char *source, const char *target) {
    if (!modulatable(target)) { status(1, "%s can't be modulated", target); return; }
    if (strncmp(target, "fx", 2) == 0 && strncmp(source, "macro", 5) != 0) {
        status(1, "effects come after the voices: only macros move them (%s)", target);
        return;
    }
    bk_json *m = bk_json_get(item(), "matrix");
    if (!m) m = bk_json_set(item(), "matrix", bk_json_array());
    for (int i = 0; i < bk_json_size(m); i++) {
        bk_json *s = bk_json_at(m, i);
        if (!strcmp(bk_json_string(bk_json_get(s, "source"), ""), source) &&
            !strcmp(bk_json_string(bk_json_get(s, "target"), ""), target)) {
            status(0, "%s already moves that knob: change its amount in the matrix", source);
            return;
        }
    }
    if (bk_json_size(m) >= 8) { status(1, "%s", "the matrix is full (8 slots)"); return; }
    bk_json *s = bk_json_append(m, bk_json_object());
    bk_json_set_string(s, "source", source);
    bk_json_set_string(s, "target", target);
    bk_json_set_number(s, "amount", 0.25);
    char msg[160];
    snprintf(msg, sizeof(msg), "%s -> %s (drag its ring amount in MATRIX)", source, target);
    status(0, "%s", msg);
    structural();
}

/* A knob for `key` of the section at `path`, live as `live`. */
static int knob(Rectangle r, const char *path, const char *key, const bk_param_info *info, const char *live,
                const char *label, Color c) {
    float v = doc_get(path, key, info);
    float norm = bk_param_to_normalized(info, v), def = bk_param_to_normalized(info, info->def);
    ui_mod_ring rings[4];
    int nr = 0;
    bk_json *m = bk_json_get(item(), "matrix");
    for (int i = 0; i < bk_json_size(m) && nr < 4; i++) {
        bk_json *s = bk_json_at(m, i);
        if (live && strcmp(bk_json_string(bk_json_get(s, "target"), ""), live) == 0) {
            rings[nr].amount = (float)bk_json_number(bk_json_get(s, "amount"), 0.0);
            rings[nr].color = source_color(bk_json_string(bk_json_get(s, "source"), ""));
            nr++;
        }
    }
    char val[48], id[160];
    fmt_value(info, v, val, sizeof(val));
    snprintf(id, sizeof(id), "k:%s/%s", path, key);
    int res = ui_knob(id, r, &norm, def, label ? label : info->name, val, c, rings, nr);
    if (res & UI_CHANGED) {
        float nv = bk_param_from_normalized(info, norm);
        if (info->type != BK_PARAM_FLOAT) nv = roundf(nv);
        doc_put(path, key, info, nv);
        if (live) live_set(live, nv);
    }
    if (res & UI_COMMIT) commit();
    if ((res & UI_DROPPED) && ui_drag_payload() && live) add_mod(ui_drag_payload(), live);
    return res;
}

/* Infos for the synth's own knobs. */
static const bk_param_info k_level = { "level", "Level", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0.8f, 0, NULL };
static const bk_param_info k_amp_level = { "level", "Level", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0.7f, 0, NULL };
static const bk_param_info k_pitch = { "pitch", "Pitch", "st", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12, 12, 0, 0, NULL };
static const bk_param_info k_keytrack = { "keytrack", "Key Track", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0, 0, NULL };
static const bk_param_info k_envamt = { "env", "Env", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1, 1, 0, 0, NULL };
static const bk_param_info k_macro = { "value", "Macro", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0, 0, NULL };
static const bk_param_info k_balance = { "balance", "Balance", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0.5f, 0, NULL };
static const char *const k_modes[] = { "poly", "mono", "legato" };
static const bk_param_info k_vmode = { "mode", "Mode", "", "", BK_PARAM_ENUM, BK_CURVE_LINEAR, 0, 2, 0, 3, k_modes };
static const bk_param_info k_vpoly = { "polyphony", "Voices", "", "", BK_PARAM_INT, BK_CURVE_LINEAR, 1, 16, 8, 0, NULL };
static const bk_param_info k_vunison = { "unison", "Unison", "", "", BK_PARAM_INT, BK_CURVE_LINEAR, 1, 8, 1, 0, NULL };
static const bk_param_info k_vdetune = { "detune", "Detune", "cents", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 100, 20, 0, NULL };
static const bk_param_info k_vspread = { "spread", "Spread", "", "", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0, 1, 0.5f, 0, NULL };
static const bk_param_info k_vglide = { "glide", "Glide", "s", "", BK_PARAM_FLOAT, BK_CURVE_LOG, 0, 2, 0, 0, NULL };

/* osc pitch: "semi" + "fine" in the file, one knob */
static void pitch_knob(Rectangle r, const char *sec, Color c) {
    bk_json *o = obj_at(sec, 0);
    float v = (float)(bk_json_number(bk_json_get(o, "semi"), 0) + bk_json_number(bk_json_get(o, "fine"), 0) / 100.0);
    v = clampf(v, -12, 12);
    float norm = bk_param_to_normalized(&k_pitch, v);
    char val[32], id[64], live[64];
    snprintf(val, sizeof(val), "%+.2f st", v);
    snprintf(id, sizeof(id), "k:%s/pitch", sec);
    snprintf(live, sizeof(live), "%s.pitch", sec);
    ui_mod_ring rings[4];
    int nr = 0;
    bk_json *m = bk_json_get(item(), "matrix");
    for (int i = 0; i < bk_json_size(m) && nr < 4; i++) {
        bk_json *s = bk_json_at(m, i);
        if (strcmp(bk_json_string(bk_json_get(s, "target"), ""), live) == 0) {
            rings[nr].amount = (float)bk_json_number(bk_json_get(s, "amount"), 0.0);
            rings[nr++].color = source_color(bk_json_string(bk_json_get(s, "source"), ""));
        }
    }
    int res = ui_knob(id, r, &norm, 0.5f, "Pitch", val, c, rings, nr);
    if (res & UI_CHANGED) {
        float nv = bk_param_from_normalized(&k_pitch, norm);
        int fine_drag = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        if (!fine_drag) nv = roundf(nv);   /* semitone steps unless shift */
        bk_json *w = obj_at(sec, 1);
        int semi = (int)lroundf(nv);
        double fine = tidy((nv - semi) * 100.0);
        bk_json_set_number(w, "semi", semi);
        if (fine != 0.0) bk_json_set_number(w, "fine", fine);
        else bk_json_remove(w, "fine");
        if (semi == 0) bk_json_remove(w, "semi");
        g_dirty = 1;
        live_set(live, nv);
    }
    if (res & UI_COMMIT) commit();
    if ((res & UI_DROPPED) && ui_drag_payload()) add_mod(ui_drag_payload(), live);
}

/* ── Sections ─────────────────────────────────────────────────────── */

/* present and not "on": false */
static int sec_on(const char *sec) {
    bk_json *o = bk_json_get(item(), sec);
    return o && bk_json_boolean(bk_json_get(o, "on"), 1);
}

static void sec_set_on(const char *sec, int on) {
    bk_json *o = bk_json_get(item(), sec);
    if (on) {
        if (!o) bk_json_set(item(), sec, bk_json_object());
        else bk_json_remove(o, "on");
    } else if (o) {
        bk_json_set_bool(o, "on", 0);
    }
}

#define KW 50.0f   /* knob cell */
#define KH 66.0f

/* Knobs in a row from x, wrapping within r. Returns the next cell. */
typedef struct { Rectangle area; float x, y; } flow_t;

static Rectangle flow_next(flow_t *f) {
    if (f->x + KW > f->area.x + f->area.width + 0.5f) {
        f->x = f->area.x;
        f->y += KH;
    }
    Rectangle r = { f->x + 3, f->y, KW - 6, KH };
    f->x += KW;
    return r;
}

/* Knobs for every shown param of a typed section. */
static void type_knobs(flow_t *f, bk_synth_slot slot, int ti, const char *path, const char *live_sec, Color c) {
    const bk_unit_class *u = bk_synth_type_unit(slot, ti);
    char live[96];
    for (int p = 0; p < u->num_params; p++) {
        if (!bk_synth_type_shows(slot, ti, u->params[p].id)) continue;
        snprintf(live, sizeof(live), "%s.%s", live_sec, u->params[p].id);
        knob(flow_next(f), path, u->params[p].id, &u->params[p], live, NULL, c);
    }
}

static int word_in(const char *list, const char *w) {
    size_t n = strlen(w);
    for (const char *p = list; *p;) {
        while (*p == ' ') p++;
        size_t m = strcspn(p, " ");
        if (m == n && strncmp(p, w, n) == 0) return 1;
        p += m;
    }
    return 0;
}

/* Knobs for every param of a fixed unit (sub, noise, env, lfo). */
static void unit_knobs(flow_t *f, const bk_unit_class *u, const char *sec, const char *skip, Color c) {
    char live[96];
    for (int p = 0; p < u->num_params; p++) {
        if (skip && word_in(skip, u->params[p].id)) continue;
        snprintf(live, sizeof(live), "%s.%s", sec, u->params[p].id);
        knob(flow_next(f), sec, u->params[p].id, &u->params[p], live, NULL, c);
    }
}

/* Sets a unit's params from a section of the file (for the previews). */
static void apply_section(const bk_unit_class *u, void *inst, const bk_json *o) {
    for (int i = 0; i < bk_json_size(o); i++) {
        int p = bk_param_find(u, bk_json_key(o, i));
        if (p >= 0) u->set_param(inst, p, json_value(bk_json_at(o, i), &u->params[p]));
    }
}

/* A cached preview curve, recomputed when its section changes. */
typedef struct { bk_json *snap; int kind; float pts[512]; int n; } preview_t;

static int preview_stale(preview_t *pv, const bk_json *o, int kind) {
    if (pv->snap && pv->kind == kind && bk_json_equal(pv->snap, o)) return 0;
    bk_json_free(pv->snap);
    pv->snap = o ? bk_json_clone(o) : bk_json_object();
    pv->kind = kind;
    return 1;
}

static void osc_preview(preview_t *pv, int ti, const bk_json *o) {
    if (!preview_stale(pv, o, ti)) return;
    const bk_unit_class *u = bk_synth_type_unit(BK_SYNTH_OSC, ti);
    void *inst = bk_unit_new(u, SR);
    pv->n = 0;
    if (!inst) return;
    apply_section(u, inst, o);
    int bend = bk_param_find(u, "bend");
    if (bend >= 0) u->set_param(inst, bend, 0.0f);
    float hz = SR / 256.0f;
    int fp = bk_param_find(u, "frequency");
    if (fp >= 0) u->set_param(inst, fp, hz);
    if (u->reset) u->reset(inst);
    if (u->note_on) u->note_on(inst, hz, 1.0f);
    static float buf[4096], spare[512];
    for (int at = 0; at < 4096; at += 512) {
        float *outs[4] = { buf + at, spare, spare, spare };
        u->process(inst, NULL, outs, 512);
    }
    /* the last two cycles */
    for (int i = 0; i < 512; i++) pv->pts[i] = buf[4096 - 512 + i];
    pv->n = 512;
    bk_unit_free(inst);
}

static void lfo_preview(preview_t *pv, const bk_json *o) {
    if (!preview_stale(pv, o, 100)) return;
    const bk_unit_class *u = &bk_lfo_class;
    float sr = 1024.0f;
    void *inst = bk_unit_new(u, sr);
    pv->n = 0;
    if (!inst) return;
    apply_section(u, inst, o);
    int rate = bk_param_find(u, "rate"), sync = bk_param_find(u, "sync"), slow = bk_param_find(u, "slow");
    if (sync >= 0) u->set_param(inst, sync, 0.0f);
    if (slow >= 0) u->set_param(inst, slow, 0.0f);
    u->set_param(inst, rate, 2.0f);
    if (u->reset) u->reset(inst);
    if (u->note_on) u->note_on(inst, 440.0f, 1.0f);
    static float a[1024], b[1024];
    float *outs[2] = { a, b };
    u->process(inst, NULL, outs, 1024);
    for (int i = 0; i < 512; i++) pv->pts[i] = a[i * 2];
    pv->n = 512;
    bk_unit_free(inst);
}

/* Filter magnitude in dB at 128 log-spaced frequencies, 20 Hz .. 20 kHz. */
static void filter_preview(preview_t *pv, int ti, const bk_json *o) {
    if (!preview_stale(pv, o, 200 + ti)) return;
    const bk_unit_class *u = bk_synth_type_unit(BK_SYNTH_FILTER, ti);
    void *inst = bk_unit_new(u, SR);
    pv->n = 0;
    if (!inst) return;
    const char *type = bk_synth_type_id(BK_SYNTH_FILTER, ti);
    apply_section(u, inst, o);
    int mode = bk_param_find(u, "mode"), slope = bk_param_find(u, "slope");
    if (slope >= 0) u->set_param(inst, slope, strcmp(type, "lp24") == 0 ? 1.0f : 0.0f);
    if (mode >= 0) {
        float m = !strcmp(type, "hp") ? 1.0f : !strcmp(type, "bp") ? 2.0f : !strcmp(type, "notch") ? 3.0f : 0.0f;
        u->set_param(inst, mode, m);
    }
    int dr = bk_param_find(u, "drive");
    if (dr >= 0) u->set_param(inst, dr, u->params[dr].min);
    if (u->reset) u->reset(inst);
    enum { N = 8192 };
    static float x[N], y[N], y2[N];
    memset(x, 0, sizeof(x));
    x[0] = 0.05f;
    const float *ins[2] = { x, x };
    float *outs[2] = { y, y2 };
    for (int at = 0; at < N; at += 512) {
        const float *in2[2] = { x + at, x + at };
        float *out2[2] = { y + at, y2 + at };
        u->process(inst, in2, out2, 512);
    }
    (void)ins;
    (void)outs;
    for (int k = 0; k < 128; k++) {
        double f = 20.0 * pow(1000.0, k / 127.0), w = 2.0 * PI * f / SR;
        double re = 0, im = 0;
        for (int i = 0; i < N; i++) { re += y[i] * cos(w * i); im -= y[i] * sin(w * i); }
        double mag = sqrt(re * re + im * im) / 0.05;
        pv->pts[k] = (float)(20.0 * log10(mag + 1e-9));
    }
    pv->n = 128;
    bk_unit_free(inst);
}

static void draw_wave(Rectangle r, const preview_t *pv, Color c, float lo, float hi) {
    DrawRectangleRounded(r, 0.08f, 4, UI.bg);
    DrawLine((int)r.x + 4, (int)(r.y + r.height / 2), (int)(r.x + r.width - 4), (int)(r.y + r.height / 2), UI.track);
    if (pv->n < 2) return;
    Vector2 prev = { 0 };
    for (int i = 0; i < pv->n; i++) {
        float t = (float)i / (pv->n - 1);
        float v = (clampf(pv->pts[i], lo, hi) - lo) / (hi - lo);
        Vector2 p = { r.x + 4 + t * (r.width - 8), r.y + r.height - 4 - v * (r.height - 8) };
        if (i) DrawLineEx(prev, p, 1.6f, c);
        prev = p;
    }
}

static void draw_curve_filled(Rectangle r, const preview_t *pv, Color c, float lo, float hi) {
    DrawRectangleRounded(r, 0.08f, 4, UI.bg);
    for (int g = 1; g < 3; g++) {   /* 200 Hz, 2 kHz */
        float x = r.x + 4 + (r.width - 8) * g / 3.0f;
        DrawLine((int)x, (int)r.y + 3, (int)x, (int)(r.y + r.height - 3), UI.track);
    }
    float y0 = r.y + r.height - 4 - (0 - lo) / (hi - lo) * (r.height - 8);
    DrawLine((int)r.x + 4, (int)y0, (int)(r.x + r.width - 4), (int)y0, UI.track);
    if (pv->n < 2) return;
    Vector2 prev = { 0 };
    for (int i = 0; i < pv->n; i++) {
        float t = (float)i / (pv->n - 1);
        float v = (clampf(pv->pts[i], lo, hi) - lo) / (hi - lo);
        Vector2 p = { r.x + 4 + t * (r.width - 8), r.y + r.height - 4 - v * (r.height - 8) };
        if (i) {
            float b = r.y + r.height - 4;
            DrawTriangle(prev, (Vector2){ prev.x, b }, (Vector2){ p.x, b }, ui_fade(c, 0.15f));
            DrawTriangle(prev, (Vector2){ p.x, b }, p, ui_fade(c, 0.15f));
            DrawLineEx(prev, p, 1.8f, c);
        }
        prev = p;
    }
}

/* ── Panels ───────────────────────────────────────────────────────── */

static preview_t g_osc_pv[2], g_flt_pv[2], g_lfo_pv[2];

static void osc_panel(Rectangle r, int which) {
    const char *sec = which ? "osc_b" : "osc_a";
    char title[32], id[32];
    snprintf(title, sizeof(title), "OSC %c", which ? 'B' : 'A');
    snprintf(id, sizeof(id), "p:%s", sec);
    int on = sec_on(sec);
    Rectangle c;
    if (ui_panel_toggle(r, id, title, UI.osc, &on, NULL, &c)) {
        sec_set_on(sec, on);
        structural();
    }
    bk_json *o = bk_json_get(item(), sec);
    const char *type = bk_json_string(bk_json_get(o, "type"), "basic");
    int ti = bk_synth_type_find(BK_SYNTH_OSC, type);
    if (ti < 0) ti = 0;
    static const char *names[16];
    for (int i = 0; i < bk_synth_type_count(BK_SYNTH_OSC); i++) names[i] = bk_synth_type_name(BK_SYNTH_OSC, i);
    snprintf(id, sizeof(id), "t:%s", sec);
    int sel = ti;
    if (ui_dropdown(id, (Rectangle){ c.x, c.y, 150, 24 }, names, bk_synth_type_count(BK_SYNTH_OSC), &sel, UI.osc)) {
        bk_json_set_string(obj_at(sec, 1), "type", bk_synth_type_id(BK_SYNTH_OSC, sel));
        if (!on) sec_set_on(sec, 1);
        structural();
        return;
    }
    int oct = (int)bk_json_number(bk_json_get(o, "octave"), 0);
    snprintf(id, sizeof(id), "o:%s", sec);
    if (ui_stepper(id, (Rectangle){ c.x + c.width - 84, c.y, 84, 24 }, &oct, -3, 3, NULL, "Oct %+d")) {
        bk_json *w = obj_at(sec, 1);
        if (oct) bk_json_set_number(w, "octave", oct);
        else bk_json_remove(w, "octave");
        structural();
    }
    Rectangle disp = { c.x, c.y + 30, c.width, 56 };
    osc_preview(&g_osc_pv[which], ti, o);
    draw_wave(disp, &g_osc_pv[which], on ? UI.osc : UI.text_dim, -1.2f, 1.2f);
    flow_t f = { { c.x, c.y + 92, c.width, c.height - 92 }, c.x, c.y + 92 };
    knob(flow_next(&f), sec, "level", &k_level, which ? "osc_b.level" : "osc_a.level", NULL, UI.osc);
    if (bk_param_find(bk_synth_type_unit(BK_SYNTH_OSC, ti), "bend") >= 0) pitch_knob(flow_next(&f), sec, UI.osc);
    type_knobs(&f, BK_SYNTH_OSC, ti, sec, sec, UI.osc);
    if (!on) DrawRectangleRounded(r, 0.04f, 6, ui_fade(UI.bg, 0.45f));
}

static void sub_noise_panel(Rectangle r) {
    float h = r.height / 2 - 3;
    Rectangle a = { r.x, r.y, r.width, h }, b = { r.x, r.y + h + 6, r.width, h }, c;
    int on = sec_on("sub");
    if (ui_panel_toggle(a, "p:sub", "SUB", UI.osc, &on, NULL, &c)) { sec_set_on("sub", on); structural(); }
    flow_t f = { c, c.x, c.y };
    unit_knobs(&f, &bk_sub_osc_class, "sub", "glide bend", UI.osc);
    if (!on) DrawRectangleRounded(a, 0.04f, 6, ui_fade(UI.bg, 0.45f));
    on = sec_on("noise");
    if (ui_panel_toggle(b, "p:noise", "NOISE", UI.osc, &on, NULL, &c)) { sec_set_on("noise", on); structural(); }
    f = (flow_t){ c, c.x, c.y };
    unit_knobs(&f, &bk_noise_class, "noise", NULL, UI.osc);
    if (!on) DrawRectangleRounded(b, 0.04f, 6, ui_fade(UI.bg, 0.45f));
}

static void filter_panel(Rectangle r, int which) {
    char sec[16], title[16], id[32];
    snprintf(sec, sizeof(sec), "filter%d", which + 1);
    snprintf(title, sizeof(title), "FILTER %d", which + 1);
    bk_json *o = bk_json_get(item(), sec);
    const char *type = bk_json_string(bk_json_get(o, "type"), "off");
    int on = sec_on(sec) && strcmp(type, "off") != 0;
    Rectangle c;
    snprintf(id, sizeof(id), "p:%s", sec);
    if (ui_panel_toggle(r, id, title, UI.filter, &on, NULL, &c)) {
        if (on) {
            bk_json *w = obj_at(sec, 1);
            bk_json_remove(w, "on");
            if (!strcmp(type, "off")) bk_json_set_string(w, "type", which ? "lp24" : "hp");
        } else {
            sec_set_on(sec, 0);
        }
        structural();
        return;
    }
    int ti = bk_synth_type_find(BK_SYNTH_FILTER, type);
    if (ti < 0) ti = which ? 0 : 3;
    static const char *names[16];
    for (int i = 0; i < bk_synth_type_count(BK_SYNTH_FILTER); i++) names[i] = bk_synth_type_name(BK_SYNTH_FILTER, i);
    int sel = ti;
    snprintf(id, sizeof(id), "t:%s", sec);
    if (ui_dropdown(id, (Rectangle){ c.x, c.y, 150, 24 }, names, bk_synth_type_count(BK_SYNTH_FILTER), &sel, UI.filter)) {
        bk_json *w = obj_at(sec, 1);
        bk_json_set_string(w, "type", bk_synth_type_id(BK_SYNTH_FILTER, sel));
        bk_json_remove(w, "on");
        structural();
        return;
    }
    Rectangle disp = { c.x, c.y + 30, c.width, 56 };
    filter_preview(&g_flt_pv[which], ti, o);
    draw_curve_filled(disp, &g_flt_pv[which], on ? UI.filter : UI.text_dim, -36.0f, 18.0f);
    flow_t f = { { c.x, c.y + 92, c.width, c.height - 92 }, c.x, c.y + 92 };
    type_knobs(&f, BK_SYNTH_FILTER, ti, sec, sec, UI.filter);
    char live[48];
    snprintf(live, sizeof(live), "%s.keytrack", sec);
    knob(flow_next(&f), sec, "keytrack", &k_keytrack, live, "Key", UI.filter);
    snprintf(live, sizeof(live), "%s.env", sec);
    knob(flow_next(&f), sec, "env", &k_envamt, live, "Env 2", UI.env);
    if (!on) DrawRectangleRounded(r, 0.04f, 6, ui_fade(UI.bg, 0.45f));
}

static void routing_panel(Rectangle r) {
    Rectangle c = ui_panel(r, "ROUTE", UI.filter);
    static const char *const labels[] = { "Serial", "Parallel" };
    int par = strcmp(bk_json_string(bk_json_get(item(), "routing"), "serial"), "parallel") == 0;
    int sel = par;
    float bh = 26;
    for (int i = 0; i < 2; i++) {
        Rectangle b = { c.x, c.y + i * (bh + 4), c.width, bh };
        if (ui_button(labels[i], b, labels[i], sel == i) && sel != i) {
            if (i) bk_json_set_string(item(), "routing", "parallel");
            else bk_json_remove(item(), "routing");
            structural();
            return;
        }
    }
    /* the signal path, drawn */
    float y = c.y + 2 * (bh + 4) + 10;
    if (par) {
        ui_text_center("1  +  2", (Rectangle){ c.x, y, c.width, 16 }, 13, UI.text_dim, 1);
        knob((Rectangle){ c.x + (c.width - 44) / 2, y + 24, 44, KH }, "filter2", "balance", &k_balance,
             "filters.balance", "Balance", UI.filter);
    } else {
        ui_text_center("1 > 2", (Rectangle){ c.x, y, c.width, 16 }, 13, UI.text_dim, 1);
    }
}

/* ADSR display with draggable points. */
static void env_display(Rectangle r, const char *sec, Color c) {
    const bk_unit_class *u = &bk_env_adsr_class;
    const bk_param_info *ia = &u->params[bk_param_find(u, "attack")], *id = &u->params[bk_param_find(u, "decay")];
    const bk_param_info *is = &u->params[bk_param_find(u, "sustain")], *ir = &u->params[bk_param_find(u, "release")];
    float a = doc_get(sec, "attack", ia), d = doc_get(sec, "decay", id), s = doc_get(sec, "sustain", is),
          rl = doc_get(sec, "release", ir);
    float na = bk_param_to_normalized(ia, a), nd = bk_param_to_normalized(id, d), nr = bk_param_to_normalized(ir, rl);
    DrawRectangleRounded(r, 0.06f, 4, UI.bg);
    float x0 = r.x + 6, w = r.width - 12, top = r.y + 6, bot = r.y + r.height - 6, hgt = bot - top;
    float seg = w * 0.27f;
    Vector2 p0 = { x0, bot }, p1 = { x0 + seg * na, top }, p2 = { p1.x + seg * nd, bot - hgt * s };
    Vector2 p3 = { x0 + w - seg, p2.y }, p4 = { p3.x + seg * nr, bot };
    Vector2 pts[5] = { p0, p1, p2, p3, p4 };
    for (int i = 0; i < 4; i++) {
        DrawTriangle(pts[i], (Vector2){ pts[i].x, bot }, (Vector2){ pts[i + 1].x, bot }, ui_fade(c, 0.12f));
        DrawTriangle(pts[i], (Vector2){ pts[i + 1].x, bot }, pts[i + 1], ui_fade(c, 0.12f));
        DrawLineEx(pts[i], pts[i + 1], 2.0f, c);
    }
    /* dragging: 1 attack, 2 decay / sustain, 3 sustain, 4 release */
    static char active_sec[16];
    static int active;
    static Vector2 grab;
    static float g0, g1;
    Vector2 m = GetMousePosition();
    int hot = 0;
    for (int i = 1; i <= 4; i++) {
        Vector2 p = pts[i];
        int h = !ui_blocked() && !ui_dragging() && CheckCollisionPointCircle(m, p, 8);
        if (h) hot = i;
        DrawCircleV(p, h || (active == i && !strcmp(active_sec, sec)) ? 5.5f : 3.5f, h ? WHITE : c);
    }
    if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        active = hot;
        snprintf(active_sec, sizeof(active_sec), "%s", sec);
        grab = m;
        g0 = hot == 1 ? na : hot == 2 ? nd : hot == 4 ? nr : s;
        g1 = s;
    }
    if (active && !strcmp(active_sec, sec)) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            float dx = (m.x - grab.x) / seg, dy = -(m.y - grab.y) / hgt;
            char live[48];
            if (active == 1) {
                float v = bk_param_from_normalized(ia, clampf(g0 + dx, 0, 1));
                doc_put(sec, "attack", ia, v);
                snprintf(live, sizeof(live), "%s.attack", sec);
                live_set(live, v);
            }
            if (active == 2 || active == 4) {
                const bk_param_info *in = active == 2 ? id : ir;
                const char *k = active == 2 ? "decay" : "release";
                float v = bk_param_from_normalized(in, clampf(g0 + dx, 0, 1));
                doc_put(sec, k, in, v);
                snprintf(live, sizeof(live), "%s.%s", sec, k);
                live_set(live, v);
            }
            if (active == 2 || active == 3) {
                float v = clampf(g1 + dy, 0, 1);
                doc_put(sec, "sustain", is, v);
                snprintf(live, sizeof(live), "%s.sustain", sec);
                live_set(live, v);
            }
        } else {
            active = 0;
            commit();
        }
    }
    if (hot) ui_tooltip(hot == 1 ? "Attack" : hot == 2 ? "Decay / Sustain" : hot == 3 ? "Sustain" : "Release");
}

static const char *const k_env_skip = "attack_curve decay_curve release_curve";

static void amp_panel(Rectangle r) {
    Rectangle c;
    ui_panel_toggle(r, "p:amp", "AMP", UI.env, NULL, "amp", &c);
    float dw = c.width * 0.42f;
    env_display((Rectangle){ c.x, c.y, dw, c.height }, "amp", UI.env);
    flow_t f = { { c.x + dw + 8, c.y, c.width - dw - 8, c.height }, c.x + dw + 8, c.y };
    unit_knobs(&f, &bk_env_adsr_class, "amp", k_env_skip, UI.env);
    knob(flow_next(&f), "amp", "level", &k_amp_level, "amp.level", "Level", UI.env);
}

static void voice_panel(Rectangle r) {
    Rectangle c = ui_panel(r, "VOICE", UI.voice);
    static const char *const modes[] = { "Poly", "Mono", "Legato" };
    int mode = (int)doc_get("voice", "mode", &k_vmode);
    if (ui_segmented("vmode", (Rectangle){ c.x, c.y, 200, 24 }, modes, 3, &mode, UI.voice)) {
        doc_put("voice", "mode", &k_vmode, (float)mode);
        live_set("voice.mode", (float)mode);
        commit();
    }
    int maxv = (int)bk_json_number(bk_json_get(item(), "voices"), 8);
    if (ui_stepper("vmax", (Rectangle){ c.x + c.width - 100, c.y, 100, 24 }, &maxv, 1, 32, NULL, "Max %d")) {
        bk_json_set_number(item(), "voices", maxv);
        structural();
    }
    flow_t f = { { c.x, c.y + 32, c.width, c.height - 32 }, c.x, c.y + 32 };
    bk_param_info poly = k_vpoly;
    poly.max = (float)maxv;
    poly.def = (float)maxv;
    knob(flow_next(&f), "voice", "polyphony", &poly, "voice.voices", "Voices", UI.voice);
    knob(flow_next(&f), "voice", "unison", &k_vunison, "voice.unison", "Unison", UI.voice);
    knob(flow_next(&f), "voice", "detune", &k_vdetune, "voice.detune", "Detune", UI.voice);
    knob(flow_next(&f), "voice", "spread", &k_vspread, "voice.spread", "Spread", UI.voice);
    knob(flow_next(&f), "voice", "glide", &k_vglide, "voice.glide", "Glide", UI.voice);
}

static void mod_panel(Rectangle r) {
    static const char *const tabs[] = { "ENV 2", "ENV 3", "LFO 1", "LFO 2" };
    static const char *const secs[] = { "env2", "env3", "lfo1", "lfo2" };
    DrawRectangleRounded(r, 0.04f, 6, UI.panel);
    DrawRectangleRoundedLinesEx(r, 0.04f, 6, 1.0f, UI.border);
    const char *sec = secs[g_mod_tab];
    int is_lfo = g_mod_tab >= 2;
    Color col = is_lfo ? UI.lfo : UI.env;
    /* tabs, each a drag source */
    float x = r.x + 8;
    for (int i = 0; i < 4; i++) {
        Rectangle t = { x, r.y + 5, 64, 20 };
        int present = i == 0 || sec_on(secs[i]);
        Color tc = i >= 2 ? UI.lfo : UI.env;
        if (i == g_mod_tab) DrawRectangleRounded(t, 0.4f, 4, ui_fade(tc, 0.3f));
        if (CheckCollisionPointRec(GetMousePosition(), t) && !ui_blocked()) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) g_mod_tab = i;
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && GetMouseDelta().y != 0.0f && present && !ui_dragging())
                ui_drag_begin(secs[i], tabs[i], tc);
            ui_tooltip("Click to edit; drag onto a knob to modulate it");
        }
        ui_text_center(tabs[i], t, 12, present ? UI.text : UI.text_dim, 1);
        x += 68;
    }
    /* the per-note sources */
    static const char *const ps[] = { "velocity", "key", "random" };
    static const char *const pl[] = { "VEL", "KEY", "RND" };
    for (int i = 0; i < 3; i++)
        ui_drag_source(ps[i], (Rectangle){ r.x + r.width - 8 - (3 - i) * 46, r.y + 5, 42, 18 }, ps[i], pl[i], UI.voice);
    DrawRectangle((int)r.x + 1, (int)r.y + 28, (int)r.width - 2, 1, UI.border);
    Rectangle c = { r.x + 8, r.y + 36, r.width - 16, r.height - 44 };
    int on = g_mod_tab == 0 || sec_on(sec);
    if (g_mod_tab > 0) {
        Rectangle b = { c.x, c.y, 60, 22 };
        if (ui_button("modon", b, on ? "On" : "Off", on)) {
            sec_set_on(sec, !on);
            structural();
            return;
        }
    }
    float dy = g_mod_tab > 0 ? 28 : 0, dw = c.width * 0.36f;
    Rectangle disp = { c.x, c.y + dy, dw, c.height - dy };
    if (is_lfo) {
        lfo_preview(&g_lfo_pv[g_mod_tab - 2], bk_json_get(item(), sec));
        draw_wave(disp, &g_lfo_pv[g_mod_tab - 2], on ? col : UI.text_dim, -1.1f, 1.1f);
    } else {
        env_display(disp, sec, on ? col : UI.text_dim);
    }
    flow_t f = { { c.x + dw + 8, c.y, c.width - dw - 8, c.height }, c.x + dw + 8, c.y };
    if (is_lfo) unit_knobs(&f, &bk_lfo_class, sec, NULL, col);
    else unit_knobs(&f, &bk_env_adsr_class, sec, k_env_skip, col);
    if (!on) DrawRectangleRounded((Rectangle){ r.x, r.y + 30, r.width, r.height - 30 }, 0.04f, 6, ui_fade(UI.bg, 0.45f));
}

static char g_macro_edit[4][48];
static int g_macro_editing = -1;

static void macro_panel(Rectangle r) {
    Rectangle c = ui_panel(r, "MACROS", UI.macro);
    float w = c.width / 4;
    for (int i = 0; i < 4; i++) {
        char path[32], live[16], name[48], id[16];
        snprintf(path, sizeof(path), "macros.macro%d", i + 1);
        snprintf(live, sizeof(live), "macro%d", i + 1);
        snprintf(name, sizeof(name), "Macro %d", i + 1);
        const char *nm = bk_json_string(bk_json_get(obj_at(path, 0), "name"), name);
        Rectangle k = { c.x + i * w + (w - 56) / 2, c.y + 4, 56, 80 };
        knob(k, path, "value", &k_macro, live, " ", UI.macro);
        Rectangle lr = { c.x + i * w + 4, c.y + 86, w - 8, 22 };
        snprintf(id, sizeof(id), "mn%d", i);
        if (g_macro_editing == i) {
            int res = ui_textbox(id, lr, g_macro_edit[i], sizeof(g_macro_edit[i]));
            if (res & UI_COMMIT) {
                bk_json *o = obj_at(path, 1);
                if (g_macro_edit[i][0]) bk_json_set_string(o, "name", g_macro_edit[i]);
                else bk_json_remove(o, "name");
                g_macro_editing = -1;
                structural();   /* the name is the param's */
            }
        } else {
            ui_text_center(nm, lr, 12, UI.text, 0);
            if (CheckCollisionPointRec(GetMousePosition(), lr) && !ui_blocked()) {
                ui_tooltip("Double-click to rename");
                static double last;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    if (GetTime() - last < 0.35) {
                        g_macro_editing = i;
                        snprintf(g_macro_edit[i], sizeof(g_macro_edit[i]), "%s", nm);
                    }
                    last = GetTime();
                }
            }
        }
        char pl[8];
        snprintf(pl, sizeof(pl), "M%d", i + 1);
        snprintf(id, sizeof(id), "md%d", i);
        ui_drag_source(id, (Rectangle){ c.x + i * w + (w - 34) / 2, c.y + 112, 34, 18 }, live, pl, UI.macro);
    }
}

static void synth_tab(Rectangle area) {
    float g = 8, x = area.x, y = area.y, W = area.width, H = area.height;
    float h1 = 196, h2 = 196, h3 = H - h1 - h2 - 2 * g;
    float ow = 336, sw = 150;
    osc_panel((Rectangle){ x, y, ow, h1 }, 0);
    osc_panel((Rectangle){ x + ow + g, y, ow, h1 }, 1);
    sub_noise_panel((Rectangle){ x + 2 * (ow + g), y, sw, h1 });
    voice_panel((Rectangle){ x + 2 * (ow + g) + sw + g, y, W - 2 * (ow + g) - sw - g, h1 });
    y += h1 + g;
    float rw = 96;
    filter_panel((Rectangle){ x, y, ow, h2 }, 0);
    routing_panel((Rectangle){ x + ow + g, y, rw, h2 });
    filter_panel((Rectangle){ x + ow + rw + 2 * g, y, ow, h2 }, 1);
    float ax = x + 2 * ow + rw + 3 * g;
    amp_panel((Rectangle){ ax, y, W - (ax - x), h2 });
    y += h2 + g;
    float mw = W * 0.6f;
    mod_panel((Rectangle){ x, y, mw, h3 });
    macro_panel((Rectangle){ x + mw + g, y, W - mw - g, h3 });
}

/* ── The matrix ───────────────────────────────────────────────────── */

static char g_target_ids[256][64], g_target_names[256][64];
static const char *g_target_list[256];
static int g_num_targets;

static void gather_targets(void) {
    g_num_targets = 0;
    if (!g_live) return;
    const bk_unit_class *c = g_live->cls;
    for (int i = 0; i < c->num_params && g_num_targets < 256; i++) {
        if (!modulatable(c->params[i].id)) continue;
        snprintf(g_target_ids[g_num_targets], 64, "%s", c->params[i].id);
        snprintf(g_target_names[g_num_targets], 64, "%s", c->params[i].name);
        g_target_list[g_num_targets] = g_target_names[g_num_targets];
        g_num_targets++;
    }
}

static void matrix_tab(Rectangle area) {
    Rectangle c = ui_panel((Rectangle){ area.x, area.y, fminf(area.width, 900), area.height }, "MODULATION MATRIX", UI.lfo);
    gather_targets();
    bk_json *m = bk_json_get(item(), "matrix");
    float rh = 40, y = c.y + 26;
    ui_text("Source", c.x + 40, c.y + 2, 12, UI.text_dim, 1);
    ui_text("Target", c.x + 220, c.y + 2, 12, UI.text_dim, 1);
    ui_text("Amount", c.x + 520, c.y + 2, 12, UI.text_dim, 1);
    static const char *src_names[16];
    for (int i = 0; i < bk_synth_source_count(); i++) src_names[i] = k_source_names[i];
    for (int i = 0; i < bk_json_size(m); i++, y += rh) {
        bk_json *s = bk_json_at(m, i);
        char id[32], num[8];
        snprintf(num, sizeof(num), "%d", i + 1);
        ui_text(num, c.x + 8, y + 5, 14, UI.text_dim, 1);
        const char *src = bk_json_string(bk_json_get(s, "source"), "");
        int si = source_index(src);
        snprintf(id, sizeof(id), "ms%d", i);
        if (ui_dropdown(id, (Rectangle){ c.x + 40, y, 170, 26 }, src_names, bk_synth_source_count(), &si,
                        source_color(src))) {
            bk_json_set_string(s, "source", bk_synth_source(si));
            structural();
            return;
        }
        const char *tgt = bk_json_string(bk_json_get(s, "target"), "");
        int ti = -1;
        for (int k = 0; k < g_num_targets; k++)
            if (!strcmp(g_target_ids[k], tgt)) ti = k;
        snprintf(id, sizeof(id), "mt%d", i);
        if (ti < 0) {   /* a target the built synth lacks (or the build failed) */
            Rectangle tr = { c.x + 220, y, 290, 26 };
            DrawRectangleRounded(tr, 0.25f, 4, UI.knob);
            ui_text_fit(tgt, tr.x + 8, tr.y + 6, tr.width - 16, 13, UI.warn, 0);
        } else if (ui_dropdown(id, (Rectangle){ c.x + 220, y, 290, 26 }, g_target_list, g_num_targets, &ti, UI.lfo)) {
            bk_json_set_string(s, "target", g_target_ids[ti]);
            structural();
            return;
        }
        float amt = (float)bk_json_number(bk_json_get(s, "amount"), 0.0);
        snprintf(id, sizeof(id), "ma%d", i);
        int res = ui_slider_bipolar(id, (Rectangle){ c.x + 520, y + 4, 220, 18 }, &amt, source_color(src));
        if (res & UI_CHANGED) {
            bk_json_set_number(s, "amount", tidy(amt));
            g_dirty = 1;
            char live[16];
            snprintf(live, sizeof(live), "mod%d.amount", i + 1);
            live_set(live, amt);
        }
        if (res & UI_COMMIT) commit();
        char val[16];
        snprintf(val, sizeof(val), "%+.3f", amt);
        ui_text(val, c.x + 752, y + 5, 13, UI.text, 0);
        snprintf(id, sizeof(id), "mx%d", i);
        if (ui_button(id, (Rectangle){ c.x + c.width - 34, y, 26, 26 }, "x", 0)) {
            bk_json_remove_at(m, i);
            structural();
            return;
        }
    }
    if (bk_json_size(m) < 8 && ui_button("madd", (Rectangle){ c.x + 40, y + 6, 140, 28 }, "+ Add slot", 0)) {
        if (!m) m = bk_json_set(item(), "matrix", bk_json_array());
        bk_json *s = bk_json_append(m, bk_json_object());
        bk_json_set_string(s, "source", "lfo1");
        bk_json_set_string(s, "target", "filter2.cutoff");
        bk_json_set_number(s, "amount", 0.0);
        if (!sec_on("lfo1")) sec_set_on("lfo1", 1);
        structural();
        return;
    }
    ui_text("Drag a source (a panel title, VEL / KEY / RND, a macro's M pill) onto any knob to add a slot.",
            c.x + 8, c.y + c.height - 18, 12, UI.text_dim, 0);
}

/* ── Effects ──────────────────────────────────────────────────────── */

static void fx_slot(Rectangle r, int i) {
    bk_json *fx = bk_json_get(item(), "fx");
    bk_json *f = bk_json_at(fx, i);
    char id[32], title[48], path[16], live[16];
    if (!f) {   /* empty: an add menu */
        DrawRectangleRounded(r, 0.04f, 6, ui_fade(UI.panel, 0.5f));
        DrawRectangleRoundedLinesEx(r, 0.04f, 6, 1.0f, UI.border);
        if (i != bk_json_size(fx)) return;
        static const char *names[32];
        names[0] = "+ Add effect";
        for (int k = 0; k < bk_synth_type_count(BK_SYNTH_FX); k++) names[k + 1] = bk_synth_type_name(BK_SYNTH_FX, k);
        int sel = 0;
        if (ui_dropdown("fxadd", (Rectangle){ r.x + (r.width - 160) / 2, r.y + r.height / 2 - 13, 160, 26 }, names,
                        bk_synth_type_count(BK_SYNTH_FX) + 1, &sel, UI.fx) && sel > 0) {
            if (!fx) fx = bk_json_set(item(), "fx", bk_json_array());
            bk_json *n = bk_json_append(fx, bk_json_object());
            bk_json_set_string(n, "type", bk_synth_type_id(BK_SYNTH_FX, sel - 1));
            structural();
        }
        return;
    }
    const char *type = bk_json_string(bk_json_get(f, "type"), "");
    int ti = bk_synth_type_find(BK_SYNTH_FX, type);
    int on = bk_json_boolean(bk_json_get(f, "on"), 1);
    snprintf(title, sizeof(title), "FX %d", i + 1);
    snprintf(id, sizeof(id), "fx%d", i);
    Rectangle c;
    if (ui_panel_toggle(r, id, title, UI.fx, &on, NULL, &c)) {
        if (on) bk_json_remove(f, "on");
        else bk_json_set_bool(f, "on", 0);
        structural();
        return;
    }
    /* move and remove */
    float bx = r.x + r.width - 26;
    snprintf(id, sizeof(id), "fxx%d", i);
    if (ui_button(id, (Rectangle){ bx, r.y + 3, 20, 18 }, "x", 0)) { bk_json_remove_at(fx, i); structural(); return; }
    snprintf(id, sizeof(id), "fxr%d", i);
    if (i + 1 < bk_json_size(fx) && ui_button(id, (Rectangle){ bx - 24, r.y + 3, 20, 18 }, ">", 0)) {
        bk_json_move(fx, i, i + 1);
        structural();
        return;
    }
    snprintf(id, sizeof(id), "fxl%d", i);
    if (i > 0 && ui_button(id, (Rectangle){ bx - 48, r.y + 3, 20, 18 }, "<", 0)) {
        bk_json_move(fx, i, i - 1);
        structural();
        return;
    }
    if (ti < 0) {
        ui_text("unknown effect", c.x, c.y + 4, 13, UI.warn, 0);
        return;
    }
    static const char *names[32];
    for (int k = 0; k < bk_synth_type_count(BK_SYNTH_FX); k++) names[k] = bk_synth_type_name(BK_SYNTH_FX, k);
    int sel = ti;
    snprintf(id, sizeof(id), "fxt%d", i);
    if (ui_dropdown(id, (Rectangle){ c.x, c.y, 160, 24 }, names, bk_synth_type_count(BK_SYNTH_FX), &sel, UI.fx)) {
        /* a new type keeps nothing but "on" */
        bk_json *n = bk_json_object();
        bk_json_set_string(n, "type", bk_synth_type_id(BK_SYNTH_FX, sel));
        if (!on) bk_json_set_bool(n, "on", 0);
        bk_json_remove_at(fx, i);
        bk_json_insert(fx, i, NULL, n);
        structural();
        return;
    }
    snprintf(path, sizeof(path), "fx.%d", i);
    snprintf(live, sizeof(live), "fx%d", i + 1);
    flow_t fl = { { c.x, c.y + 32, c.width, c.height - 32 }, c.x, c.y + 32 };
    type_knobs(&fl, BK_SYNTH_FX, ti, path, live, UI.fx);
    if (!on) DrawRectangleRounded(r, 0.04f, 6, ui_fade(UI.bg, 0.45f));
}

static void fx_tab(Rectangle area) {
    float g = 8, w = (area.width - 2 * g) / 3, h = (area.height - g) / 2;
    for (int i = 0; i < 6; i++)
        fx_slot((Rectangle){ area.x + (i % 3) * (w + g), area.y + (i / 3) * (h + g), w, h }, i);
}

/* ── Keyboard, piano, scope ───────────────────────────────────────── */

static int g_held[512];       /* raylib key -> note + 1 */
static int g_piano_note = -1;
static unsigned char g_note_on[128];

static void note_on(int note) {
    if (note < 0 || note > 127 || !g_live) return;
    bk_engine_note_on(g_live->eng, 0, (float)note, g_velocity, BK_NOW);
    g_note_on[note]++;
}

static void note_off(int note) {
    if (note < 0 || note > 127 || !g_live) return;
    bk_engine_note_off(g_live->eng, 0, (float)note, BK_NOW);
    if (g_note_on[note]) g_note_on[note]--;
}

static void keyboard_input(void) {
    static const int lower[] = { KEY_Z, KEY_S, KEY_X, KEY_D, KEY_C, KEY_V, KEY_G, KEY_B, KEY_H, KEY_N, KEY_J, KEY_M, KEY_COMMA };
    static const int upper[] = { KEY_Q, KEY_TWO, KEY_W, KEY_THREE, KEY_E, KEY_R, KEY_FIVE, KEY_T, KEY_SIX, KEY_Y,
                                 KEY_SEVEN, KEY_U, KEY_I, KEY_NINE, KEY_O, KEY_ZERO, KEY_P };
    int mod = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER) || IsKeyDown(KEY_LEFT_CONTROL) ||
              IsKeyDown(KEY_RIGHT_CONTROL);
    if (ui_keyboard_taken() || mod) return;
    int base = g_octave * 12;
    for (int pass = 0; pass < 2; pass++) {
        const int *keys = pass ? upper : lower;
        int n = pass ? (int)(sizeof(upper) / sizeof(upper[0])) : (int)(sizeof(lower) / sizeof(lower[0]));
        for (int i = 0; i < n; i++) {
            int k = keys[i];
            if (IsKeyPressed(k) && !g_held[k]) {
                int note = base + i + pass * 12;
                g_held[k] = note + 1;
                note_on(note);
            }
            if (IsKeyReleased(k) && g_held[k]) {
                note_off(g_held[k] - 1);
                g_held[k] = 0;
            }
        }
    }
    if (IsKeyPressed(KEY_LEFT) && g_octave > 1) g_octave--;
    if (IsKeyPressed(KEY_RIGHT) && g_octave < 8) g_octave++;
    if (IsKeyPressed(KEY_UP)) g_velocity = fminf(1.0f, g_velocity + 0.1f);
    if (IsKeyPressed(KEY_DOWN)) g_velocity = fmaxf(0.1f, g_velocity - 0.1f);
    if (IsKeyPressed(KEY_SPACE)) set_playing(!g_playing);
}

static void all_notes_off(void) {
    for (int k = 0; k < 512; k++)
        if (g_held[k]) { note_off(g_held[k] - 1); g_held[k] = 0; }
    if (g_piano_note >= 0) { note_off(g_piano_note); g_piano_note = -1; }
    memset(g_note_on, 0, sizeof(g_note_on));
}

static int is_black(int n) { int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

static void piano(Rectangle r) {
    const int lo = 24, hi = 108;
    int whites = 0;
    for (int n = lo; n < hi; n++) whites += !is_black(n);
    float ww = r.width / whites;
    Vector2 m = GetMousePosition();
    int hover_note = -1;
    /* white keys, then black on top (and hit first) */
    float x = r.x;
    float wx[128];
    for (int n = lo; n < hi; n++) {
        if (is_black(n)) continue;
        wx[n] = x;
        x += ww;
    }
    for (int n = lo; n < hi; n++) {
        if (!is_black(n)) continue;
        Rectangle k = { wx[n - 1] + ww * 0.65f, r.y, ww * 0.7f, r.height * 0.6f };
        if (CheckCollisionPointRec(m, k)) hover_note = n;
    }
    if (hover_note < 0)
        for (int n = lo; n < hi; n++)
            if (!is_black(n) && CheckCollisionPointRec(m, (Rectangle){ wx[n], r.y, ww, r.height })) hover_note = n;
    int base = g_octave * 12;
    for (int n = lo; n < hi; n++) {
        if (is_black(n)) continue;
        Rectangle k = { wx[n] + 0.5f, r.y, ww - 1, r.height };
        Color c = g_note_on[n] ? UI.accent : (n >= base && n <= base + 28) ? (Color){ 214, 218, 226, 255 }
                                                                           : (Color){ 170, 174, 184, 255 };
        DrawRectangleRounded(k, 0.12f, 3, c);
        if (n % 12 == 0) {
            char t[8];
            snprintf(t, sizeof(t), "C%d", n / 12 - 1);
            ui_text(t, k.x + 3, k.y + k.height - 15, 10, (Color){ 60, 64, 72, 255 }, 0);
        }
    }
    for (int n = lo; n < hi; n++) {
        if (!is_black(n)) continue;
        Rectangle k = { wx[n - 1] + ww * 0.65f, r.y, ww * 0.7f, r.height * 0.6f };
        DrawRectangleRounded(k, 0.15f, 3, g_note_on[n] ? UI.accent : (Color){ 26, 28, 32, 255 });
    }
    if (!ui_blocked() && CheckCollisionPointRec(m, r)) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && hover_note >= 0) {
            g_piano_note = hover_note;
            note_on(hover_note);
        } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && g_piano_note >= 0 && hover_note >= 0 &&
                   hover_note != g_piano_note) {
            note_off(g_piano_note);
            g_piano_note = hover_note;
            note_on(hover_note);
        }
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && g_piano_note >= 0) {
        note_off(g_piano_note);
        g_piano_note = -1;
    }
}

static void scope(Rectangle r) {
    DrawRectangleRounded(r, 0.06f, 4, UI.bg);
    DrawRectangleRoundedLinesEx(r, 0.06f, 4, 1.0f, UI.border);
    unsigned pos = ALOAD(g_scope_pos);
    int n = 600;
    /* a rising zero crossing in the window before the latest n samples */
    unsigned start = pos - (unsigned)n - 1;
    for (unsigned k = 0; k < 1200; k++) {
        unsigned i = pos - (unsigned)n - 1 - k;
        if (g_scope[(i - 1) & (SCOPE_N - 1)] < 0.0f && g_scope[i & (SCOPE_N - 1)] >= 0.0f) { start = i; break; }
    }
    float cy = r.y + r.height / 2;
    Vector2 prev = { 0 };
    for (int i = 0; i < n; i++) {
        float v = g_scope[(start + (unsigned)i) & (SCOPE_N - 1)];
        Vector2 p = { r.x + 4 + (r.width - 8) * i / (n - 1), cy - clampf(v, -1, 1) * (r.height / 2 - 4) };
        if (i) DrawLineEx(prev, p, 1.4f, UI.accent);
        prev = p;
    }
    /* the peak meter */
    static float shown;
    float pk = g_peak;
    g_peak = 0.0f;
    shown = pk > shown ? pk : shown * 0.92f;
    float mh = (r.height - 8) * clampf(shown, 0, 1);
    DrawRectangle((int)(r.x + r.width - 8), (int)(r.y + r.height - 4 - mh), 4, (int)mh,
                  shown > 0.98f ? UI.warn : UI.env);
}

/* ── The top bar ──────────────────────────────────────────────────── */

static char g_rename[64];
static int g_renaming;
static double g_delete_armed = -100.0;

static int valid_name(const char *s) {
    if (!*s) return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_')) return 0;
    return 1;
}

static void unique_name(const char *base, char *out, size_t n) {
    snprintf(out, n, "%s", base);
    for (int k = 2; bk_library_item(g_doc, out); k++) snprintf(out, n, "%s_%d", base, k);
}

static void do_undo(int redo) {
    bk_json **from = redo ? g_redo : g_undo, **to = redo ? g_undo : g_redo;
    int *nf = redo ? &g_nredo : &g_nundo, *nt = redo ? &g_nundo : &g_nredo;
    if (*nf == 0) return;
    commit();   /* anything pending becomes a step first */
    if (*nf == 0) return;
    stack_push(to, nt, g_last);
    g_last = from[--*nf];
    restore(g_last);
    if (!item() || !is_synth(item())) {
        char names[1][64];
        if (synth_names(names, 1)) snprintf(g_cur, sizeof(g_cur), "%s", names[0]);
    }
    rebuild();
    status(0, "%s", redo ? "redo" : "undo");
}

static void top_bar(Rectangle r) {
    DrawRectangleRec(r, UI.header);
    DrawRectangle((int)r.x, (int)(r.y + r.height - 1), (int)r.width, 1, UI.border);
    float x = r.x + 14, cy = r.y + (r.height - 28) / 2;
    x += ui_text("bekkr", x, r.y + 12, 20, UI.accent, 1) + 6;
    x += ui_text("synth", x, r.y + 12, 20, UI.text, 1) + 18;
    /* the synths */
    static char names[MAX_SYNTHS][64];
    static const char *list[MAX_SYNTHS];
    int n = synth_names(names, MAX_SYNTHS), cur = 0;
    for (int i = 0; i < n; i++) {
        list[i] = names[i];
        if (!strcmp(names[i], g_cur)) cur = i;
    }
    if (ui_button("prev", (Rectangle){ x, cy, 26, 28 }, "<", 0) && n) { all_notes_off(); select_synth(names[(cur + n - 1) % n]); }
    x += 30;
    if (g_renaming) {
        int res = ui_textbox("rename", (Rectangle){ x, cy, 220, 28 }, g_rename, sizeof(g_rename));
        if (res & UI_COMMIT) {
            g_renaming = 0;
            if (strcmp(g_rename, g_cur) != 0) {
                if (!valid_name(g_rename)) status(1, "'%s': use letters, digits and _", g_rename);
                else if (bk_library_item(g_doc, g_rename)) status(1, "'%s' is taken", g_rename);
                else {
                    bk_json_rename(items(), g_cur, g_rename);
                    snprintf(g_cur, sizeof(g_cur), "%s", g_rename);
                    structural();
                }
            }
        }
    } else {
        int sel = cur;
        if (ui_dropdown("synths", (Rectangle){ x, cy, 220, 28 }, list, n, &sel, UI.accent) && sel != cur) {
            all_notes_off();
            select_synth(names[sel]);
        }
    }
    x += 224;
    if (ui_button("next", (Rectangle){ x, cy, 26, 28 }, ">", 0) && n) { all_notes_off(); select_synth(names[(cur + 1) % n]); }
    x += 36;
    char nm[64];
    if (ui_button("new", (Rectangle){ x, cy, 50, 28 }, "New", 0)) {
        unique_name("synth", nm, sizeof(nm));
        bk_json_set(items(), nm, init_synth());
        snprintf(g_cur, sizeof(g_cur), "%s", nm);
        structural();
    }
    x += 54;
    if (ui_button("dup", (Rectangle){ x, cy, 50, 28 }, "Copy", 0)) {
        char base[64];
        snprintf(base, sizeof(base), "%.56s_copy", g_cur);
        unique_name(base, nm, sizeof(nm));
        bk_json_set(items(), nm, bk_json_clone(item()));
        snprintf(g_cur, sizeof(g_cur), "%s", nm);
        structural();
    }
    x += 54;
    if (ui_button("ren", (Rectangle){ x, cy, 64, 28 }, "Rename", g_renaming)) {
        g_renaming = 1;
        snprintf(g_rename, sizeof(g_rename), "%s", g_cur);
    }
    x += 68;
    int armed = GetTime() - g_delete_armed < 2.5;
    if (ui_button("del", (Rectangle){ x, cy, 60, 28 }, armed ? "Sure?" : "Delete", armed)) {
        if (n <= 1) status(1, "%s", "the last synth stays");
        else if (!armed) g_delete_armed = GetTime();
        else {
            all_notes_off();
            bk_json_remove(items(), g_cur);
            g_delete_armed = 0;
            snprintf(g_cur, sizeof(g_cur), "%s", names[cur == 0 ? 1 : cur - 1]);
            structural();
        }
    }
    x += 76;
    if (ui_button("undo", (Rectangle){ x, cy, 50, 28 }, "Undo", 0)) do_undo(0);
    x += 54;
    if (ui_button("redo", (Rectangle){ x, cy, 50, 28 }, "Redo", 0)) do_undo(1);
    x += 54;
    if (ui_button("save", (Rectangle){ x, cy, 56, 28 }, "Save", g_dirty)) save_file();
    /* transport, from the right */
    float rx = r.x + r.width - 14;
    rx -= 110;
    if (ui_stepper("tempo", (Rectangle){ rx, cy, 110, 28 }, &g_tempo, 40, 240, NULL, "%d BPM") && g_live)
        bk_engine_tempo(g_live->eng, g_tempo, BK_NOW);
    rx -= 70;
    if (ui_button("play", (Rectangle){ rx, cy, 64, 28 }, g_playing ? "Stop" : "Play", g_playing)) set_playing(!g_playing);
    rx -= 184;
    int sel = g_loop;
    if (ui_dropdown("loop", (Rectangle){ rx, cy, 178, 28 }, g_loop_list, g_num_loops, &sel, UI.accent)) {
        g_loop = sel;
        if (g_loop > 0) {
            g_tempo = (int)bk_json_number(bk_json_path(bk_library_item(g_loops, g_loop_names[g_loop]), "ui.tempo"), g_tempo);
            set_playing(1);
        } else {
            set_playing(0);
        }
    }
    rx -= 64;
    static float master_norm = 0.8f;
    char mv[16];
    snprintf(mv, sizeof(mv), "%.0f%%", master_norm * 100);
    if (ui_knob("master", (Rectangle){ rx + 14, r.y + 4, 36, r.height - 8 + 26 }, &master_norm, 0.8f, NULL, mv,
                UI.accent, NULL, 0))
        g_master = master_norm * master_norm * 1.25f;
}

/* ── Main ─────────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_WINDOW_HIGHDPI | FLAG_VSYNC_HINT);
    InitWindow(1340, 860, "bekkr synth");
    SetWindowMinSize(1240, 800);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    ui_init();

    InitAudioDevice();
    SetAudioStreamBufferSizeDefault(BLOCK);
    AudioStream stream = LoadAudioStream((unsigned)SR, 32, 2);
    SetAudioStreamCallback(stream, audio_cb);
    PlayAudioStream(stream);

    load_loops();
    char path[1024];
    if (argc > 1) snprintf(path, sizeof(path), "%s", argv[1]);
    else snprintf(path, sizeof(path), "%s/tools/patch_designer/presets.json", PD_SOURCE_DIR);
    if (!open_file(path)) open_file("untitled.json");

    while (!WindowShouldClose()) {
        /* shortcuts */
        int cmd = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER) || IsKeyDown(KEY_LEFT_CONTROL) ||
                  IsKeyDown(KEY_RIGHT_CONTROL);
        int shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        if (cmd && IsKeyPressed(KEY_S)) save_file();
        if (cmd && IsKeyPressed(KEY_Z)) do_undo(shift);
        if (cmd && IsKeyPressed(KEY_Y)) do_undo(1);
        if (IsFileDropped()) {
            FilePathList fl = LoadDroppedFiles();
            if (fl.count > 0) {
                all_notes_off();
                open_file(fl.paths[0]);
            }
            UnloadDroppedFiles(fl);
        }
        keyboard_input();

        if (g_live) {
            bk_engine_collect(g_live->eng);
            bk_library_update(g_loops, g_live->eng);
        }
        collect_builds();

        char title[1200];
        snprintf(title, sizeof(title), "%s%s - bekkr synth", GetFileName(g_path), g_dirty ? " *" : "");
        static char shown_title[1200];
        if (strcmp(title, shown_title) != 0) {
            SetWindowTitle(title);
            snprintf(shown_title, sizeof(shown_title), "%s", title);
        }

        BeginDrawing();
        ClearBackground(UI.bg);
        ui_begin();
        float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
        top_bar((Rectangle){ 0, 0, W, 48 });
        static const char *const tabs[] = { "SYNTH", "MATRIX", "FX" };
        ui_tabs("tabs", (Rectangle){ 10, 52, 400, 30 }, tabs, 3, &g_tab);
        if (g_status[0] && GetTime() - g_status_time < 8.0) {
            float a = (float)fmin(1.0, 8.0 - (GetTime() - g_status_time));
            ui_text_fit(g_status, 420, 60, W - 440, 13, ui_fade(g_status_bad ? UI.warn : UI.text_dim, a), 0);
        } else if (g_build_error[0]) {
            ui_text_fit(g_build_error, 420, 60, W - 440, 13, UI.warn, 0);
        }
        Rectangle area = { 10, 88, W - 20, H - 88 - 120 };
        if (g_tab == 0) synth_tab(area);
        else if (g_tab == 1) matrix_tab(area);
        else fx_tab(area);
        /* bottom: piano and scope */
        float by = H - 112;
        float sw = 260;
        piano((Rectangle){ 10, by + 18, W - sw - 30, 90 });
        char info[128];
        snprintf(info, sizeof(info), "Keys Z..M / Q..P  -  octave C%d (left / right)  -  velocity %.0f%% (up / down)  -  space: play",
                 g_octave - 1, g_velocity * 100);
        ui_text(info, 12, by, 12, UI.text_dim, 0);
        scope((Rectangle){ W - sw - 10, by + 4, sw, 104 });
        ui_end();
        EndDrawing();
        /* PD_SHOT=file.png [PD_TAB=n] [PD_NOTES=1]: a screenshot after a moment, then quit (for testing) */
        static int frame;
        const char *shot = getenv("PD_SHOT");
        if (shot) {
            frame++;
            if (frame == 2 && getenv("PD_TAB")) g_tab = atoi(getenv("PD_TAB"));
            if (frame == 5 && getenv("PD_NOTES")) { note_on(57); note_on(64); }
            if (frame == 40) {
                TakeScreenshot(shot);
                break;
            }
        }
    }

    all_notes_off();
    UnloadAudioStream(stream);   /* the callback stops before builds go */
    CloseAudioDevice();
    g_live = NULL;
    ASTORE(g_ack, (bk_engine *)NULL);
    AXCHG(g_next, (bk_engine *)NULL);
    collect_builds();
    stack_clear(g_undo, &g_nundo);
    stack_clear(g_redo, &g_nredo);
    bk_json_free(g_last);
    for (int i = 0; i < 2; i++) {
        bk_json_free(g_osc_pv[i].snap);
        bk_json_free(g_flt_pv[i].snap);
        bk_json_free(g_lfo_pv[i].snap);
    }
    bk_library_free(g_doc);
    bk_library_free(g_loops);
    ui_shutdown();
    CloseWindow();
    return 0;
}
