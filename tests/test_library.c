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
    test_builds_like_c();
    test_save_and_edit();
    test_errors();
}
