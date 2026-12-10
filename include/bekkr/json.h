/*
 * bk_json — a small JSON document: parse, edit, write.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The document model behind bekkr's library files (bekkr/library.h),
 * and what editing tools work on: a tree of values where objects keep
 * their keys in order, so a file written back out reads like the one
 * read in, and diffs stay small.
 *
 * Reading accepts standard JSON plus two kindnesses for files people
 * edit by hand: comments (// to the end of the line, and block
 * comments) and a trailing comma after the last element of an array or
 * object. Writing produces standard JSON: indented, or on one line, with
 * numbers in the shortest form that reads back exactly.
 *
 * Ownership: every value belongs to the one container it was put into;
 * putting a value into a container hands it over. Free only roots.
 *
 * Example:
 *   bk_json_error err;
 *   bk_json *doc = bk_json_parse(text, len, &err);
 *   if (!doc) printf("line %d, column %d: %s\n", err.line, err.column, err.message);
 *   bk_json *cutoff = bk_json_path(doc, "items.acid.nodes.filter.params.cutoff");
 *   double hz = bk_json_number(cutoff, 1000.0);
 *   bk_json_set_number(bk_json_path(doc, "items.acid.nodes.filter.params"), "cutoff", hz * 2.0);
 *   char *out = bk_json_write(doc, 1, NULL);
 *   ...
 *   free(out);
 *   bk_json_free(doc);
 *
 * Not for the audio thread (it allocates).
 */
#ifndef BEKKR_JSON_H
#define BEKKR_JSON_H

#include <stddef.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_json_type {
    BK_JSON_NULL = 0,
    BK_JSON_BOOL,
    BK_JSON_NUMBER,
    BK_JSON_STRING,
    BK_JSON_ARRAY,
    BK_JSON_OBJECT
} bk_json_type;

typedef struct bk_json bk_json;

typedef struct bk_json_error {
    int  line, column;   /* 1-based, where reading stopped */
    char message[128];
} bk_json_error;

/* ── Reading and writing ──────────────────────────────────────────── */

/* Parses `len` bytes of `text` (UTF-8). NULL on error, described in
 * `err` (may be NULL). Duplicate keys in an object are an error. */
bk_json *bk_json_parse(const char *text, size_t len, bk_json_error *err);
/* Writes `v` as JSON text (malloc'd, NUL-terminated; free() it).
 * `pretty`: indented with 2 spaces, short arrays of numbers on one line;
 * 0: compact. `len` (may be NULL) gets the length. NULL if out of memory. */
char *bk_json_write(const bk_json *v, int pretty, size_t *len);

/* ── Values ───────────────────────────────────────────────────────── */

bk_json *bk_json_null(void);
bk_json *bk_json_bool(int b);
bk_json *bk_json_num(double x);       /* not finite: null */
bk_json *bk_json_str(const char *s);  /* copied */
bk_json *bk_json_array(void);
bk_json *bk_json_object(void);
bk_json *bk_json_clone(const bk_json *v);
void     bk_json_free(bk_json *v);
/* Nonzero if a and b hold the same data (object key order ignored). */
int bk_json_equal(const bk_json *a, const bk_json *b);

bk_json_type bk_json_type_of(const bk_json *v);   /* NULL counts as null */
/* The value, or `fallback` if `v` is missing or another type. */
double      bk_json_number(const bk_json *v, double fallback);
int         bk_json_boolean(const bk_json *v, int fallback);
const char *bk_json_string(const bk_json *v, const char *fallback);

/* ── Arrays and objects ───────────────────────────────────────────── */

/* Elements of an array, or members of an object; 0 for anything else. */
int bk_json_size(const bk_json *v);
/* Element / member value i, or NULL. */
bk_json *bk_json_at(const bk_json *v, int i);
/* Key of object member i, or NULL. */
const char *bk_json_key(const bk_json *v, int i);
/* Member `key` of an object, or NULL. */
bk_json *bk_json_get(const bk_json *obj, const char *key);
/* Index of member `key`, or -1. */
int bk_json_find(const bk_json *obj, const char *key);
/* Follows a path of member keys and array indices separated by dots,
 * e.g. "items.song.notes.3". NULL if any step is missing. */
bk_json *bk_json_path(const bk_json *root, const char *path);

/* Sets member `key` (replacing an existing one in its place, else
 * appending) to `value`, which the object takes over. Returns the value,
 * or NULL (value freed) if `obj` isn't an object or out of memory. */
bk_json *bk_json_set(bk_json *obj, const char *key, bk_json *value);
bk_json *bk_json_set_number(bk_json *obj, const char *key, double x);
bk_json *bk_json_set_string(bk_json *obj, const char *key, const char *s);
bk_json *bk_json_set_bool(bk_json *obj, const char *key, int b);
/* Inserts `value` into an array at `index` (out of range: at the end),
 * or into an object as member `key` at `index` (key must be new).
 * Returns the value, or NULL (value freed). */
bk_json *bk_json_insert(bk_json *container, int index, const char *key, bk_json *value);
bk_json *bk_json_append(bk_json *array, bk_json *value);
/* Removes element / member i, or member `key`, freeing it. */
bk_status bk_json_remove_at(bk_json *v, int i);
bk_status bk_json_remove(bk_json *obj, const char *key);
/* Renames member `from` to `to` in place (to must be free). */
bk_status bk_json_rename(bk_json *obj, const char *from, const char *to);
/* Moves element / member i to position j (the others shift). */
bk_status bk_json_move(bk_json *v, int i, int j);
/* Removes element / member i and returns it, now the caller's root. */
bk_json *bk_json_take(bk_json *v, int i);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_JSON_H */
