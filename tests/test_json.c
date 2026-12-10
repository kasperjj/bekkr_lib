/*
 * JSON document tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

static bk_json *parse(const char *s, bk_json_error *e) { return bk_json_parse(s, strlen(s), e); }

static void test_read_write(void) {
    const char *src =
        "// a library\n"
        "{ \"b\": [1, 2.5, -3e-2, true, false, null, \"x\\n\\\"y\\u00e9\\ud83c\\udfb5\"],\n"
        "  /* block\n comment */ \"a\": { \"z\": {}, \"y\": [], },\n"
        "}\n";
    bk_json_error e;
    bk_json *d = parse(src, &e);
    CHECK(d != NULL, "comments and trailing commas read (%s)", e.message);
    if (!d) return;
    CHECK(strcmp(bk_json_key(d, 0), "b") == 0 && strcmp(bk_json_key(d, 1), "a") == 0, "keys keep their order");
    const bk_json *b = bk_json_get(d, "b");
    CHECK(bk_json_size(b) == 7 && bk_json_number(bk_json_at(b, 1), 0) == 2.5 &&
          bk_json_number(bk_json_at(b, 2), 0) == -0.03 && bk_json_boolean(bk_json_at(b, 3), 0) == 1 &&
          bk_json_type_of(bk_json_at(b, 5)) == BK_JSON_NULL, "values");
    CHECK(strcmp(bk_json_string(bk_json_at(b, 6), ""), "x\n\"y\xC3\xA9\xF0\x9F\x8E\xB5") == 0, "escapes and UTF-8");
    char *txt = bk_json_write(d, 1, NULL);
    bk_json *again = parse(txt, &e);
    CHECK(again && bk_json_equal(d, again), "round trip");
    char *txt2 = bk_json_write(again, 1, NULL);
    CHECK(strcmp(txt, txt2) == 0, "writing is stable");
    CHECK(strstr(txt, "[1, 2.5, -0.03, true, false, null,") != NULL, "short arrays on one line:\n%s", txt);
    free(txt);
    free(txt2);
    bk_json_free(again);
    char *compact = bk_json_write(d, 0, NULL);
    CHECK(compact && !strchr(compact, '\n') && strncmp(compact, "{\"b\":[1,2.5,", 12) == 0, "compact: %s", compact);
    free(compact);
    bk_json_free(d);

    /* numbers: shortest exact */
    double xs[6] = { 0.1, 1.0 / 3.0, 1e-300, 123456789012345678.0, -0.0, 0.3f };
    int ok = 1;
    for (int i = 0; i < 6; i++) {
        bk_json *n = bk_json_num(xs[i]);
        char *t = bk_json_write(n, 0, NULL);
        bk_json *r = parse(t, NULL);
        ok &= r && bk_json_number(r, 1.0) == (xs[i] == 0.0 ? 0.0 : xs[i]);
        if (i == 0) ok &= strcmp(t, "0.1") == 0;
        free(t);
        bk_json_free(r);
        bk_json_free(n);
    }
    CHECK(ok, "numbers read back exactly");
}

static void test_errors(void) {
    struct { const char *src; int line, col; const char *msg; } cases[] = {
        { "{\"a\": 1,\n \"a\": 2}", 2, 2, "duplicate key" },
        { "[1, 2", 1, 6, "unterminated array" },
        { "{\"a\" 1}", 1, 6, "expected ':'" },
        { "[01]", 1, 3, "expected ',' or ']'" },
        { "[1] x", 1, 5, "unexpected text after the value" },
        { "\"abc", 1, 1, "unterminated string" },
        { "[1,\n\n  tru]", 3, 3, "expected a value" },
        { "/* x", 1, 1, "unterminated comment" },
        { "[\"\\ud800\"]", 1, 3, "bad surrogate pair" },
    };
    int ok = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        bk_json_error e;
        bk_json *d = parse(cases[i].src, &e);
        int good = !d && e.line == cases[i].line && e.column == cases[i].col && strcmp(e.message, cases[i].msg) == 0;
        if (!good) printf("  case %d: line %d col %d '%s'\n", (int)i, e.line, e.column, e.message);
        ok &= good;
        bk_json_free(d);
    }
    CHECK(ok, "errors say where and what");
    char deep[1200];
    for (int i = 0; i < 600; i++) deep[i] = '[';
    for (int i = 0; i < 600; i++) deep[600 + i] = ']';
    CHECK(bk_json_parse(deep, sizeof(deep), NULL) == NULL, "depth limit");
}

static void test_edit(void) {
    bk_json *d = parse("{\"items\": {\"acid\": {\"nodes\": {\"osc\": {}, \"filter\": {\"params\": {\"cutoff\": 200}}}}}}",
                       NULL);
    bk_json *p = bk_json_path(d, "items.acid.nodes.filter.params");
    CHECK(bk_json_number(bk_json_get(p, "cutoff"), 0) == 200.0, "path");
    bk_json_set_number(p, "cutoff", 400.0);
    bk_json_set_number(p, "resonance", 0.3);
    CHECK(bk_json_number(bk_json_path(d, "items.acid.nodes.filter.params.cutoff"), 0) == 400.0 &&
          bk_json_find(p, "resonance") == 1, "set replaces in place, appends new");
    bk_json *nodes = bk_json_path(d, "items.acid.nodes");
    CHECK(bk_json_rename(nodes, "osc", "saw") == BK_OK && bk_json_find(nodes, "saw") == 0 &&
          bk_json_rename(nodes, "saw", "filter") == BK_ERR_ARGUMENT, "rename keeps the place, refuses clashes");
    CHECK(bk_json_move(nodes, 0, 1) == BK_OK && strcmp(bk_json_key(nodes, 0), "filter") == 0, "move");
    CHECK(bk_json_insert(nodes, 0, "env", bk_json_object()) && strcmp(bk_json_key(nodes, 0), "env") == 0 &&
          bk_json_insert(nodes, 0, "env", bk_json_object()) == NULL, "insert at a place; keys unique");
    bk_json *arr = bk_json_set(d, "list", bk_json_array());
    bk_json_append(arr, bk_json_num(1));
    bk_json_append(arr, bk_json_num(3));
    bk_json_insert(arr, 1, NULL, bk_json_num(2));
    CHECK(bk_json_size(arr) == 3 && bk_json_number(bk_json_path(d, "list.1"), 0) == 2.0, "arrays");
    bk_json *taken = bk_json_take(arr, 0);
    CHECK(bk_json_number(taken, 0) == 1.0 && bk_json_size(arr) == 2, "take");
    bk_json_free(taken);
    bk_json *c = bk_json_clone(d);
    CHECK(bk_json_equal(c, d), "clone");
    bk_json_remove(bk_json_path(c, "items.acid"), "nodes");
    CHECK(!bk_json_equal(c, d) && bk_json_path(d, "items.acid.nodes.env") != NULL, "clones are independent");
    bk_json_free(c);
    CHECK(bk_json_set(arr, "x", bk_json_num(1)) == NULL && bk_json_append(p, bk_json_num(1)) == NULL,
          "wrong containers refused");
    bk_json_free(d);
}

void test_json(void) {
    test_read_write();
    test_errors();
    test_edit();
}
