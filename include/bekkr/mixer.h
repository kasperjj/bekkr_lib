/*
 * bk_mixer — channel strips, sub-mix buses, send buses and a master,
 * built into one unit.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A mixer is a tree of strips. Every strip ends in a bk_channel (trim,
 * polarity, pan, fader, mute) and may hold a chain of insert effects
 * before it:
 *
 *   source or input ─ inserts ─ channel ─┐
 *   source or input ─ inserts ─ channel ─┼─ bus: inserts ─ channel ─┐
 *                                        │                          ├─ master: inserts ─ channel ─ out
 *   source or input ─ inserts ─ channel ─┴──────────────────────────┘
 *
 *  - Channels carry the signals. A source channel owns a unit (an
 *    instrument, a poly, a patch, a sampler) that lives inside the
 *    mixer; an input channel takes audio from the mixer's own inputs.
 *  - Buses sum whatever is routed to them, run their inserts, and pass
 *    through their own strip to their parent: sub-mixes (drums, keys)
 *    nest to any depth under the master.
 *  - Sends tap a channel or bus pre- or post-fader and feed a bus at
 *    their own level. A send/return ("aux") bus is simply a bus that
 *    receives sends, usually with a fully wet effect as its insert (set
 *    the effect's mix to 1) and its return level on its fader. Several
 *    sources share one reverb that way, and a bus can send to another
 *    (reverb into delay) as long as nothing loops back.
 *
 * Paths are mono or stereo: a mono source stays mono through mono
 * inserts and is panned by its channel; buses are stereo. A mono insert
 * on a stereo path runs as a pair, one per side, sharing its settings.
 *
 * Everything becomes params of the built unit, named "<strip>.<control>"
 * ("drums.level", "keys.mute", "vox.send.verb" for a send level), plus any
 * source or insert params you expose ("keys.source.shape",
 * "master.glue.threshold"). Solo is the mixer's own: soloing a channel or
 * a bus silences every channel that is not soloed and not inside a
 * soloed bus; buses are never silenced by solo, so effect returns keep
 * playing what the soloed channels send them.
 *
 * Metering: every strip meters its level post- and pre-fader; read it
 * with bk_mixer_meter_level(). The ballistics are mixer params shared by
 * all strips: "meter.mode", "meter.fall", "meter.hold", "meter.window",
 * "meter.clip" ("meter" is therefore not a strip name).
 *
 * Notes are not routed: play a source channel's unit through
 * bk_mixer_source(). Inserts with lookahead (maximizer) delay their path;
 * the mixer does not compensate, so keep them on the master.
 *
 * Example:
 *   bk_mixer_builder *m = bk_mixer_builder_new("song", "Song");
 *   int verb  = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
 *   int drums = bk_mixer_add_bus(m, "drums", BK_MIXER_MASTER);
 *   int kick  = bk_mixer_add_source(m, "kick", &bk_kick_class, drums);
 *   int keys  = bk_mixer_add_source(m, "keys", keys_poly, BK_MIXER_MASTER);
 *   int plate = bk_mixer_insert(m, verb, &bk_plate_class, "plate");
 *   bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
 *   bk_mixer_send(m, keys, verb, -12.0f, 0);
 *   bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
 *   int bass  = bk_mixer_add_source(m, "bass", bass_poly, BK_MIXER_MASTER);
 *   bk_mixer_sidechain(m, bk_mixer_insert(m, bass, &bk_compressor_class, "duck"), kick, 0);
 *   bk_mixer_set(m, drums, BK_MIXER_LEVEL, -3.0f);
 *   const bk_unit_class *mix = bk_mixer_build(m);
 *   void *u = bk_unit_new(mix, 48000.0f);
 *   bk_kick_class.note_on(bk_mixer_source(mix, u, kick), 55.0f, 1.0f);
 */
#ifndef BEKKR_MIXER_H
#define BEKKR_MIXER_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bk_mixer_builder bk_mixer_builder;

/* The master bus: always strip 0. */
#define BK_MIXER_MASTER 0

/* The controls of a strip (its channel), as params of the built mixer. */
typedef enum bk_mixer_control {
    BK_MIXER_TRIM = 0,   /* dB, -24 .. 12 */
    BK_MIXER_POLARITY,   /* bool */
    BK_MIXER_PAN,        /* -1 .. 1: pan for mono paths, balance for stereo */
    BK_MIXER_LEVEL,      /* dB, -80 (silence) .. 6 */
    BK_MIXER_MUTE,       /* bool */
    BK_MIXER_SOLO,       /* bool; not on the master */
    BK_MIXER_NUM_CONTROLS
} bk_mixer_control;

bk_mixer_builder *bk_mixer_builder_new(const char *id, const char *name);
void bk_mixer_builder_free(bk_mixer_builder *b);
/* The first error, or "" if none. After an error every call fails. */
const char *bk_mixer_error(const bk_mixer_builder *b);

/* Strips return their index (> 0), or -1 on error. Names must be unique
 * and made of letters, digits, '_' and '-'; they prefix param ids. */

/* A bus feeding `parent` (BK_MIXER_MASTER or another bus). */
int bk_mixer_add_bus(bk_mixer_builder *b, const char *name, int parent);
/* A channel whose signal comes from `source` (its first one or two
 * outputs), a unit living inside the mixer, routed to `bus`. */
int bk_mixer_add_source(bk_mixer_builder *b, const char *name, const bk_unit_class *source,
                        int bus);
/* A channel fed from the mixer's own inputs: `channels` (1 or 2) new
 * input ports named "<name>" or "<name>_left" / "<name>_right". */
int bk_mixer_add_input(bk_mixer_builder *b, const char *name, int channels, int bus);

/* Appends an insert effect to a strip's chain (before its fader), in
 * order. Returns an insert handle, or -1. */
int bk_mixer_insert(bk_mixer_builder *b, int strip, const bk_unit_class *cls, const char *name);
/* Build-time value of an insert's param (both halves of a pair). */
bk_status bk_mixer_insert_set(bk_mixer_builder *b, int insert, int param, float value);
/* Makes an insert param a mixer param, "<strip>.<insert>.<param id>". */
bk_status bk_mixer_expose_insert(bk_mixer_builder *b, int insert, int param);

/* Build-time value / exposure ("<strip>.source.<param id>") of a source
 * channel's unit param. */
bk_status bk_mixer_source_set(bk_mixer_builder *b, int strip, int param, float value);
bk_status bk_mixer_expose_source(bk_mixer_builder *b, int strip, int param);

/* Initial value of a strip control. */
bk_status bk_mixer_set(bk_mixer_builder *b, int strip, bk_mixer_control control, float value);

/* A send from a channel or bus to `bus`, tapped after (pre_fader = 0) or
 * before (1) the fader, at `level_db` (-80 .. 6). Becomes the param
 * "<from>.send.<bus>". Fails if it would make a loop. */
bk_status bk_mixer_send(bk_mixer_builder *b, int from, int bus, float level_db, int pre_fader);

/* Feeds a strip's signal, after (pre_fader = 0) or before (1) its fader,
 * into the key (sidechain) inputs of `insert`, e.g. the kick into a
 * compressor on the bass. The insert needs key inputs (BK_PORT_KEY); if
 * it has a "sidechain" param, that is set to listen to the key (an
 * explicit bk_mixer_insert_set still wins). A stereo key reaches a
 * stereo insert's two key inputs, the two sides of a mono insert doubled
 * on a stereo path, or is summed into a single key input. Fails if it
 * would make a loop (the strip hears the insert's own output). */
bk_status bk_mixer_sidechain(bk_mixer_builder *b, int insert, int from, int pre_fader);

/* Validates and builds. NULL on error (see bk_mixer_error; the builder
 * is kept and must be freed); on success the builder is consumed. */
const bk_unit_class *bk_mixer_build(bk_mixer_builder *b);

/* Frees a built mixer after all its instances. NULL is ignored. */
void bk_mixer_class_free(const bk_unit_class *cls);

/* Param index of a strip control or of a send's level, or -1. */
int bk_mixer_param_index(const bk_unit_class *cls, int strip, bk_mixer_control control);
int bk_mixer_send_param_index(const bk_unit_class *cls, int from, int bus);

/* The class and live instance of a source channel's unit, e.g. to play
 * notes on it. NULL for other strips. */
const bk_unit_class *bk_mixer_source_class(const bk_unit_class *cls, int strip);
void *bk_mixer_source(const bk_unit_class *cls, void *mixer, int strip);

/* The class and live instance of an insert (handle from
 * bk_mixer_insert), e.g. a loudness meter or a compressor to read. A
 * mono insert on a stereo path is a pair: side 0 is left, 1 right;
 * otherwise only side 0 exists. NULL if there is no such insert. */
const bk_unit_class *bk_mixer_insert_class(const bk_unit_class *cls, int insert);
void *bk_mixer_insert_unit(const bk_unit_class *cls, void *mixer, int insert, int side);

/* Level of a strip, post-fader (pre = 0) or pre-fader (1), from any
 * thread (see bekkr/meter.h). Pre-fader readings stay at the floor while
 * the "meter.mode" param is post-only. */
bk_status bk_mixer_meter_level(const bk_unit_class *cls, void *mixer, int strip, int pre,
                               bk_meter_stamp *stamp, bk_level_reading *out);
/* Stereo correlation and balance of a strip, from any thread. */
bk_status bk_mixer_meter_stereo(const bk_unit_class *cls, void *mixer, int strip, int pre,
                                bk_meter_stamp *stamp, bk_stereo_reading *out);
/* Clears a strip's (or with strip -1 every strip's) latched maxima and
 * clip counts at the next block, from any thread. */
void bk_mixer_meter_reset(const bk_unit_class *cls, void *mixer, int strip);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MIXER_H */
