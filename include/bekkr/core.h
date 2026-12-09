/*
 * bekkr — core types shared by every DSP unit.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * ── Conventions ────────────────────────────────────────────────────────
 *
 * Every unit `bk_<name>` follows the same shape:
 *
 *   bk_<name>                     plain struct; allocate it however you
 *                                 like (stack, static, heap). Treat its
 *                                 fields as private.
 *   bk_<name>_memory_size(sr)     only for units that need delay lines or
 *                                 other buffers: bytes the host must
 *                                 provide to init.
 *   bk_<name>_init(u, sr[, mem, size])
 *                                 set every param to its default, clear
 *                                 state. Never allocates.
 *   bk_<name>_reset(u)            clear runtime state (tails, phases),
 *                                 keep params.
 *   bk_<name>_set_param(u, p, v)  set param `p` (a BK_<NAME>_* enum) to
 *                                 `v` in the param's real unit. Values are
 *                                 clamped to the param's range. Cheap
 *                                 enough to call every sample for
 *                                 audio-rate modulation.
 *   bk_<name>_get_param(u, p)     current (clamped) value.
 *   bk_<name>_tick(...)           process one sample.
 *   bk_<name>_process(...)        process a block. Input and output
 *                                 buffers may be the same (in-place).
 *   bk_<name>_seed(u, seed)       only for units with randomness: set the
 *                                 seed. The random sequence restarts from
 *                                 it now and on every reset, so renders
 *                                 are repeatable. 0 selects the unit's
 *                                 default seed.
 *   bk_<name>_class               self-description: name, params with
 *                                 ranges/units/descriptions, channel
 *                                 counts, plus a generic function table.
 *
 * Units are not thread-safe: if params are changed from another thread
 * than the one processing audio, the host must synchronize (e.g. queue
 * changes and apply them at the top of the audio callback).
 *
 * Units do not flush denormals. On x86 hosts, enable flush-to-zero /
 * denormals-are-zero in the audio thread to avoid CPU spikes as reverb
 * and filter tails decay.
 */
#ifndef BEKKR_CORE_H
#define BEKKR_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BK_VERSION_MAJOR 0
#define BK_VERSION_MINOR 1
#define BK_VERSION_PATCH 0

/* ── Status codes ─────────────────────────────────────────────────── */

typedef enum bk_status {
    BK_OK = 0,
    BK_ERR_ARGUMENT = -1,     /* null pointer, bad sample rate, ... */
    BK_ERR_MEMORY_SIZE = -2,  /* provided memory smaller than required */
    BK_ERR_OUT_OF_MEMORY = -3 /* an allocation failed */
} bk_status;

/* ── Parameter description ────────────────────────────────────────── */

typedef enum bk_param_type {
    BK_PARAM_FLOAT = 0,  /* continuous value */
    BK_PARAM_INT,        /* whole numbers only; set_param rounds */
    BK_PARAM_ENUM,       /* index into `choices`; set_param rounds */
    BK_PARAM_BOOL        /* 0 or 1 */
} bk_param_type;

/* Suggested mapping for a knob or slider. Purely a UI hint; set_param
 * always takes the value in the param's real unit. */
typedef enum bk_param_curve {
    BK_CURVE_LINEAR = 0,
    BK_CURVE_LOG         /* perceptually even on a log scale (Hz, s) */
} bk_param_curve;

typedef struct bk_param_info {
    const char *id;           /* stable machine name, e.g. "cutoff" */
    const char *name;         /* display name, e.g. "Cutoff" */
    const char *unit;         /* "Hz", "s", "dB", "cents", "st", or "" */
    const char *description;  /* what it does musically */
    bk_param_type  type;
    bk_param_curve curve;
    float min;
    float max;
    float def;                /* value after init */
    int num_choices;          /* BK_PARAM_ENUM only, else 0 */
    const char *const *choices;
} bk_param_info;

/* ── Building blocks embedded in unit structs ─────────────────────── */

/* A circular delay line over host-provided memory. Declared here only so
 * unit structs can embed it; like every unit field, treat it as
 * private. */
typedef struct bk_delay_line {
    float *buf;
    int    len;   /* samples */
    int    pos;   /* next write position */
} bk_delay_line;

/* ── Port description ─────────────────────────────────────────────────
 *
 * Inputs and outputs carry either audio or control signals. Both run at
 * the audio rate; the difference is meaning and range. Audio is nominally
 * -1 .. 1. Control signals (LFOs, envelopes, sequencers) declare their
 * range: typically 0 .. 1 (unipolar) or -1 .. 1 (bipolar), or a unit such
 * as semitones. Hosts use the range to scale modulation (see
 * bk_param_modulate). */

typedef enum bk_port_kind {
    BK_PORT_AUDIO = 0,
    BK_PORT_CONTROL,
    BK_PORT_KEY       /* sidechain: an audio input that steers the unit (what a
                         compressor listens to) without being heard. Key
                         inputs come after a unit's main inputs. */
} bk_port_kind;

typedef struct bk_port_info {
    const char *id;           /* stable machine name, e.g. "out", "inverted" */
    const char *name;         /* display name */
    const char *unit;         /* "" for audio and plain 0..1 / -1..1 control */
    const char *description;
    bk_port_kind kind;
    float min;                /* nominal range */
    float max;
} bk_port_info;

/* ── Unit flags ───────────────────────────────────────────────────── */

/* The unit makes sound of its own even when its input is silent (e.g.
 * crackle, hiss), so "silence in, silence out" does not hold. */
#define BK_UNIT_SELF_NOISE 0x1u
/* The unit plays several notes at once (e.g. a bk_poly): note_off(f)
 * releases note f while other held notes keep sounding, so the
 * one-note-at-a-time legato rule of the note contract does not apply. */
#define BK_UNIT_POLYPHONIC 0x2u

/* ── Unit class: self-description + generic interface ─────────────────
 *
 * Every unit exposes a `const bk_unit_class bk_<name>_class`. Hosts that
 * want to treat units uniformly (plugin wrappers, scripting bindings,
 * patchers, auto-generated UIs) can drive any unit through it without
 * knowing its concrete type. The function pointers take the unit struct
 * as `void *`.
 *
 * Generic process uses arrays of channel pointers: in[0..num_inputs-1],
 * out[0..num_outputs-1]. Generators have num_inputs == 0 and receive
 * in == NULL. Units with more than one input document what each channel
 * means (e.g. stereo L/R, or carrier + modulator).
 *
 * Unit definitions use designated initializers, so fields added later
 * default to NULL/0. */

/* ── Events and transport ─────────────────────────────────────────── */

/* A time-stamped instruction for a unit, delivered at an exact sample by
 * bk_unit_process_events(). */
typedef enum bk_event_type {
    BK_EVENT_NOTE_ON = 0,    /* value: Hz, velocity: 0 .. 1 */
    BK_EVENT_NOTE_OFF,       /* value: Hz */
    BK_EVENT_PARAM,          /* param: index, value: new value */
    BK_EVENT_ALL_NOTES_OFF,  /* release every held note */
    BK_EVENT_TRIGGER         /* fire a sound effect (bk_sfx): param: which one,
                                value: pitch offset in semitones, velocity: 0 .. 1,
                                x, y: where, relative to the listener */
} bk_event_type;

typedef struct bk_event {
    int32_t frame;     /* sample offset in the block, 0 .. frames-1 */
    int16_t type;      /* bk_event_type */
    int16_t target;    /* where inside the receiver: 0 = the unit itself;
                          a mixer reads it as the strip of a source channel */
    int32_t param;     /* BK_EVENT_PARAM: param index */
    float   value;     /* note frequency in Hz, or the param value */
    float   velocity;  /* BK_EVENT_NOTE_ON, BK_EVENT_TRIGGER */
    float   x, y;      /* BK_EVENT_TRIGGER: position (0, 0 = at the listener) */
} bk_event;

/* What the music is doing harmonically, when the host knows. */
#define BK_HARMONY_MAX_CHORD 8
typedef struct bk_harmony {
    int key;          /* tonic pitch class, 0 = C .. 11 = B */
    int scale;        /* bk_scale (bekkr/harmony.h) */
    int chord[BK_HARMONY_MAX_CHORD];   /* the chord now, as notes (their pitch
                                          classes are what count) */
    int chord_size;   /* 0: no chord, only the key */
} bk_harmony;

/* The host's musical clock, as it stands at the first sample of a block. */
typedef struct bk_transport {
    double tempo;          /* BPM, > 0 */
    double beat;           /* position in quarter notes from the song start */
    int    playing;        /* nonzero while the song runs */
    int    beats_per_bar;  /* time signature, e.g. 3 for 3/4 (0 means 4) */
    int    beat_unit;      /* e.g. 4 for 3/4 (0 means 4) */
    const bk_harmony *harmony;   /* the harmony now, or NULL when unknown; valid
                                    only during the call it is passed to */
} bk_transport;

/* Moves `t` on by `frames` samples at its tempo, while playing. */
void bk_transport_advance(bk_transport *t, int frames, float sample_rate);

/* Kinds of meter a unit can carry (see the class's `meter` hook). */
typedef enum bk_meter_kind {
    BK_METER_LEVEL = 0,      /* bk_level_meter: peak, RMS, clips, stereo */
    BK_METER_LOUDNESS,       /* bk_loudness_meter: LUFS, range, true peak */
    BK_METER_GAIN_REDUCTION  /* bk_gr_meter: how far dynamics turn down */
} bk_meter_kind;

typedef struct bk_unit_class {
    const char *id;           /* stable machine name, e.g. "ladder" */
    const char *name;         /* display name, e.g. "Ladder Filter" */
    const char *category;     /* "oscillator", "filter", "delay", "reverb", ... */
    const char *description;  /* what it sounds like and when to use it */
    const char *references;   /* literature the design draws on, or NULL */
    int num_inputs;           /* input channels */
    int num_outputs;          /* output channels */
    /* Optional per-channel descriptions; NULL means every channel is
     * audio (-1 .. 1). Use bk_unit_input()/bk_unit_output() to read them
     * with the defaults filled in. */
    const bk_port_info *inputs;
    const bk_port_info *outputs;
    int num_params;
    const bk_param_info *params;
    size_t state_size;        /* sizeof(bk_<name>) */
    unsigned flags;           /* BK_UNIT_* flags */

    /* Bytes of external memory needed at `sample_rate`; NULL when the
     * unit needs none. Units with a user-sized buffer (e.g. delay) report
     * the size for the maximum range advertised in `params`.
     * memory_size and init receive the class itself, so classes built at
     * run time (patches) can find their own description; fixed units
     * ignore it. Call them as cls->init(cls, unit, ...). */
    size_t (*memory_size)(const struct bk_unit_class *cls, float sample_rate);
    bk_status (*init)(const struct bk_unit_class *cls, void *unit, float sample_rate,
                      void *memory, size_t memory_size);
    void  (*reset)(void *unit);
    void  (*set_param)(void *unit, int param, float value);
    float (*get_param)(const void *unit, int param);
    void  (*process)(void *unit, const float *const *in, float *const *out, int frames);

    /* Optional note input; NULL when the unit takes no notes. Pitched
     * voices start (or glide to) `frequency` Hz; percussion ignores the
     * frequency and fires. `velocity` is 0 .. 1. Envelopes treat
     * note_on/note_off as their gate.
     *
     * Note contract, which every unit keeps and hosts (bk_poly) rely on:
     *  1. note_on(f, v) starts note f. A unit that plays one note at a
     *     time moves to f if another note is held (retriggering or
     *     gliding legato, as the unit or its params decide), and f
     *     becomes the current note.
     *  2. note_off(f) releases note f only if f is the current (held)
     *     note, matched within a relative 1e-4 (|a/b − 1| < 1e-4); a
     *     note_off for any other frequency is ignored. Units that keep a
     *     stack of held notes (envelopes, granular_freeze) remove f and
     *     release when no note is left held.
     *  3. So a host can rely on two transitions: retrigger is
     *     note_off(old) then note_on(new); legato is note_on(new) then
     *     note_off(old), and that late note_off(old) never releases the
     *     new note.
     *  4. Units without a sustain phase (drums, decaying voices, AD
     *     envelopes) may ignore note_off or leave it NULL.
     *  5. Units flagged BK_UNIT_POLYPHONIC play many notes at once:
     *     note_off(f) releases the voice playing f (and is ignored if
     *     none is), while other notes keep sounding; rules 1 and 3's
     *     one-note legato do not apply to them.
     * A unit's typed bk_<id>_note_off() without a frequency, where it
     * exists, releases whatever is playing; the class hook adds the
     * frequency check. */
    void  (*note_on)(void *unit, float frequency, float velocity);
    void  (*note_off)(void *unit, float frequency);

    /* Optional: nonzero while the unit may still produce output with no
     * further input or notes (a voice still sounding, an envelope not yet
     * idle). Lets voice allocators reuse finished voices. NULL means
     * unknown; hosts fall back to watching the output level. */
    int   (*active)(const void *unit);

    /* Optional; NULL when the unit uses no randomness. See
     * bk_<name>_seed above. */
    void  (*seed)(void *unit, uint32_t seed);

    /* Optional: the unit's meters, so hosts can find them without knowing
     * the unit. Returns meter number `index` (0, 1, ...) and sets its
     * kind, or returns NULL past the last. The pointer is a
     * bk_level_meter, bk_loudness_meter or bk_gr_meter (bekkr/meter.h) by
     * kind; read it with that meter's _read() from any thread. */
    void *(*meter)(void *unit, int index, bk_meter_kind *kind);

    /* Optional: handle an event (see bk_event). NULL means the default:
     * note events go to note_on/note_off, param events to set_param,
     * all-notes-off is ignored. Containers (patch, poly, mixer) set it to
     * route events inside. Called between process() calls, never
     * during one. */
    void  (*event)(void *unit, const bk_event *event);

    /* Optional: follow the host's transport. Called before a block with
     * the transport at its first sample. Tempo-synced units take the
     * tempo and, while it plays, lock their beat position to it; when it
     * stops they keep running at the last tempo. */
    void  (*transport)(void *unit, const bk_transport *transport);
} bk_unit_class;

/* ── Registry ─────────────────────────────────────────────────────── */

/* All units compiled into the library, in a stable order. */
int bk_unit_count(void);
const bk_unit_class *bk_unit_at(int index);
/* Look up by `id`; NULL if unknown. */
const bk_unit_class *bk_unit_find(const char *id);
/* Index of a param by `id`, or -1. */
int bk_param_find(const bk_unit_class *cls, const char *param_id);

/* Port description with defaults filled in (audio, -1 .. 1, ids "in",
 * "in_left", ... ). Returns NULL for an out-of-range index. */
const bk_port_info *bk_unit_input(const bk_unit_class *cls, int index);
const bk_port_info *bk_unit_output(const bk_unit_class *cls, int index);

/* ── Param scaling and modulation ─────────────────────────────────────
 *
 * Normalized values run 0 .. 1 along the param's curve: linear params
 * map linearly, log params evenly in ratio (octaves for Hz), discrete
 * params round. */
float bk_param_to_normalized(const bk_param_info *info, float value);
float bk_param_from_normalized(const bk_param_info *info, float normalized);

/* Offset `base` by `amount` in normalized units along the param's curve
 * and clamp to the range: amount 0.1 on a log cutoff moves it a tenth of
 * its octave span. A modulator typically passes source × depth, with the
 * source scaled to -1 .. 1 or 0 .. 1. */
float bk_param_modulate(const bk_param_info *info, float base, float amount);

/* ── Optional heap helpers ────────────────────────────────────────────
 *
 * Convenience for hosts that don't care about allocation: allocate the
 * unit struct and any external memory with malloc, then init. Do not
 * call from the audio thread. The returned pointer is the unit itself,
 * usable with both the generic class functions and the typed API. */
void *bk_unit_new(const bk_unit_class *cls, float sample_rate);

/* Processes a block with events placed at their exact samples: the
 * block is split at each event's frame, and the event is applied (with
 * the class's event hook, or the default) before the sample it is
 * stamped with. Events must be sorted by frame; frames outside the block
 * are clamped into it. `transport`, if given, is passed to the class's
 * transport hook first. Units with more than BK_MAX_SPLIT_PORTS inputs
 * or outputs get every event at the block start instead. */
#define BK_MAX_SPLIT_PORTS 32
void bk_unit_process_events(const bk_unit_class *cls, void *unit,
                            const float *const *in, float *const *out, int frames,
                            const bk_event *events, int num_events,
                            const bk_transport *transport);
/* The unit's main inputs: its inputs before the first key input. */
int bk_unit_main_inputs(const bk_unit_class *cls);
/* Applies one event now (the class's event hook, or the default). */
void bk_unit_event(const bk_unit_class *cls, void *unit, const bk_event *event);
void  bk_unit_free(void *unit);

/* ── Small helpers ────────────────────────────────────────────────── */

/* MIDI note number → Hz (A4 = note 69 = 440 Hz). Fractional notes ok. */
float bk_note_to_hz(float note);
/* Note length in beats → seconds at `bpm`. E.g. an eighth note is 0.5. */
float bk_beats_to_seconds(float beats, float bpm);
float bk_db_to_gain(float db);
float bk_gain_to_db(float gain);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CORE_H */
