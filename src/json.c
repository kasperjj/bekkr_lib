/*
 * bk_json — see include/bekkr/json.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Arrays and objects are growable vectors (objects keep a parallel key
 * vector, searched linearly: library objects are small). The reader is
 * recursive descent with a depth limit; the writer prints numbers with
 * the fewest digits that read back to the same double.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/json.h"

#define MAX_DEPTH 256

struct bk_json {
    bk_json_type type;
    union {
        int    b;
        double num;
        char  *str;
        struct { bk_json **v; char **k; int n, cap; } c;   /* k: objects only */
    } u;
};

/* ── Values ───────────────────────────────────────────────────────── */

static char *dup_n(const char *s, size_t n) {
    char *d = (char *)malloc(n + 1);
    if (!d) return NULL;
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

static bk_json *make(bk_json_type t) {
    bk_json *v = (bk_json *)calloc(1, sizeof(*v));
    if (v) v->type = t;
    return v;
}

bk_json *bk_json_null(void) { return make(BK_JSON_NULL); }

bk_json *bk_json_bool(int b) {
    bk_json *v = make(BK_JSON_BOOL);
    if (v) v->u.b = b != 0;
    return v;
}

bk_json *bk_json_num(double x) {
    if (!isfinite(x)) return bk_json_null();
    bk_json *v = make(BK_JSON_NUMBER);
    if (v) v->u.num = x == 0.0 ? 0.0 : x;   /* no -0 */
    return v;
}

bk_json *bk_json_str(const char *s) {
    if (!s) return NULL;
    bk_json *v = make(BK_JSON_STRING);
    if (!v) return NULL;
    v->u.str = dup_n(s, strlen(s));
    if (!v->u.str) { free(v); return NULL; }
    return v;
}

bk_json *bk_json_array(void) { return make(BK_JSON_ARRAY); }
bk_json *bk_json_object(void) { return make(BK_JSON_OBJECT); }

static int is_container(const bk_json *v) {
    return v && (v->type == BK_JSON_ARRAY || v->type == BK_JSON_OBJECT);
}

void bk_json_free(bk_json *v) {
    if (!v) return;
    if (v->type == BK_JSON_STRING) free(v->u.str);
    if (is_container(v)) {
        for (int i = 0; i < v->u.c.n; i++) {
            bk_json_free(v->u.c.v[i]);
            if (v->u.c.k) free(v->u.c.k[i]);
        }
        free(v->u.c.v);
        free(v->u.c.k);
    }
    free(v);
}

static int grow(bk_json *c, int need) {
    if (need <= c->u.c.cap) return 1;
    int cap = c->u.c.cap ? c->u.c.cap * 2 : 4;
    while (cap < need) cap *= 2;
    bk_json **nv = (bk_json **)realloc(c->u.c.v, (size_t)cap * sizeof(bk_json *));
    if (!nv) return 0;
    c->u.c.v = nv;
    if (c->type == BK_JSON_OBJECT) {
        char **nk = (char **)realloc(c->u.c.k, (size_t)cap * sizeof(char *));
        if (!nk) return 0;
        c->u.c.k = nk;
    }
    c->u.c.cap = cap;
    return 1;
}

bk_json *bk_json_clone(const bk_json *v) {
    if (!v) return NULL;
    switch (v->type) {
    case BK_JSON_NULL: return bk_json_null();
    case BK_JSON_BOOL: return bk_json_bool(v->u.b);
    case BK_JSON_NUMBER: return bk_json_num(v->u.num);
    case BK_JSON_STRING: return bk_json_str(v->u.str);
    default: break;
    }
    bk_json *c = make(v->type);
    if (!c || !grow(c, v->u.c.n)) { bk_json_free(c); return NULL; }
    for (int i = 0; i < v->u.c.n; i++) {
        bk_json *e = bk_json_clone(v->u.c.v[i]);
        char *k = v->type == BK_JSON_OBJECT ? dup_n(v->u.c.k[i], strlen(v->u.c.k[i])) : NULL;
        if (!e || (v->type == BK_JSON_OBJECT && !k)) { bk_json_free(e); free(k); bk_json_free(c); return NULL; }
        c->u.c.v[i] = e;
        if (k) c->u.c.k[i] = k;
        c->u.c.n++;
    }
    return c;
}

int bk_json_equal(const bk_json *a, const bk_json *b) {
    bk_json_type ta = bk_json_type_of(a), tb = bk_json_type_of(b);
    if (ta != tb) return 0;
    switch (ta) {
    case BK_JSON_NULL: return 1;
    case BK_JSON_BOOL: return a->u.b == b->u.b;
    case BK_JSON_NUMBER: return a->u.num == b->u.num;
    case BK_JSON_STRING: return strcmp(a->u.str, b->u.str) == 0;
    case BK_JSON_ARRAY:
        if (a->u.c.n != b->u.c.n) return 0;
        for (int i = 0; i < a->u.c.n; i++)
            if (!bk_json_equal(a->u.c.v[i], b->u.c.v[i])) return 0;
        return 1;
    case BK_JSON_OBJECT:
        if (a->u.c.n != b->u.c.n) return 0;
        for (int i = 0; i < a->u.c.n; i++)
            if (!bk_json_equal(a->u.c.v[i], bk_json_get(b, a->u.c.k[i]))) return 0;
        return 1;
    }
    return 0;
}

bk_json_type bk_json_type_of(const bk_json *v) { return v ? v->type : BK_JSON_NULL; }

double bk_json_number(const bk_json *v, double fallback) {
    return v && v->type == BK_JSON_NUMBER ? v->u.num : fallback;
}

int bk_json_boolean(const bk_json *v, int fallback) {
    return v && v->type == BK_JSON_BOOL ? v->u.b : fallback;
}

const char *bk_json_string(const bk_json *v, const char *fallback) {
    return v && v->type == BK_JSON_STRING ? v->u.str : fallback;
}

/* ── Arrays and objects ───────────────────────────────────────────── */

int bk_json_size(const bk_json *v) { return is_container(v) ? v->u.c.n : 0; }

bk_json *bk_json_at(const bk_json *v, int i) {
    return is_container(v) && i >= 0 && i < v->u.c.n ? v->u.c.v[i] : NULL;
}

const char *bk_json_key(const bk_json *v, int i) {
    return v && v->type == BK_JSON_OBJECT && i >= 0 && i < v->u.c.n ? v->u.c.k[i] : NULL;
}

int bk_json_find(const bk_json *obj, const char *key) {
    if (!obj || obj->type != BK_JSON_OBJECT || !key) return -1;
    for (int i = 0; i < obj->u.c.n; i++)
        if (strcmp(obj->u.c.k[i], key) == 0) return i;
    return -1;
}

bk_json *bk_json_get(const bk_json *obj, const char *key) {
    int i = bk_json_find(obj, key);
    return i >= 0 ? obj->u.c.v[i] : NULL;
}

bk_json *bk_json_path(const bk_json *root, const char *path) {
    if (!root || !path) return NULL;
    const bk_json *v = root;
    char step[256];
    while (*path && v) {
        size_t n = strcspn(path, ".");
        if (n >= sizeof(step)) return NULL;
        memcpy(step, path, n);
        step[n] = 0;
        if (v->type == BK_JSON_OBJECT) {
            v = bk_json_get(v, step);
        } else if (v->type == BK_JSON_ARRAY) {
            char *end;
            long i = strtol(step, &end, 10);
            v = n && *end == 0 ? bk_json_at(v, (int)i) : NULL;
        } else {
            return NULL;
        }
        path += n;
        if (*path == '.') path++;
    }
    return (bk_json *)v;
}

bk_json *bk_json_insert(bk_json *c, int index, const char *key, bk_json *value) {
    if (!value) return NULL;
    if (!is_container(c) || (c->type == BK_JSON_OBJECT && (!key || bk_json_find(c, key) >= 0)) ||
        !grow(c, c->u.c.n + 1)) {
        bk_json_free(value);
        return NULL;
    }
    char *k = NULL;
    if (c->type == BK_JSON_OBJECT && !(k = dup_n(key, strlen(key)))) { bk_json_free(value); return NULL; }
    if (index < 0 || index > c->u.c.n) index = c->u.c.n;
    memmove(&c->u.c.v[index + 1], &c->u.c.v[index], (size_t)(c->u.c.n - index) * sizeof(bk_json *));
    c->u.c.v[index] = value;
    if (k) {
        memmove(&c->u.c.k[index + 1], &c->u.c.k[index], (size_t)(c->u.c.n - index) * sizeof(char *));
        c->u.c.k[index] = k;
    }
    c->u.c.n++;
    return value;
}

bk_json *bk_json_append(bk_json *array, bk_json *value) {
    if (!array || array->type != BK_JSON_ARRAY) { bk_json_free(value); return NULL; }
    return bk_json_insert(array, -1, NULL, value);
}

bk_json *bk_json_set(bk_json *obj, const char *key, bk_json *value) {
    if (!value) return NULL;
    if (!obj || obj->type != BK_JSON_OBJECT || !key) { bk_json_free(value); return NULL; }
    int i = bk_json_find(obj, key);
    if (i < 0) return bk_json_insert(obj, -1, key, value);
    bk_json_free(obj->u.c.v[i]);
    obj->u.c.v[i] = value;
    return value;
}

bk_json *bk_json_set_number(bk_json *obj, const char *key, double x) { return bk_json_set(obj, key, bk_json_num(x)); }
bk_json *bk_json_set_string(bk_json *obj, const char *key, const char *s) { return bk_json_set(obj, key, bk_json_str(s)); }
bk_json *bk_json_set_bool(bk_json *obj, const char *key, int b) { return bk_json_set(obj, key, bk_json_bool(b)); }

bk_json *bk_json_take(bk_json *c, int i) {
    if (!is_container(c) || i < 0 || i >= c->u.c.n) return NULL;
    bk_json *v = c->u.c.v[i];
    memmove(&c->u.c.v[i], &c->u.c.v[i + 1], (size_t)(c->u.c.n - i - 1) * sizeof(bk_json *));
    if (c->type == BK_JSON_OBJECT) {
        free(c->u.c.k[i]);
        memmove(&c->u.c.k[i], &c->u.c.k[i + 1], (size_t)(c->u.c.n - i - 1) * sizeof(char *));
    }
    c->u.c.n--;
    return v;
}

bk_status bk_json_remove_at(bk_json *c, int i) {
    if (!is_container(c) || i < 0 || i >= c->u.c.n) return BK_ERR_ARGUMENT;
    bk_json_free(bk_json_take(c, i));
    return BK_OK;
}

bk_status bk_json_remove(bk_json *obj, const char *key) { return bk_json_remove_at(obj, bk_json_find(obj, key)); }

bk_status bk_json_rename(bk_json *obj, const char *from, const char *to) {
    int i = bk_json_find(obj, from);
    if (i < 0 || !to || bk_json_find(obj, to) >= 0) return BK_ERR_ARGUMENT;
    char *k = dup_n(to, strlen(to));
    if (!k) return BK_ERR_OUT_OF_MEMORY;
    free(obj->u.c.k[i]);
    obj->u.c.k[i] = k;
    return BK_OK;
}

bk_status bk_json_move(bk_json *c, int i, int j) {
    if (!is_container(c) || i < 0 || i >= c->u.c.n || j < 0 || j >= c->u.c.n) return BK_ERR_ARGUMENT;
    bk_json *v = c->u.c.v[i];
    char *k = c->type == BK_JSON_OBJECT ? c->u.c.k[i] : NULL;
    int step = j > i ? 1 : -1;
    for (int x = i; x != j; x += step) {
        c->u.c.v[x] = c->u.c.v[x + step];
        if (k) c->u.c.k[x] = c->u.c.k[x + step];
    }
    c->u.c.v[j] = v;
    if (k) c->u.c.k[j] = k;
    return BK_OK;
}

/* ── Reading ──────────────────────────────────────────────────────── */

typedef struct {
    const char *s, *end, *line_start;
    int line;
    bk_json_error *err;
    int failed;
} reader;

static void fail(reader *r, const char *msg) {
    if (r->failed) return;
    r->failed = 1;
    if (!r->err) return;
    r->err->line = r->line;
    r->err->column = (int)(r->s - r->line_start) + 1;
    snprintf(r->err->message, sizeof(r->err->message), "%s", msg);
}

static void skip_space(reader *r) {
    while (r->s < r->end) {
        char c = *r->s;
        if (c == '\n') { r->line++; r->line_start = ++r->s; }
        else if (c == ' ' || c == '\t' || c == '\r') r->s++;
        else if (c == '/' && r->s + 1 < r->end && r->s[1] == '/') {
            while (r->s < r->end && *r->s != '\n') r->s++;
        } else if (c == '/' && r->s + 1 < r->end && r->s[1] == '*') {
            const char *at = r->s, *at_line = r->line_start;
            int line = r->line;
            r->s += 2;
            while (r->s < r->end && !(*r->s == '*' && r->s + 1 < r->end && r->s[1] == '/')) {
                if (*r->s == '\n') { r->line++; r->line_start = r->s + 1; }
                r->s++;
            }
            if (r->s >= r->end) {   /* point at where it opened */
                r->s = at;
                r->line = line;
                r->line_start = at_line;
                fail(r, "unterminated comment");
                return;
            }
            r->s += 2;
        } else break;
    }
}

static int hex4(const char *s, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

static size_t put_utf8(char *o, unsigned cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63));
        return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 63));
    o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63));
    return 4;
}

/* A string at r->s (on the opening quote); malloc'd, or NULL. */
static char *read_string(reader *r) {
    const char *p = r->s + 1;
    size_t cap = 0;
    while (p < r->end && *p != '"') { if (*p == '\\') p++; p++; cap++; }
    if (p >= r->end) { fail(r, "unterminated string"); return NULL; }   /* at the opening quote */
    r->s++;
    char *out = (char *)malloc(cap * 4 + 1), *o = out;
    if (!out) { fail(r, "out of memory"); return NULL; }
    while (*r->s != '"') {
        unsigned char c = (unsigned char)*r->s;
        if (c < 0x20) { fail(r, "control character in string"); free(out); return NULL; }
        if (c != '\\') { *o++ = (char)c; r->s++; continue; }
        const char *esc = r->s;   /* errors point at the backslash */
        r->s++;
        switch (*r->s) {
        case '"': *o++ = '"'; break;
        case '\\': *o++ = '\\'; break;
        case '/': *o++ = '/'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'u': {
            unsigned cp;
            if (r->end - r->s < 5 || !hex4(r->s + 1, &cp)) { r->s = esc; fail(r, "bad \\u escape"); free(out); return NULL; }
            r->s += 4;
            if (cp >= 0xD800 && cp < 0xDC00) {   /* a surrogate pair */
                unsigned lo;
                if (r->end - r->s < 7 || r->s[1] != '\\' || r->s[2] != 'u' || !hex4(r->s + 3, &lo) ||
                    lo < 0xDC00 || lo > 0xDFFF) {
                    r->s = esc; fail(r, "bad surrogate pair"); free(out); return NULL;
                }
                r->s += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            } else if (cp >= 0xDC00 && cp < 0xE000) {
                r->s = esc; fail(r, "bad surrogate pair"); free(out); return NULL;
            }
            o += put_utf8(o, cp);
            break;
        }
        default: r->s = esc; fail(r, "bad escape"); free(out); return NULL;
        }
        r->s++;
    }
    r->s++;
    *o = 0;
    return out;
}

static bk_json *read_value(reader *r, int depth);

static bk_json *read_container(reader *r, int depth, int object) {
    bk_json *c = make(object ? BK_JSON_OBJECT : BK_JSON_ARRAY);
    if (!c) { fail(r, "out of memory"); return NULL; }
    r->s++;
    for (;;) {
        skip_space(r);
        if (r->failed) break;
        if (r->s >= r->end) { fail(r, object ? "unterminated object" : "unterminated array"); break; }
        if (*r->s == (object ? '}' : ']')) { r->s++; return c; }
        char *key = NULL;
        if (object) {
            if (*r->s != '"') { fail(r, "expected a key in quotes"); break; }
            const char *at = r->s;
            if (!(key = read_string(r))) break;
            if (bk_json_find(c, key) >= 0) {
                r->s = at;
                fail(r, "duplicate key");
                free(key);
                break;
            }
            skip_space(r);
            if (r->s >= r->end || *r->s != ':') { fail(r, "expected ':'"); free(key); break; }
            r->s++;
        }
        bk_json *v = read_value(r, depth + 1);
        if (!v) { free(key); break; }
        bk_json *ok = bk_json_insert(c, -1, key, v);
        free(key);
        if (!ok) { fail(r, "out of memory"); break; }
        skip_space(r);
        if (r->failed) break;
        if (r->s < r->end && *r->s == ',') { r->s++; continue; }
        if (r->s < r->end && *r->s == (object ? '}' : ']')) continue;
        if (r->s >= r->end) fail(r, object ? "unterminated object" : "unterminated array");
        else fail(r, object ? "expected ',' or '}'" : "expected ',' or ']'");
        break;
    }
    bk_json_free(c);
    return NULL;
}

static int word(reader *r, const char *w) {
    size_t n = strlen(w);
    if ((size_t)(r->end - r->s) < n || memcmp(r->s, w, n) != 0) return 0;
    r->s += n;
    return 1;
}

static bk_json *read_value(reader *r, int depth) {
    if (depth > MAX_DEPTH) { fail(r, "nested too deeply"); return NULL; }
    skip_space(r);
    if (r->failed) return NULL;
    if (r->s >= r->end) { fail(r, "expected a value"); return NULL; }
    char c = *r->s;
    if (c == '{') return read_container(r, depth, 1);
    if (c == '[') return read_container(r, depth, 0);
    if (c == '"') {
        char *s = read_string(r);
        if (!s) return NULL;
        bk_json *v = make(BK_JSON_STRING);
        if (!v) { free(s); fail(r, "out of memory"); return NULL; }
        v->u.str = s;
        return v;
    }
    if (word(r, "true")) return bk_json_bool(1);
    if (word(r, "false")) return bk_json_bool(0);
    if (word(r, "null")) return bk_json_null();
    if (c == '-' || (c >= '0' && c <= '9')) {
        /* strict JSON number syntax, then strtod on a copy */
        const char *p = r->s;
        if (*p == '-') p++;
        if (p >= r->end || !(*p >= '0' && *p <= '9')) { fail(r, "bad number"); return NULL; }
        if (*p == '0') p++;
        else while (p < r->end && *p >= '0' && *p <= '9') p++;
        if (p < r->end && *p == '.') {
            p++;
            if (p >= r->end || !(*p >= '0' && *p <= '9')) { fail(r, "bad number"); return NULL; }
            while (p < r->end && *p >= '0' && *p <= '9') p++;
        }
        if (p < r->end && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < r->end && (*p == '+' || *p == '-')) p++;
            if (p >= r->end || !(*p >= '0' && *p <= '9')) { fail(r, "bad number"); return NULL; }
            while (p < r->end && *p >= '0' && *p <= '9') p++;
        }
        char buf[64];
        size_t n = (size_t)(p - r->s);
        if (n >= sizeof(buf)) { fail(r, "number too long"); return NULL; }
        memcpy(buf, r->s, n);
        buf[n] = 0;
        double x = strtod(buf, NULL);
        if (!isfinite(x)) { fail(r, "number out of range"); return NULL; }
        r->s = p;
        return bk_json_num(x);
    }
    fail(r, "expected a value");
    return NULL;
}

bk_json *bk_json_parse(const char *text, size_t len, bk_json_error *err) {
    if (err) { err->line = 0; err->column = 0; err->message[0] = 0; }
    if (!text) return NULL;
    reader r = { text, text + len, text, 1, err, 0 };
    if (len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) r.s += 3;   /* a byte order mark */
    bk_json *v = read_value(&r, 0);
    if (v) {
        skip_space(&r);
        if (!r.failed && r.s < r.end) fail(&r, "unexpected text after the value");
        if (r.failed) { bk_json_free(v); v = NULL; }
    }
    return v;
}

/* ── Writing ──────────────────────────────────────────────────────── */

typedef struct { char *buf; size_t n, cap; int oom; } writer;

static void out(writer *w, const char *s, size_t n) {
    if (w->oom) return;
    if (w->n + n + 1 > w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 256;
        while (cap < w->n + n + 1) cap *= 2;
        char *nb = (char *)realloc(w->buf, cap);
        if (!nb) { w->oom = 1; return; }
        w->buf = nb;
        w->cap = cap;
    }
    memcpy(w->buf + w->n, s, n);
    w->n += n;
    w->buf[w->n] = 0;
}

static void outs(writer *w, const char *s) { out(w, s, strlen(s)); }

static void write_number(writer *w, double x) {
    char buf[40];
    if (x == floor(x) && fabs(x) < 1e15) {
        snprintf(buf, sizeof(buf), "%.0f", x);
    } else {
        for (int p = 1; p <= 17; p++) {
            snprintf(buf, sizeof(buf), "%.*g", p, x);
            if (strtod(buf, NULL) == x) break;
        }
    }
    outs(w, buf);
}

static void write_string(writer *w, const char *s) {
    out(w, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        char e[8];
        switch (*p) {
        case '"': outs(w, "\\\""); break;
        case '\\': outs(w, "\\\\"); break;
        case '\n': outs(w, "\\n"); break;
        case '\r': outs(w, "\\r"); break;
        case '\t': outs(w, "\\t"); break;
        case '\b': outs(w, "\\b"); break;
        case '\f': outs(w, "\\f"); break;
        default:
            if (*p < 0x20) { snprintf(e, sizeof(e), "\\u%04x", *p); outs(w, e); }
            else out(w, (const char *)p, 1);
        }
    }
    out(w, "\"", 1);
}

static void indent(writer *w, int depth) {
    out(w, "\n", 1);
    for (int i = 0; i < depth; i++) out(w, "  ", 2);
}

/* Short arrays of scalars stay on one line, like [0, 0.5, 60, 0.8]. */
static int inline_array(const bk_json *v) {
    if (v->u.c.n > 16) return 0;
    for (int i = 0; i < v->u.c.n; i++) {
        bk_json_type t = v->u.c.v[i]->type;
        if (t == BK_JSON_ARRAY || t == BK_JSON_OBJECT) return 0;
        if (t == BK_JSON_STRING && strlen(v->u.c.v[i]->u.str) > 24) return 0;
    }
    return 1;
}

static void write_value(writer *w, const bk_json *v, int pretty, int depth) {
    switch (v->type) {
    case BK_JSON_NULL: outs(w, "null"); return;
    case BK_JSON_BOOL: outs(w, v->u.b ? "true" : "false"); return;
    case BK_JSON_NUMBER: write_number(w, v->u.num); return;
    case BK_JSON_STRING: write_string(w, v->u.str); return;
    default: break;
    }
    const int object = v->type == BK_JSON_OBJECT;
    if (v->u.c.n == 0) { outs(w, object ? "{}" : "[]"); return; }
    const int flat = !pretty || (!object && inline_array(v));
    out(w, object ? "{" : "[", 1);
    for (int i = 0; i < v->u.c.n; i++) {
        if (i) out(w, ",", 1);
        if (!flat) indent(w, depth + 1);
        else if (i && pretty) out(w, " ", 1);
        if (object) {
            write_string(w, v->u.c.k[i]);
            outs(w, pretty ? ": " : ":");
        }
        write_value(w, v->u.c.v[i], pretty, depth + 1);
    }
    if (!flat) indent(w, depth);
    out(w, object ? "}" : "]", 1);
}

char *bk_json_write(const bk_json *v, int pretty, size_t *len) {
    writer w = { NULL, 0, 0, 0 };
    if (v) write_value(&w, v, pretty, 0);
    else outs(&w, "null");
    if (pretty) out(&w, "\n", 1);
    if (w.oom) { free(w.buf); return NULL; }
    if (len) *len = w.n;
    return w.buf;
}
