/*
 * bk_patch — compose units into a new unit.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A patch is a small graph of unit instances ("nodes") wired together:
 * audio connections between ports, and modulation connections from any
 * output (typically a control source such as an envelope or LFO) to any
 * param. Building a patch yields an ordinary bk_unit_class, so a patch is
 * itself a unit: it has params, ports, note hooks and memory needs, it
 * can be placed inside another patch, wrapped for polyphony, or driven by
 * any host that speaks the generic unit interface.
 *
 *   bk_patch_builder *b = bk_patch_builder_new("acid", "Acid Voice");
 *   int osc  = bk_patch_add(b, &bk_saw_stack_class, "osc");
 *   int fenv = bk_patch_add(b, &bk_env_adsr_class,  "filter_env");
 *   int aenv = bk_patch_add(b, &bk_env_adsr_class,  "amp_env");
 *   int filt = bk_patch_add(b, &bk_ladder_class,    "filter");
 *   int vca  = bk_patch_add(b, &bk_vca_class,       "vca");
 *   int out  = bk_patch_add_output(b, "out", "Out");
 *
 *   bk_patch_set(b, filt, BK_LADDER_CUTOFF, 200.0f);   // base, before the envelope
 *   bk_patch_set(b, vca, BK_VCA_GAIN, 0.0f);           // closed until the envelope opens it
 *   bk_patch_connect(b, osc, 0, filt, 0);
 *   bk_patch_connect(b, filt, 0, vca, 0);
 *   bk_patch_connect(b, vca, 0, BK_PATCH_IO, out);
 *   bk_patch_modulate(b, fenv, 0, filt, BK_LADDER_CUTOFF, 0.5f);  // up to +5 octaves
 *   bk_patch_modulate(b, aenv, 0, vca, BK_VCA_GAIN, 1.0f);
 *   bk_patch_expose(b, "cutoff", "Cutoff", filt, BK_LADDER_CUTOFF);
 *
 *   const bk_unit_class *acid = bk_patch_build(b);   // consumes the builder
 *   void *voice = bk_unit_new(acid, 48000.0f);
 *   acid->note_on(voice, bk_note_to_hz(45), 1.0f);
 *
 * ── Semantics ─────────────────────────────────────────────────────────
 *
 * Execution: one sample at a time, nodes in dependency order, so
 * modulation is truly audio-rate. A connection that closes a loop is
 * delayed by one sample (as in any modular system); everything else is
 * immediate.
 *
 * Audio connections: several sources connected to one input are summed.
 * BK_PATCH_IO as the source node means a patch input, as the destination
 * node a patch output.
 *
 * Modulation: the source output is scaled by its declared range — a
 * bipolar port (min < 0) to -1 .. 1, a unipolar one to 0 .. 1 — times
 * `depth`, and applied with bk_param_modulate(): depth 1 sweeps the
 * param's whole range along its curve (octaves for a log cutoff). Several
 * modulations of one param add. The param's own value is the base; a
 * modulated value is only pushed to the node when it changes.
 *
 * Seeds: nodes with a seed hook get distinct default seeds, so two noise
 * sources in one patch never run in lockstep; the patch's own seed hook
 * derives a decorrelated seed per node from one value.
 *
 * Params: only exposed params are visible from outside. An exposed param
 * mirrors its target's range, unit and type; setting it sets the target's
 * base value, and that of any further targets added with
 * bk_patch_expose_also. Params that are not exposed keep their build-time values
 * (bk_patch_set).
 *
 * Notes: note_on/note_off go to every node with note hooks, unless
 * routing is narrowed with bk_patch_route_notes, or shaped per node with
 * bk_patch_note_zone (key and velocity ranges, crossfades, transpose,
 * detune, start delay). The patch's `active` reports activity if any
 * node with an active hook is active, or a delayed note is pending.
 *
 * Layering: zones turn a patch into a layered voice (several sub-voice
 * nodes, split or crossfaded by key and velocity, octave or detuned
 * doublings, late-entering swells, and since they sit in one patch they
 * can be wired into each other) or, with bk_poly nodes, into a split /
 * layered instrument of independent parts feeding shared effects.
 *
 * Idle nodes: a node that takes notes, reports `active`, and has nothing
 * wired into it is skipped while idle (its outputs read 0), so layers
 * that are not playing cost nothing.
 *
 * Memory: all node state and buffers live in the patch's external memory
 * (memory_size of the built class); building allocates, running never
 * does.
 */
#ifndef BEKKR_PATCH_H
#define BEKKR_PATCH_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Node index standing for the patch's own inputs/outputs. */
#define BK_PATCH_IO (-1)

typedef struct bk_patch_builder bk_patch_builder;

/* Which notes a node hears, and how (see bk_patch_note_zone). Keys are
 * MIDI note numbers (60 = C4, fractional allowed), velocities 0 .. 1. */
typedef struct bk_note_zone {
    float key_lo, key_hi;   /* inclusive key range */
    float vel_lo, vel_hi;   /* inclusive velocity range */
    float key_fade;         /* semitones over which the layer fades in at each inner key edge; 0 = hard */
    float vel_fade;         /* velocity span of the fade at each inner velocity edge; 0 = hard */
    float transpose;        /* semitones added to every note */
    float detune;           /* cents added to every note */
    float delay;            /* seconds before the node receives its note_on, 0 .. 10 */
} bk_note_zone;

/* Every note, unchanged: start from this and adjust. */
#define BK_NOTE_ZONE_ALL { 0.0f, 127.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }

/* Start a patch. `id` and `name` become the built class's id and name. */
bk_patch_builder *bk_patch_builder_new(const char *id, const char *name);
/* Discard a builder without building it. */
void bk_patch_builder_free(bk_patch_builder *b);

/* Optional metadata for the built class. */
void bk_patch_describe(bk_patch_builder *b, const char *category, const char *description);

/* Literature the patch follows, shown as the class's `references`. */
void bk_patch_set_references(bk_patch_builder *b, const char *references);

/* Add a node; returns its index, or -1 on error. `name` is for errors and
 * introspection (may be NULL). The class must outlive the built patch. */
int bk_patch_add(bk_patch_builder *b, const bk_unit_class *cls, const char *name);

/* Set a node param's base value (default: the param's default). */
bk_status bk_patch_set(bk_patch_builder *b, int node, int param, float value);

/* Declare patch ports; return the port index. Kind/range default to
 * audio -1 .. 1; bk_patch_add_port takes a full description. */
int bk_patch_add_input(bk_patch_builder *b, const char *id, const char *name);
int bk_patch_add_output(bk_patch_builder *b, const char *id, const char *name);
int bk_patch_add_port(bk_patch_builder *b, int is_output, const bk_port_info *info);

/* Audio/control wire from an output to an input. */
bk_status bk_patch_connect(bk_patch_builder *b, int src_node, int src_out,
                           int dst_node, int dst_in);

/* Modulation wire from an output to a param. */
bk_status bk_patch_modulate(bk_patch_builder *b, int src_node, int src_out,
                            int dst_node, int dst_param, float depth);

/* Make a node param visible as a patch param; returns its index. */
int bk_patch_expose(bk_patch_builder *b, const char *id, const char *name,
                    int node, int param);

/* Let exposed param `exposed` also drive another node param. The
 * exposed value's normalized position n (0 .. 1 along its own curve) is
 * mapped to from + n·(to - from) along the target's range and curve:
 * (0, 1) follows, (1, 0) moves opposite (a crossfade), (0.2, 0.6) covers
 * part of the range. The target's build-time value is replaced. */
bk_status bk_patch_expose_also(bk_patch_builder *b, int exposed, int node, int param,
                               float from, float to);

/* Give `node` (which must take notes) a note zone: it hears only notes
 * inside the key and velocity ranges, transposed and detuned, after the
 * delay. Inside a fade edge the layer is attenuated linearly (edges at
 * the ends of the scale, key 0 / 127 and velocity 0 / 1, never fade, so
 * a layer covering velocities 0.45 .. 1 is at full level at 1): for an
 * ordinary node the patch scales its audio outputs by the fade of its
 * latest note; for a polyphonic node (a bk_poly), which plays many
 * notes, the fade scales each note's velocity instead. A note released
 * before its delayed start is dropped. Implies note routing. */
bk_status bk_patch_note_zone(bk_patch_builder *b, int node, const bk_note_zone *zone);

/* Choose whether `node` receives the patch's notes (default: yes, if it
 * has note hooks). */
bk_status bk_patch_route_notes(bk_patch_builder *b, int node, int enabled);

/* Validate and freeze. Returns the class, or NULL with a message
 * available from bk_patch_error(b) — in that case the builder is kept
 * for inspection and must be freed. On success the builder is consumed. */
const bk_unit_class *bk_patch_build(bk_patch_builder *b);
const char *bk_patch_error(const bk_patch_builder *b);

/* Release a built patch class. Free all its instances first. */
void bk_patch_class_free(const bk_unit_class *cls);

/* The class / live instance of node `node` inside an instance of a built
 * patch, e.g. to reach a bk_poly behind effects with bk_poly_set_chord,
 * or a sequencer's typed API. NULL if `cls` is not a patch or the node
 * does not exist. Setting a node's params directly bypasses the patch's
 * modulation bookkeeping: prefer exposed params for that. */
const bk_unit_class *bk_patch_node_class(const bk_unit_class *cls, int node);
void *bk_patch_node(const bk_unit_class *cls, void *patch, int node);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PATCH_H */
