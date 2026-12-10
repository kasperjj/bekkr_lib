/*
 * Shared between the library's source files; not part of the API.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_LIBRARY_INTERNAL_H
#define BEKKR_LIBRARY_INTERNAL_H

#include <stdint.h>

#include "bekkr/library.h"

typedef void (*bkl_free_fn)(const bk_unit_class *);

typedef struct {
    const bk_unit_class *cls;
    bkl_free_fn release;
} owned_t;

typedef struct {
    char *name;
    const bk_unit_class *cls;    /* what bk_library_class returns */
    owned_t *owned;              /* classes to free with it, in build order */
    int nowned, capowned;
    char **strips;               /* mixers: strip names by index */
    int nstrips;
} entry_t;

struct bk_library {
    bk_json *doc;
    bk_library_resolver res;
    entry_t *cache;
    int ncache, capcache;
    char *building[64];          /* the chain being built, to catch cycles */
    int depth;
    char error[512];
    char *warnings;
    size_t nwarn;
    /* players following a score (bk_library_play_score) */
    struct bkl_follow *follow;
    int nfollow, capfollow;
};

typedef struct bkl_follow {
    bk_engine *engine;
    int player;
    char *score;
    uint32_t next_pass;    /* the pass to compose next */
    int waiting;           /* a queued pass hasn't taken over yet */
    uint32_t mark;         /* the player's switch count when it was queued */
} bkl_follow;

char *bkl_dup_str(const char *s);
int  bkl_fail(bk_library *lib, const char *path, const char *fmt, ...);
void bkl_warn(bk_library *lib, const char *path, const char *fmt, ...);
void bkl_check_keys(bk_library *lib, const bk_json *obj, const char *path, const char *const *known);
int  bkl_valid_name(const char *s);
int  bkl_is_number(const bk_json *v);
int  bkl_num_field(bk_library *lib, const bk_json *obj, const char *key, double def, double *out, const char *path);
int  bkl_bool_field(bk_library *lib, const bk_json *obj, const char *key, int def, int *out, const char *path);
int  bkl_str_eq_ci(const char *a, const char *b);
int  bkl_param_value(bk_library *lib, const bk_param_info *pi, const bk_json *v, float *out, const char *path);
int  bkl_param_index(bk_library *lib, const bk_unit_class *cls, const char *id, const char *what, const char *path);
entry_t *bkl_cached(bk_library *lib, const char *name);
const bk_unit_class *bkl_item_class(bk_library *lib, const char *name);
int  bkl_strip_of(const entry_t *e, const char *name);
const char *bkl_kind_of(const bk_json *item);
int  bkl_target_of(bk_library *lib, const bk_json *v, const entry_t *mix, const char *path, int *out);
int  bkl_pitch_class(const bk_json *v, int *out);
int  bkl_scale_of(const bk_json *v, int *out);
bk_sequence *bkl_sequence_of(bk_library *lib, const char *name);
/* The "mixer" an item names, built (NULL, NULL if it names none). 0 on error. */
int  bkl_mixer_of(bk_library *lib, const bk_json *item, const char *path, const char **mixer, const entry_t **mix);
/* The lane for obj's "target" and "param" in s, or -1 (error set). */
int  bkl_lane(bk_library *lib, bk_sequence *s, const bk_json *obj, const char *mixer, const entry_t *mix,
              const char *path);

/* Adds `cls` to what `e` frees (freeing it now if that fails). 0 on failure. */
int  bkl_own(entry_t *e, const bk_unit_class *cls, bkl_free_fn f);

/* library_synth.c */
const bk_unit_class *bkl_build_synth(bk_library *lib, entry_t *e, const bk_json *item, const char *name,
                                     const char *path);

/* library_score.c */
bk_sequence *bkl_compose(bk_library *lib, const char *name, uint32_t pass);
void bkl_follow_clear(bk_library *lib, const bk_engine *e);

#endif /* BEKKR_LIBRARY_INTERNAL_H */
