/*
 * Library (sound worlds as data) tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define LIB_FRAMES 24000

/* The chord bell, written out: must sound exactly like bk_bell_build(). */
static const char *k_doc =
    "// a test library\n"
    "{\n"
    "  \"bekkr\": 1,\n"
    "  \"items\": {\n"
    "    \"bell_voice\": {\n"
    "      \"kind\": \"patch\", \"name\": \"Bell Voice\", \"category\": \"voice\",\n"
    "      \"nodes\": {\n"
    "        \"fm\":    { \"unit\": \"fm_osc\", \"params\": { \"ratio\": 2, \"index\": 4, \"glide\": 0.045 } },\n"
    "        \"env\":   { \"unit\": \"env_adsr\", \"params\": { \"attack\": 0.005, \"sustain\": 1, \"release\": 0.4,\n"
    "                                               \"velocity\": 1, \"trigger\": \"legato\" } },\n"
    "        \"amp\":   { \"unit\": \"vca\", \"params\": { \"gain\": 0 } },\n"
    "        \"level\": { \"unit\": \"vca\", \"params\": { \"gain\": 0.3872983346207417 } },\n"
    "      },\n"
    "      \"outputs\": [\"out\"],\n"
    "      \"wires\": [[\"fm.out\", \"amp.in\"], [\"amp.out\", \"level.in\"], [\"level.out\", \"patch.out\"]],\n"
    "      \"mods\": [[\"env.env\", \"amp.gain\", 1]],\n"
    "      \"params\": [\n"
    "        { \"id\": \"ratio\", \"name\": \"Ratio\", \"param\": \"fm.ratio\" },\n"
    "        { \"id\": \"index\", \"name\": \"Index\", \"param\": \"fm.index\" },\n"
    "        { \"id\": \"glide\", \"name\": \"Glide\", \"param\": \"fm.glide\" },\n"
    "        { \"id\": \"level\", \"name\": \"Level\", \"param\": \"level.gain\" },\n"
    "        { \"id\": \"attack\", \"name\": \"Attack\", \"param\": \"env.attack\" },\n"
    "        { \"id\": \"release\", \"name\": \"Release\", \"param\": \"env.release\" },\n"
    "      ],\n"
    "      \"ui\": { \"nodes\": { \"fm\": [40, 80] }, \"color\": \"#c08040\" }\n"
    "    },\n"
    "    \"bell\": { \"kind\": \"poly\", \"voice\": \"bell_voice\", \"voices\": 8 },\n"
    "    \"soft_bell\": { \"kind\": \"poly\", \"voice\": \"bell_voice\", \"voices\": 8,\n"
    "                   \"params\": { \"release\": 2.0, \"poly_steal\": \"oldest\" } },\n"
    "    \"echo\": { \"kind\": \"unit\", \"unit\": \"delay\", \"params\": { \"time\": 0.375, \"mix\": 1 } },\n"
    "    \"pad\": { \"kind\": \"preset\", \"preset\": \"pad\" },\n"
    "    \"effects\": { \"kind\": \"sfx\", \"voices\": 8, \"effects\": {\n"
    "      \"coin\": { \"recipe\": \"coin\" },\n"
    "      \"ding\": { \"voice\": \"bell_voice\", \"key\": 72, \"cooldown\": 0.1, \"spatial\": false }\n"
    "    } },\n"
    "    \"main\": { \"kind\": \"mixer\", \"strips\": {\n"
    "      \"lead\": { \"source\": \"bell\", \"level\": -3, \"pan\": -0.2, \"sends\": { \"fx\": -6 } },\n"
    "      \"chords\": { \"source\": \"pad\", \"level\": -9, \"params\": { \"attack\": 0.5 }, \"expose\": [\"attack\"] },\n"
    "      \"sfx\": { \"source\": \"effects\" },\n"
    "      \"fx\": { \"inserts\": { \"echo\": { \"unit\": \"echo\", \"expose\": [\"feedback\"] } } },\n"
    "    } },\n"
    "    \"tune\": { \"kind\": \"sequence\", \"length\": 8, \"mixer\": \"main\",\n"
    "      \"notes\": [[0, 1, 72, 0.8, \"lead\"], [1, 1, 76, 0.7, \"lead\"], [2, 2, 79, 0.9, \"lead\"],\n"
    "                [0, 4, 60, 0.5, \"chords\"], [0, 4, 64, 0.5, \"chords\"]],\n"
    "      \"lanes\": [{ \"param\": \"fx.echo.feedback\", \"points\": [[0, 0.2], [4, 0.6, \"smooth\"]] }],\n"
    "      \"harmony\": [{ \"beat\": 0, \"key\": \"C\", \"scale\": \"major\", \"chord\": [60, 64, 67] }]\n"
    "    },\n"
    "    \"game\": { \"kind\": \"engine\", \"root\": \"main\", \"tempo\": 132, \"play\": true,\n"
    "      \"players\": { \"music\": { \"sequence\": \"tune\" } },\n"
    "      \"harmony\": \"music\",\n"
    "      \"macros\": { \"tension\": { \"value\": 0.5, \"maps\": [\n"
    "        { \"param\": \"lead.level\", \"lo\": -20, \"hi\": 0 },\n"
    "        { \"density\": \"music\", \"lo\": 0, \"hi\": 1 } ] } }\n"
    "    }\n"
    "  }\n"
    "}\n";

/* Renders three notes through `cls`; output channel 0 into `out`. */
static void render(const bk_unit_class *cls, float *out) {
    static float bufs[8][LIB_FRAMES];
    float *outs[8];
    for (int i = 0; i < 8; i++) outs[i] = bufs[i];
    void *u = bk_unit_new(cls, 48000.0f);
    if (!u) { memset(out, 0, sizeof(float) * LIB_FRAMES); return; }
    bk_event ev[4];
    memset(ev, 0, sizeof(ev));
    const float keys[3] = { 60, 64, 67 };
    for (int i = 0; i < 3; i++) {
        ev[i].frame = i * 100;
        ev[i].type = BK_EVENT_NOTE_ON;
        ev[i].value = bk_note_to_hz(keys[i]);
        ev[i].velocity = 0.8f;
    }
    bk_unit_process_events(cls, u, NULL, outs, LIB_FRAMES / 2, ev, 3, NULL);
    ev[0].frame = 0;
    ev[0].type = BK_EVENT_NOTE_OFF;
    bk_unit_process_events(cls, u, NULL, outs, LIB_FRAMES / 2, ev, 1, NULL);
    memcpy(out, bufs[0], sizeof(float) * LIB_FRAMES / 2);
    bk_unit_process_events(cls, u, NULL, outs, LIB_FRAMES / 2, ev, 0, NULL);
    memcpy(out + LIB_FRAMES / 2, bufs[0], sizeof(float) * LIB_FRAMES / 2);
    bk_unit_free(u);
}

static float peak(const float *x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = fabsf(x[i]) > p ? fabsf(x[i]) : p;
    return p;
}

static void test_builds_like_c(void) {
    bk_json_error err;
    bk_library *lib = bk_library_load(k_doc, strlen(k_doc), NULL, &err);
    CHECK(lib != NULL, "loads (%d:%d %s)", err.line, err.column, err.message);
    if (!lib) return;
    static float a[LIB_FRAMES], b[LIB_FRAMES];
    const bk_unit_class *bell = bk_library_class(lib, "bell");
    CHECK(bell != NULL, "bell builds: %s", bk_library_error(lib));
    const bk_unit_class *ref = bk_bell_build();
    if (bell && ref) {
        render(bell, a);
        render(ref, b);
        CHECK(peak(a, LIB_FRAMES) > 0.01f && memcmp(a, b, sizeof(a)) == 0,
              "the bell from data sounds exactly like the bell from C (peak %g)", peak(a, LIB_FRAMES));
    }
    bk_chord_instrument_free(ref);
    CHECK(bk_library_class(lib, "bell") == bell, "built once, then cached");

    /* defaults: a unit item, and a poly over a patch with its own */
    const bk_unit_class *echo = bk_library_class(lib, "echo");
    CHECK(echo && strcmp(echo->id, "echo") == 0 && echo->params[bk_param_find(echo, "time")].def == 0.375f,
          "a unit item carries its defaults");
    if (echo) {
        void *u = bk_unit_new(echo, 48000.0f);
        CHECK(u && echo->get_param(u, bk_param_find(echo, "mix")) == 1.0f, "and sets them on init");
        bk_unit_free(u);
    }
    const bk_unit_class *soft = bk_library_class(lib, "soft_bell");
    CHECK(soft && soft->params[bk_param_find(soft, "poly_steal")].def == (float)BK_POLY_STEAL_OLDEST &&
          soft->params[bk_param_find(soft, "release")].def == 2.0f, "enum params by choice name");
    CHECK(soft && bk_poly_voice(soft) == NULL, "a poly with defaults is a wrapper");
    CHECK(soft && bell && soft->num_outputs == bell->num_outputs, "wrapper keeps the shape");

    /* names to indices */
    CHECK(bk_library_strip(lib, "main", "lead") >= 1 && bk_library_strip(lib, "main", "master") == 0 &&
          bk_library_strip(lib, "main", "nope") == -1, "strip names");
    CHECK(bk_library_effect(lib, "effects", "ding") == 1 && bk_library_player(lib, "game", "music") == 0 &&
          bk_library_macro(lib, "game", "tension") == 0, "effect, player and macro names");

    /* sequences resolve strips and mixer params */
    bk_sequence *s = bk_library_sequence(lib, "tune");
    CHECK(s && bk_sequence_num_notes(s) == 5 && bk_sequence_num_harmonies(s) == 1,
          "sequence: %s", bk_library_error(lib));
    bk_sequence_free(s);

    /* the engine plays it */
    bk_engine *e1 = bk_library_engine(lib, "game", 48000.0f);
    bk_engine *e2 = bk_library_engine(lib, "game", 48000.0f);
    CHECK(e1 && e2, "engine: %s", bk_library_error(lib));
    if (e1 && e2) {
        static float l1[4096], r1[4096], l2[4096], r2[4096];
        float *o1[2] = { l1, r1 }, *o2[2] = { l2, r2 };
        float pk = 0.0f;
        int same = 1;
        for (int blk = 0; blk < 12; blk++) {
            bk_engine_process(e1, NULL, o1, 4096);
            bk_engine_process(e2, NULL, o2, 4096);
            pk = fmaxf(pk, peak(l1, 4096));
            same &= memcmp(l1, l2, sizeof(l1)) == 0 && memcmp(r1, r2, sizeof(r1)) == 0;
        }
        CHECK(pk > 0.01f && same, "engines from data play, the same each time (peak %g)", pk);
        bk_music_time mt;
        bk_engine_time(e1, &mt);
        CHECK(mt.num_macros == 1 && mt.has_harmony && fabs(mt.tempo - 132.0) < 1e-9, "macros, harmony, tempo");
    }
    bk_engine_free(e1);
    bk_engine_free(e2);
    CHECK(bk_library_check(lib, NULL, 0) == 0, "everything checks");
    CHECK(strcmp(bk_library_warnings(lib), "") == 0, "no warnings: %s", bk_library_warnings(lib));
    bk_library_free(lib);
}

static void test_save_and_edit(void) {
    bk_library *lib = bk_library_load(k_doc, strlen(k_doc), NULL, NULL);
    if (!lib) { CHECK(0, "loads"); return; }
    char *t1 = bk_library_save(lib, NULL);
    bk_library *lib2 = bk_library_load(t1, strlen(t1), NULL, NULL);
    char *t2 = lib2 ? bk_library_save(lib2, NULL) : NULL;
    CHECK(t2 && strcmp(t1, t2) == 0 && bk_json_equal(bk_library_doc(lib), bk_library_doc(lib2)),
          "save, load, save: the same text");
    CHECK(strstr(t1, "\"color\": \"#c08040\"") && !strstr(t1, "//"), "ui kept; comments go");
    free(t1);
    free(t2);
    bk_library_free(lib2);

    /* edit: change the voice, reset, rebuild */
    static float a[LIB_FRAMES], b[LIB_FRAMES];
    const bk_unit_class *bell = bk_library_class(lib, "bell");
    if (bell) render(bell, a);
    bk_json_set_number(bk_json_path(bk_library_doc(lib), "items.bell_voice.nodes.fm.params"), "ratio", 3.5);
    bk_library_reset(lib);
    bell = bk_library_class(lib, "bell");
    if (bell) render(bell, b);
    CHECK(bell && memcmp(a, b, sizeof(a)) != 0, "an edit shows after a reset");

    /* a new library, built up in code */
    bk_library *n = bk_library_new(NULL);
    bk_json *items = bk_json_get(bk_library_doc(n), "items");
    bk_json *it = bk_json_set(items, "beep", bk_json_object());
    bk_json_set_string(it, "kind", "unit");
    bk_json_set_string(it, "unit", "osc");
    bk_json_set(it, "params", bk_json_object());
    bk_json_set_string(bk_json_get(it, "params"), "waveform", "square");
    const bk_unit_class *beep = bk_library_class(n, "beep");
    CHECK(beep && beep->params[0 + bk_param_find(beep, "waveform")].def == 3.0f, "built from an edited document");
    char *t = bk_library_save(n, NULL);
    CHECK(t && strncmp(t, "{\n  \"bekkr\": 1,\n  \"items\": {\n    \"beep\": {", 40) == 0, "saved: %s", t);
    free(t);
    bk_library_free(n);
    bk_library_free(lib);
}

static const bk_sample *find_sample(void *user, const char *name) {
    return strcmp(name, "tick.wav") == 0 ? (const bk_sample *)user : NULL;
}

static const bk_unit_class *find_unit(void *user, const char *name) {
    (void)user;
    return strcmp(name, "my_gain") == 0 ? &bk_vca_class : NULL;
}

/* Builds item `name` of the one-item library `items` and returns the error. */
static const char *error_of(const char *items, const char *name, char *buf, size_t size) {
    char doc[2048];
    snprintf(doc, sizeof(doc), "{ \"bekkr\": 1, \"items\": { %s } }", items);
    bk_library *lib = bk_library_load(doc, strlen(doc), NULL, NULL);
    if (!lib) { snprintf(buf, size, "(didn't load)"); return buf; }
    if (bk_library_class(lib, name)) snprintf(buf, size, "(built) %s", bk_library_warnings(lib));
    else snprintf(buf, size, "%s", bk_library_error(lib));
    bk_library_free(lib);
    return buf;
}

static void test_errors(void) {
    char buf[600];
    struct { const char *items, *expect; } cases[] = {
        { "\"p\": { \"kind\": \"patch\", \"nodes\": { \"o\": \"osc\" }, \"outputs\": [\"out\"],"
          " \"wires\": [[\"o.outt\", \"patch.out\"]] }",
          "items.p.wires.0: node 'o' (osc) has no output 'outt'" },
        { "\"p\": { \"kind\": \"patch\", \"nodes\": { \"o\": { \"unit\": \"osc\", \"params\": { \"wave\": 1 } } } }",
          "items.p.nodes.o.params: osc has no param 'wave'" },
        { "\"p\": { \"kind\": \"patch\", \"nodes\": { \"o\": { \"unit\": \"osc\", \"params\": { \"waveform\": \"zig\" } } } }",
          "items.p.nodes.o.params: 'zig' isn't a choice of waveform (sine, triangle, saw, square)" },
        { "\"a\": { \"kind\": \"poly\", \"voice\": \"b\" }, \"b\": { \"kind\": \"patch\", \"nodes\": { \"x\": \"a\" } }",
          "items.a: uses itself (through 'b')" },
        { "\"m\": { \"kind\": \"mixer\", \"strips\": { \"x\": { \"input\": 2, \"to\": \"bus\" } } }",
          "items.m.strips.x: 'to': no bus 'bus'" },
        { "\"u\": { \"kind\": \"unit\", \"unit\": \"nonesuch\" }", "items.u.unit: no unit or item named 'nonesuch'" },
        { "\"s\": { \"kind\": \"sampler\", \"sample\": \"boom.wav\" }", "items.s: sample 'boom.wav' not found" },
        { "\"q\": { \"kind\": \"sequence\" }", "items.q: a sequence isn't a unit" },
        { "\"u\": { \"kind\": \"unit\", \"unit\": \"osc\", \"parms\": {} }",
          "(built) items.u: unknown key 'parms' (ignored)\n" },
        { "\"u\": { \"kind\": \"unit\", \"unit\": \"osc\", \"params\": { \"frequency\": 99999 } }",
          "(built) items.u.params: 99999 is outside frequency's range 1 .. 20000 (clamped)\n" },
    };
    int ok = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const char *name = cases[i].items + 1;
        char nm[16];
        size_t n = strcspn(name, "\"");
        memcpy(nm, name, n);
        nm[n] = 0;
        error_of(cases[i].items, nm, buf, sizeof(buf));
        if (strcmp(buf, cases[i].expect) != 0) { printf("  case %d: %s\n", (int)i, buf); ok = 0; }
    }
    CHECK(ok, "errors and warnings say where and what");

    bk_json_error err;
    CHECK(!bk_library_load("{\"items\": {}}", 13, NULL, &err) && strstr(err.message, "not a bekkr library"),
          "needs the version: %s", err.message);
    CHECK(!bk_library_load("{\"bekkr\": 99, \"items\": {}}", 26, NULL, &err) && strstr(err.message, "newer"),
          "refuses newer versions");
    CHECK(!bk_library_load("{\"bekkr\": 1, \"items\": {", 24, NULL, &err) && err.line == 1, "bad JSON");

    /* the resolver: samples and the host's own units */
    static float data[4800];
    for (int i = 0; i < 4800; i++) data[i] = sinf((float)i * 0.05f) * (1.0f - (float)i / 4800.0f);
    bk_sample smp;
    memset(&smp, 0, sizeof(smp));
    smp.data = data;
    smp.frames = 4800;
    smp.channels = 1;
    smp.sample_rate = 48000.0f;
    smp.root_key = 60.0f;
    bk_library_resolver r = { &smp, find_unit, find_sample };
    const char *doc = "{ \"bekkr\": 1, \"items\": {"
                      " \"tick\": { \"kind\": \"sampler\", \"sample\": \"tick.wav\" },"
                      " \"g\": { \"kind\": \"unit\", \"unit\": \"my_gain\", \"params\": { \"gain\": 0.5 } },"
                      " \"bad\": { \"kind\": \"unit\", \"unit\": \"nope\" } } }";
    bk_library *lib = bk_library_load(doc, strlen(doc), &r, NULL);
    CHECK(lib && bk_library_class(lib, "tick") && bk_library_class(lib, "g"), "resolver: %s", bk_library_error(lib));
    char report[256];
    CHECK(lib && bk_library_check(lib, report, sizeof(report)) == 1 && strstr(report, "items.bad.unit"),
          "check reports what fails: %s", report);
    bk_library_free(lib);
}

/* ── Scores ───────────────────────────────────────────────────────── */

static const char *k_score_doc =
    "{ \"bekkr\": 1, \"items\": {\n"
    "  \"inst\": { \"kind\": \"preset\", \"preset\": \"bell\" },\n"
    "  \"m\": { \"kind\": \"mixer\", \"strips\": {\n"
    "    \"bass\": { \"source\": \"inst\" }, \"chords\": { \"source\": \"inst\" }, \"arp\": { \"source\": \"inst\" },\n"
    "    \"lead\": { \"source\": \"inst\" }, \"hats\": { \"source\": \"inst\" }, \"fill\": { \"source\": \"inst\" } } },\n"
    "  \"tune\": { \"kind\": \"score\", \"length\": 16, \"mixer\": \"m\", \"seed\": 3, \"key\": \"D\", \"scale\": \"minor\",\n"
    "    \"motifs\": { \"idea\": { \"generate\": { \"length\": 4, \"step\": 0.5, \"notes\": 5 } },\n"
    "                \"answer\": { \"from\": \"idea\", \"ops\": [{ \"invert\": true }, { \"end_on\": 0 }] } },\n"
    "    \"parts\": {\n"
    "      \"chords\": { \"make\": \"progression\", \"target\": \"chords\", \"step\": 4,\n"
    "                  \"markov\": { \"count\": 4, \"start\": \"i\", \"end\": \"V\" } },\n"
    "      \"bass\": { \"make\": \"euclid\", \"target\": \"bass\", \"steps\": 8, \"pulses\": 3, \"step\": 0.5, \"note\": \"root\" },\n"
    "      \"arp\": { \"make\": \"arpeggio\", \"target\": \"arp\", \"pattern\": \"up_down\", \"step\": 0.25 },\n"
    "      \"lead\": { \"make\": \"form\", \"target\": \"lead\", \"form\": \"AB\", \"motifs\": [\"idea\", \"answer\"],\n"
    "                \"section\": 8, \"vary\": false, \"fit\": false },\n"
    "      \"hats\": { \"make\": \"rhythm\", \"target\": \"hats\", \"pattern\": \"..x...x.\", \"note\": 80,\n"
    "                \"transform\": [{ \"humanize\": [0.01, 0.2] }, { \"swing\": [0.5, 0.5] }] },\n"
    "      \"fill\": { \"make\": \"walk\", \"target\": \"fill\", \"start\": 12, \"every\": 2, \"offset\": 1 },\n"
    "      \"swell\": { \"make\": \"ramp\", \"param\": \"chords.level\", \"from\": -12, \"to\": 0, \"curve\": \"smooth\" }\n"
    "    } },\n"
    "  \"play\": { \"kind\": \"engine\", \"root\": \"m\", \"tempo\": 240, \"play\": true,\n"
    "    \"players\": { \"music\": { \"score\": \"tune\" } }, \"harmony\": \"music\" }\n"
    "} }\n";

/* Notes of strip `target`, as text, for comparing. */
static void notes_of(const bk_sequence *s, int target, char *out, size_t size) {
    out[0] = 0;
    const bk_seq_note *n = bk_sequence_notes_const(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) {
        if (n[i].target != target) continue;
        size_t len = strlen(out);
        snprintf(out + len, size - len, "%.4f:%.2f:%.0f ", n[i].start, n[i].length, n[i].key);
    }
}

static int count_target(const bk_sequence *s, int target) {
    int c = 0;
    for (int i = 0; i < bk_sequence_num_notes(s); i++) c += bk_sequence_notes_const(s)[i].target == target;
    return c;
}

static void test_scores(void) {
    bk_json_error err;
    bk_library *lib = bk_library_load(k_score_doc, strlen(k_score_doc), NULL, &err);
    CHECK(lib != NULL, "loads (%d:%d %s)", err.line, err.column, err.message);
    if (!lib) return;
    const int bass = bk_library_strip(lib, "m", "bass"), arp = bk_library_strip(lib, "m", "arp"),
              lead = bk_library_strip(lib, "m", "lead"), hats = bk_library_strip(lib, "m", "hats"),
              fill = bk_library_strip(lib, "m", "fill");
    bk_sequence *a0 = bk_library_compose(lib, "tune", 0), *b0 = bk_library_compose(lib, "tune", 0);
    bk_sequence *a1 = bk_library_compose(lib, "tune", 1), *a2 = bk_library_compose(lib, "tune", 2);
    CHECK(a0 && b0 && a1 && a2, "composes: %s", bk_library_error(lib));
    CHECK(strcmp(bk_library_warnings(lib), "") == 0, "no warnings: %s", bk_library_warnings(lib));
    if (!(a0 && b0 && a1 && a2)) return;
    static char x[16384], y[16384];
    int same = 1;
    for (int t = 0; t < 8; t++) {
        notes_of(a0, t, x, sizeof(x));
        notes_of(b0, t, y, sizeof(y));
        same &= strcmp(x, y) == 0;
    }
    CHECK(same && bk_sequence_num_notes(a0) == bk_sequence_num_notes(b0), "a pass is the same every time");
    notes_of(a0, arp, x, sizeof(x));
    notes_of(a1, arp, y, sizeof(y));
    CHECK(strcmp(x, y) != 0, "the next pass is a new take");
    notes_of(a0, lead, x, sizeof(x));
    notes_of(a2, lead, y, sizeof(y));
    CHECK(x[0] && strcmp(x, y) == 0, "a part that doesn't vary stays");
    CHECK(count_target(a0, fill) == 0 && count_target(a2, fill) == 0 && count_target(a1, fill) > 0,
          "every 2, offset 1: odd passes only");
    CHECK(count_target(a0, hats) == 16, "rhythm: the pattern repeats to fill (%d)", count_target(a0, hats));

    /* the harmony: four chords, from i to V, and parts follow it */
    int ok = bk_sequence_num_harmonies(a0) == 4;
    double beat;
    const bk_harmony *h0 = bk_sequence_harmony_marker(a0, 0, &beat);
    const bk_harmony *h3 = bk_sequence_harmony_marker(a0, 3, NULL);
    ok &= h0 && beat == 0.0 && h0->key == 2 && h3 != NULL;
    int has_a = 0;   /* V of D minor is A (C# in harmonic, C in natural): root A */
    for (int i = 0; h3 && i < h3->chord_size; i++) has_a |= h3->chord[i] % 12 == 9;
    CHECK(ok && has_a, "progression: 4 markers, i .. V");
    int follow = 1, nb = 0;
    const bk_seq_note *n = bk_sequence_notes_const(a0);
    for (int i = 0; i < bk_sequence_num_notes(a0); i++) {
        const bk_harmony *h = bk_sequence_harmony_at(a0, n[i].start + 1e-9);
        int pc = ((int)n[i].key % 12 + 12) % 12, in = 0;
        for (int j = 0; h && j < h->chord_size; j++) in |= h->chord[j] % 12 == pc;
        if (n[i].target == arp) follow &= in;
        if (n[i].target == bass) { follow &= in && n[i].key >= 36 && n[i].key < 48; nb++; }
    }
    CHECK(follow && nb == 12, "arpeggio and root bass follow the chords (%d bass notes)", nb);
    CHECK(bk_sequence_num_lanes(a0) == 1 && fabsf(bk_sequence_lane_value(a0, 0, 0.0) + 12.0f) < 1e-4f &&
          fabsf(bk_sequence_lane_value(a0, 0, 16.0)) < 1e-4f, "ramp lane");
    bk_sequence_free(a0); bk_sequence_free(b0); bk_sequence_free(a1); bk_sequence_free(a2);

    /* an engine follows the score: a new pass each time round */
    bk_engine *e = bk_library_engine(lib, "play", 48000.0f);
    CHECK(e != NULL, "engine: %s", bk_library_error(lib));
    if (e) {
        static float l[512], r[512];
        float *o[2] = { l, r };
        float pk = 0.0f;
        /* 16 beats at 240 BPM: 4 s a pass; play 13 s */
        for (int blk = 0; blk < 48000 * 13 / 512; blk++) {
            if (blk % 8 == 0) bk_library_update(lib, e);   /* a game frame every 8 blocks */
            bk_engine_process(e, NULL, o, 512);
            for (int i = 0; i < 512; i++) pk = fmaxf(pk, fabsf(l[i]));
        }
        bk_music_time t;
        bk_engine_time(e, &t);
        uint32_t pass = bk_library_score_pass(lib, e, 0);
        CHECK(pk > 0.01f && pass == 3 && t.switches[0] == 4, "passes follow each other (pass %u, %u switches, peak %g)",
              pass, t.switches[0], pk);
        CHECK(bk_library_play_score(lib, e, 0, NULL, BK_NOW) && bk_library_score_pass(lib, e, 0) == 0, "stop following");
    }
    bk_engine_free(e);
    CHECK(bk_library_check(lib, NULL, 0) == 0, "everything checks: %s", bk_library_error(lib));
    bk_library_free(lib);

    char buf[600];
    struct { const char *parts, *expect; } cases[] = {
        { "\"p\": { \"make\": \"magic\" }", "items.s.parts.p: 'make' is notes, sequence, euclid, rhythm, progression, "
                                          "arpeggio, walk, motif, form, ramp or wave" },
        { "\"p\": { \"make\": \"progression\", \"chords\": [\"I\", \"IX\"] }",
          "items.s.parts.p.chords: a chord is a degree: 0 .. 6 or I, ii, iii, IV, V, vi, vii" },
        { "\"p\": { \"make\": \"motif\", \"motif\": \"nope\" }",
          "items.s.parts.p.motif: no motif 'nope' in the score's \"motifs\"" },
        { "\"p\": { \"make\": \"rhythm\", \"pattern\": \"x.y.\" }", "items.s.parts.p: a pattern is x (hit) and . (rest)" },
        { "\"p\": { \"make\": \"euclid\", \"transform\": [{ \"wobble\": 1 }] }",
          "items.s.parts.p.transform.0: 'wobble': transpose n, transpose_scale n, thin keep, quantize [grid, strength], "
          "swing [grid, amount], humanize [timing, velocity] or velocity [scale, offset]" },
        { "\"p\": { \"make\": \"sequence\", \"sequence\": \"s\" }", "items.s.parts.p: score 's' uses itself" },
    };
    ok = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char doc[1024];
        snprintf(doc, sizeof(doc), "{ \"bekkr\": 1, \"items\": { \"s\": { \"kind\": \"score\", \"parts\": { %s } } } }",
                 cases[i].parts);
        bk_library *l2 = bk_library_load(doc, strlen(doc), NULL, NULL);
        bk_sequence *sq = l2 ? bk_library_compose(l2, "s", 0) : NULL;
        snprintf(buf, sizeof(buf), "%s", sq ? "(composed)" : l2 ? bk_library_error(l2) : "(didn't load)");
        if (strcmp(buf, cases[i].expect) != 0) { printf("  case %d: %s\n", (int)i, buf); ok = 0; }
        bk_sequence_free(sq);
        bk_library_free(l2);
    }
    CHECK(ok, "score errors say where and what");
}

/* ── Synths ───────────────────────────────────────────────────────── */

static const char *k_synth_doc =
    "{ \"bekkr\": 1, \"items\": { \"dream\": { \"kind\": \"synth\", \"voices\": 4,\n"
    "  \"voice\": { \"unison\": 2, \"detune\": 12, \"glide\": 0.02 },\n"
    "  \"osc_a\": { \"type\": \"basic\", \"waveform\": \"saw\", \"level\": 0.7 },\n"
    "  \"osc_b\": { \"type\": \"pulse\", \"width\": 0.3, \"level\": 0.5, \"octave\": -1, \"fine\": 7 },\n"
    "  \"sub\": { \"level\": 0.3 },\n"
    "  \"filter1\": { \"type\": \"hp\", \"cutoff\": 120 },\n"
    "  \"filter2\": { \"type\": \"lp24\", \"cutoff\": 900, \"resonance\": 0.4, \"env\": 0.35, \"keytrack\": 0.5 },\n"
    "  \"amp\": { \"attack\": 0.01, \"release\": 0.3, \"velocity\": 0.5 },\n"
    "  \"env2\": { \"decay\": 0.6, \"sustain\": 0.2 },\n"
    "  \"lfo1\": { \"shape\": \"triangle\", \"rate\": 0.4 },\n"
    "  \"matrix\": [ { \"source\": \"lfo1\", \"target\": \"osc_b.width\", \"amount\": 0.3 },\n"
    "              { \"source\": \"macro1\", \"target\": \"filter2.cutoff\", \"amount\": 0.4 },\n"
    "              { \"source\": \"macro1\", \"target\": \"fx1.mix\", \"amount\": 0.5 } ],\n"
    "  \"macros\": { \"macro1\": { \"name\": \"Bright\", \"value\": 0.2 } },\n"
    "  \"fx\": [ { \"type\": \"chorus\", \"mix\": 0.4 }, { \"type\": \"delay\", \"time\": 0.375, \"mix\": 0.2 } ]\n"
    "} } }";

/* Plays a chord for `frames` (held), returns the left channel's RMS. */
static float play_rms(const bk_unit_class *c, void *u, int frames) {
    static float L[512], R[512];
    float *o[2] = { L, R };
    bk_event ev[3];
    memset(ev, 0, sizeof(ev));
    const float keys[3] = { 48, 55, 63 };
    for (int i = 0; i < 3; i++) {
        ev[i].type = BK_EVENT_NOTE_ON;
        ev[i].value = bk_note_to_hz(keys[i]);
        ev[i].velocity = 0.9f;
    }
    double ss = 0.0;
    int n = 0, finite = 1;
    for (int at = 0; at < frames; at += 512) {
        bk_unit_process_events(c, u, NULL, o, 512, ev, at == 0 ? 3 : 0, NULL);
        for (int i = 0; i < 512; i++) { ss += (double)L[i] * L[i]; finite &= isfinite(L[i]) && isfinite(R[i]); }
        n += 512;
    }
    return finite ? (float)sqrt(ss / n) : -1.0f;
}

/* A one-synth library with `body` as its sections. */
static bk_library *synth_lib(const char *body) {
    char doc[2048];
    snprintf(doc, sizeof(doc), "{ \"bekkr\": 1, \"items\": { \"s\": { \"kind\": \"synth\", %s } } }", body);
    return bk_library_load(doc, strlen(doc), NULL, NULL);
}

static void test_synths(void) {
    bk_library *lib = bk_library_load(k_synth_doc, strlen(k_synth_doc), NULL, NULL);
    const bk_unit_class *c = lib ? bk_library_class(lib, "dream") : NULL;
    CHECK(c != NULL, "a synth builds: %s", lib ? bk_library_error(lib) : "");
    if (!c) { bk_library_free(lib); return; }
    CHECK(!*bk_library_warnings(lib), "no warnings: %s", bk_library_warnings(lib));
    const char *knobs[] = { "osc_a.waveform", "osc_a.pitch", "osc_b.width", "osc_b.level", "sub.level", "filter1.cutoff",
                            "filter2.resonance", "filter2.env", "filter2.keytrack", "amp.attack", "env2.decay", "lfo1.rate",
                            "mod1.amount", "mod3.amount", "macro1", "voice.unison", "voice.glide", "fx1.mix", "fx2.time" };
    int all = 1;
    for (size_t i = 0; i < sizeof(knobs) / sizeof(knobs[0]); i++)
        if (bk_param_find(c, knobs[i]) < 0) { printf("  missing %s\n", knobs[i]); all = 0; }
    CHECK(all && c->num_outputs == 2, "knobs named by section");
    CHECK(strcmp(c->params[bk_param_find(c, "macro1")].name, "Bright") == 0 &&
          c->params[bk_param_find(c, "macro1")].def == 0.2f, "macro names and values");
    bk_test_unit_class(c);

    /* knobs play at once */
    void *u = bk_unit_new(c, 48000.0f);
    float r0 = play_rms(c, u, 24576);
    c->reset(u);
    c->set_param(u, bk_param_find(c, "filter2.cutoff"), 4000.0f);
    float r1 = play_rms(c, u, 24576);
    c->reset(u);
    c->set_param(u, bk_param_find(c, "amp.level"), 0.0f);
    float r2 = play_rms(c, u, 24576);
    CHECK(r0 > 0.005f && r1 > r0 * 1.2f && r2 < r0 * 0.01f, "knobs: cutoff opens (%g -> %g), level closes (%g)", r0, r1, r2);
    c->reset(u);
    c->set_param(u, bk_param_find(c, "amp.level"), 0.7f);
    c->set_param(u, bk_param_find(c, "macro1"), 1.0f);
    float r3 = play_rms(c, u, 24576);
    CHECK(r3 > r0 * 1.1f, "a macro opens the filter (%g -> %g)", r0, r3);
    bk_unit_free(u);
    bk_library_free(lib);

    /* every type of every slot builds and sounds */
    int ok = 1;
    char body[512];
    for (int t = 0; t < bk_synth_type_count(BK_SYNTH_OSC); t++) {
        snprintf(body, sizeof(body), "\"osc_a\": { \"type\": \"%s\" }", bk_synth_type_id(BK_SYNTH_OSC, t));
        bk_library *l = synth_lib(body);
        const bk_unit_class *sc = l ? bk_library_class(l, "s") : NULL;
        void *su = sc ? bk_unit_new(sc, 48000.0f) : NULL;
        float r = su ? play_rms(sc, su, 8192) : -1.0f;
        if (!(r > 0.001f)) { printf("  osc %s: %g %s\n", bk_synth_type_id(BK_SYNTH_OSC, t), r, l ? bk_library_error(l) : ""); ok = 0; }
        bk_unit_free(su);
        bk_library_free(l);
    }
    for (int t = 0; t < bk_synth_type_count(BK_SYNTH_FILTER); t++)
        for (int par = 0; par < 2; par++) {
            snprintf(body, sizeof(body), "\"osc_a\": {}, \"noise\": {}, \"routing\": \"%s\", \"filter1\": { \"type\": \"%s\" }, "
                     "\"filter2\": { \"type\": \"lp\" }", par ? "parallel" : "serial", bk_synth_type_id(BK_SYNTH_FILTER, t));
            bk_library *l = synth_lib(body);
            const bk_unit_class *sc = l ? bk_library_class(l, "s") : NULL;
            void *su = sc ? bk_unit_new(sc, 48000.0f) : NULL;
            float r = su ? play_rms(sc, su, 8192) : -1.0f;
            if (!(r > 0.0005f)) { printf("  filter %s: %g %s\n", bk_synth_type_id(BK_SYNTH_FILTER, t), r, l ? bk_library_error(l) : ""); ok = 0; }
            bk_unit_free(su);
            bk_library_free(l);
        }
    for (int t = 0; t < bk_synth_type_count(BK_SYNTH_FX); t++) {
        snprintf(body, sizeof(body), "\"osc_a\": {}, \"fx\": [{ \"type\": \"%s\" }]", bk_synth_type_id(BK_SYNTH_FX, t));
        bk_library *l = synth_lib(body);
        const bk_unit_class *sc = l ? bk_library_class(l, "s") : NULL;
        void *su = sc ? bk_unit_new(sc, 48000.0f) : NULL;
        float r = su ? play_rms(sc, su, 8192) : -1.0f;
        if (!(r > 0.0005f)) { printf("  fx %s: %g %s\n", bk_synth_type_id(BK_SYNTH_FX, t), r, l ? bk_library_error(l) : ""); ok = 0; }
        bk_unit_free(su);
        bk_library_free(l);
    }
    CHECK(ok, "every oscillator, filter (serial and parallel) and effect type");

    struct { const char *body, *expect; } cases[] = {
        { "\"osc_a\": { \"type\": \"wavetable\" }",
          "items.s.osc_a: type 'wavetable': basic, stacked_saw, pulse, fm, morph, pd, additive or formant" },
        { "\"osc_a\": {}, \"matrix\": [{ \"source\": \"lfo2\", \"target\": \"osc_a.level\", \"amount\": 1 }]",
          "items.s.matrix.0: source 'lfo2' isn't in this synth (add its section)" },
        { "\"osc_a\": {}, \"matrix\": [{ \"source\": \"velocity\", \"target\": \"filter1.cutoff\", \"amount\": 1 }]",
          "items.s.matrix.0: no knob 'filter1.cutoff' to modulate" },
        { "\"osc_a\": {}, \"fx\": [{ \"type\": \"delay\" }], \"matrix\": [{ \"source\": \"lfo1\", \"target\": \"fx1.mix\" }]",
          "items.s.matrix.0: effects are moved by macros only (source 'lfo1')" },
        { "\"osc_a\": { \"cutoff\": 3 }", "(built) items.s.osc_a: unknown key 'cutoff' (ignored)\n" },
    };
    ok = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char buf[600];
        bk_library *l = synth_lib(cases[i].body);
        if (l && bk_library_class(l, "s")) snprintf(buf, sizeof(buf), "(built) %s", bk_library_warnings(l));
        else snprintf(buf, sizeof(buf), "%s", l ? bk_library_error(l) : "(didn't load)");
        if (strcmp(buf, cases[i].expect) != 0) { printf("  case %d: %s\n", (int)i, buf); ok = 0; }
        bk_library_free(l);
    }
    CHECK(ok, "synth errors say where and what");
}

/* examples/world.json stays valid and clean (run from the repo or build/). */
static void test_example_file(void) {
    const char *paths[2] = { "examples/world.json", "../examples/world.json" };
    FILE *f = NULL;
    for (int i = 0; i < 2 && !f; i++) f = fopen(paths[i], "rb");
    if (!f) { printf("  (examples/world.json not found from here; skipped)\n"); return; }
    static char text[65536];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    bk_json_error err;
    bk_library *lib = bk_library_load(text, n, NULL, &err);
    char report[1024] = "";
    CHECK(lib && bk_library_check(lib, report, sizeof(report)) == 0 && !*bk_library_warnings(lib),
          "examples/world.json: %d:%d %s %s %s", err.line, err.column, err.message, report,
          lib ? bk_library_warnings(lib) : "");
    bk_library_free(lib);
}

void test_library(void) {
    test_example_file();
    test_scores();
    test_synths();
    test_builds_like_c();
    test_save_and_edit();
    test_errors();
}
