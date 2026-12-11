# bekkr_lib

DSP building blocks from the Bekkr generative music environment as a small, dependency-free C99 library: oscillators, filters,
delays and reverbs you can drop into any project.

- **Plain C99, no dependencies** beyond libm. Compiles as C or C++.
- **No allocation, no globals, no threads.** Every unit is a plain struct you
  place where you like; units that need delay lines take memory from you.
- **Real units.** Cutoff in Hz, time in seconds, drive in dB. Amounts with no
  natural unit (mix, feedback, decay) run 0 … 1.
- **Self-describing.** Every unit reports its name, description, channel
  counts and every parameter's range, default, unit and meaning, so hosts can
  build UIs, bindings or patchers generically.
- **Sample-rate independent.** Voicings tuned at 44.1 kHz are rescaled so units
  sound the same at 48, 96 or 192 kHz.

## Quick start

```c
#include <bekkr/bekkr.h>

bk_osc    osc;
bk_ladder filter;

bk_osc_init(&osc, 48000.0f);
bk_osc_set_param(&osc, BK_OSC_WAVEFORM, BK_OSC_SAW);
bk_osc_set_param(&osc, BK_OSC_FREQUENCY, bk_note_to_hz(45));

bk_ladder_init(&filter, 48000.0f);
bk_ladder_set_param(&filter, BK_LADDER_CUTOFF, 900.0f);
bk_ladder_set_param(&filter, BK_LADDER_RESONANCE, 0.6f);

for (int i = 0; i < frames; i++)
    out[i] = 0.5f * bk_ladder_tick(&filter, bk_osc_tick(&osc));
```

Units with buffers tell you how much memory they need:

```c
size_t size = bk_plate_memory_size(48000.0f);   /* ~145 KB */
bk_plate plate;
bk_plate_init(&plate, 48000.0f, malloc(size), size);
bk_plate_process(&plate, in_l, in_r, out_l, out_r, frames);
```

See [`examples/render_demo.c`](examples/render_demo.c) for a complete program
that renders a sequence through osc → ladder → delay → plate into a WAV file.

## Conventions

Every unit `bk_<name>` has the same shape:

| Function | Purpose |
|---|---|
| `bk_<name>_memory_size(sr)` | Bytes of external memory needed (only units with buffers). |
| `bk_<name>_init(u, sr[, mem, size])` | Set defaults, clear state. Never allocates. |
| `bk_<name>_reset(u)` | Clear tails, phases and buffers; keep params. |
| `bk_<name>_set_param(u, BK_<NAME>_<PARAM>, value)` | Set a param in its real unit. Clamped to range; cheap enough for audio-rate modulation. |
| `bk_<name>_get_param(u, param)` | Current value. |
| `bk_<name>_tick(...)` | One sample. |
| `bk_<name>_process(...)` | A block. In-place is fine. |
| `bk_<name>_class` | Self-description and generic function table. |

Units are not thread-safe. If parameters come from a UI thread, queue the
changes and apply them in the audio callback. Units do not flush denormals:
on x86, enable flush-to-zero in your audio thread.

### Generic use

Every unit also exposes a `bk_unit_class`, so a host can drive any unit
without knowing its type:

```c
for (int k = 0; k < bk_unit_count(); k++) {
    const bk_unit_class *c = bk_unit_at(k);
    printf("%s: %s\n", c->id, c->description);
    for (int i = 0; i < c->num_params; i++)
        printf("  %s %g..%g %s (default %g)\n", c->params[i].id,
               c->params[i].min, c->params[i].max, c->params[i].unit,
               c->params[i].def);
}

const bk_unit_class *c = bk_unit_find("plate");
void *u = bk_unit_new(c, 48000.0f);                      /* malloc helper */
c->set_param(u, bk_param_find(c, "decay"), 0.9f);
c->process(u, inputs, outputs, frames);
bk_unit_free(u);
```

### Modulation and patches

Control units (envelopes, LFOs, sequencers, random and chaotic sources)
run at the audio rate like everything else and declare their outputs'
ranges. `bk_param_modulate()` applies a control value to any param along
the param's own curve, so a depth of 0.5 on a log cutoff sweeps five
octaves.

`bk_patch` wires units into a new unit: audio connections between ports,
modulation connections from any output to any param, chosen params
exposed. The result is an ordinary `bk_unit_class`, so patches nest and
work anywhere a unit does:

```c
bk_patch_builder *b = bk_patch_builder_new("acid", "Acid Voice");
int osc  = bk_patch_add(b, &bk_saw_stack_class, "osc");
int fenv = bk_patch_add(b, &bk_env_adsr_class,  "filter_env");
int aenv = bk_patch_add(b, &bk_env_adsr_class,  "amp_env");
int filt = bk_patch_add(b, &bk_ladder_class,    "filter");
int vca  = bk_patch_add(b, &bk_vca_class,       "vca");
int out  = bk_patch_add_output(b, "out", "Out");
bk_patch_set(b, filt, BK_LADDER_CUTOFF, 200.0f);
bk_patch_set(b, vca, BK_VCA_GAIN, 0.0f);
bk_patch_connect(b, osc, 0, filt, 0);
bk_patch_connect(b, filt, 0, vca, 0);
bk_patch_connect(b, vca, 0, BK_PATCH_IO, out);
bk_patch_modulate(b, fenv, 0, filt, BK_LADDER_CUTOFF, 0.5f);
bk_patch_modulate(b, aenv, 0, vca, BK_VCA_GAIN, 1.0f);
bk_patch_expose(b, "cutoff", "Cutoff", filt, BK_LADDER_CUTOFF);
const bk_unit_class *acid = bk_patch_build(b);

void *voice = bk_unit_new(acid, 48000.0f);
acid->note_on(voice, bk_note_to_hz(45), 1.0f);
```

Patches run sample by sample in dependency order, so modulation is exact
at the audio rate; a loop is delayed by one sample. Every unit skips work
when a param is set to the value it already has, which keeps per-sample
modulation cheap: the voice above costs about 5% more than its units run
alone.

### Polyphony and harmony

`bk_poly_build(voice, max_voices, ...)` turns any unit that takes notes,
including a patch, into a polyphonic unit: voice allocation and stealing,
mono and legato modes with note priority, and unison with detune and
stereo spread. Put time-based effects after the poly, not inside the
voice. `bk_poly_set_chord()` moves a held chord to a new one with the
least motion, gliding voices that support it.

Voices stay mono; the poly places them in the stereo field. Each new
note gets a position from `poly_pan_mode` (centre, alternate, spread
across voices, random, or by pitch) scaled by `poly_pan_amount`, with
unison copies spread around it, using a constant-power pan law. A voice
patch can also take per-voice signals as control inputs:
`voice_pitch` (for key tracking, see `bk_voice_pitch_depth()`),
`voice_pan`, `voice_random`, `voice_velocity` and `voice_gate`. The poly
fills them for each voice, so a cutoff can follow the keyboard or an LFO
can run at a different phase in every voice. `bk_poly_set_voices()`
assigns notes to voices directly, for fixed voice roles and doubled
notes.

Voice stealing is a sound-design tool too. `poly_voices` limits how many
voices may sound and can be changed (or modulated) while playing:
lowering it releases the excess notes chosen by `poly_steal`, raising it
frees voices. Steal policies include newest (earlier notes hold like a
drone), highest (the bass is safe) and lowest (the top line is safe), and
`poly_steal_glide` makes a stolen voice slide to its new note instead of
restarting, so few voices with long glides smear chords together.

### Layering

`bk_patch_note_zone()` gives a node a key range, a velocity range,
crossfade edges, transpose, detune and a start delay. Inside a voice
patch that makes a layered voice: a soft layer that crossfades into a
hard one with velocity, an octave layer that enters late on the upper
keys, layers wired into each other. With `bk_poly` nodes it makes a
split or layered instrument whose parts have their own voice handling
(a legato bass below a polyphonic pad) and share effects. Layers that
are not playing are skipped. See `examples/layers.c`.

### Samples

`bk_sampler` plays audio the host owns (a `bk_sample`: float frames,
mono or stereo, its rate and root key), pitched by the note with key
tracking, from a start offset, forwards or reversed, looping forwards
or back and forth with a crossfaded seam, gated or one-shot.
`bk_sampler_build()` binds a sample to a unit class, so it drops into
patches and polys like any voice: a sampled attack layered over a
synthesized body, or several samplers on key zones for a multi-sample
instrument. Nothing is copied or allocated while playing. See
`examples/sampler.c`, which also loads a WAV file.

### Mixing

`bk_channel` is a channel strip: trim, polarity, pan (constant power for
mono, balance for stereo), a dB fader and mute, all smoothed, with
post-fader outputs for the bus and pre-fader outputs for sends.

`bk_mixer` builds a whole mix into one unit. Channels take a source unit
(an instrument living in the mixer) or the mixer's own inputs; each
strip can hold insert effects; buses sum their members into sub-mixes
that nest under the master; sends tap a channel or bus pre- or
post-fader into any bus, so a send/return bus is a bus with a fully wet
effect on it. Every control becomes a param (`drums.level`,
`keys.send.verb`, `master.glue.threshold`), and solo works across the
tree without silencing effect returns.

Sidechains: `bk_mixer_sidechain` feeds a strip, pre- or post-fader, into
an insert's key input, e.g. the kick into a compressor on the bass. The
compressor and glue compressor have key inputs (port kind
`BK_PORT_KEY`), a `sidechain` param choosing what the detector hears,
and the compressor a key filter. See `examples/mixdown.c`.

### Events and transport

`bk_unit_process_events` runs a block with time-stamped events (notes,
param changes, all notes off) applied at their exact samples, so a host
need not split blocks itself. It works on any unit: patches, polys and
mixers route events inside (a mixer addresses a source channel by its
strip in `target`), and all notes off releases whatever is held.

```c
bk_transport tp = { 120.0, 0.0, 1, 4, 4, NULL };   /* tempo, beat, playing, 4/4 */
bk_event ev[] = {
    { 37, BK_EVENT_NOTE_ON, lead, 0, 440.0f, 0.8f },
    { 90, BK_EVENT_PARAM, 0, cutoff_param, 1200.0f, 0.0f },
};
bk_unit_process_events(mix_class, mix, NULL, out, 128, ev, 2, &tp);
bk_transport_advance(&tp, 128, sample_rate);
```

The transport reaches every tempo-aware unit, however deep: LFOs,
sequencers, sample & hold, gates and the ducker take the host's tempo,
and lock to its beat while it plays; when it stops they run on at the
last tempo. Synced delays take the tempo.

### Sequencing and composing

`bk_sequence` holds notes and parameter automation on a beat timeline:
notes with start, length, key, velocity and an event target, and
automation lanes of breakpoints (stepped, linear or smooth) for any
param. `bk_sequence_player` plays one against the transport, returning
each block's events sample-accurately, ready for
`bk_unit_process_events`. It releases what it starts (at note ends,
when the transport stops or jumps), and takes over a new sequence from
any thread, at once or exactly at the loop point.

`compose.h` builds and reshapes sequences for generative music in code:
euclidean and step rhythms, arpeggios, diatonic progressions with voice
leading, random walks through a scale, transposing by semitones or
scale steps, quantize, swing, humanize, thinning, and automation waves.
Everything random is seeded and repeatable.

```c
bk_sequence *seq = bk_sequence_new(16.0);                 /* four bars */
bk_seq_place pad = { 0.0, 16.0, 4.0, 0.98, 0.7f, pad_strip };
bk_seq_progression(seq, 2, BK_SCALE_DORIAN, (int[]){ 0, 3, 6, 0 }, 4, 4, 3,
                   BK_VOICING_CLOSE, 1, &pad);           /* voice-led */
bk_seq_place hat = { 0.0, 16.0, 0.25, 0.5, 0.8f, hat_strip };
bk_seq_euclid(seq, 16, 9, 2, &hat, 60.0f);
bk_sequence_player_queue(player, seq, BK_SEQ_SWITCH_AT_LOOP);
```

For music with a shape that comes back, `markov.h` and `motif.h` add
the larger structures:

- **Markov chains** (`bk_markov`): weighted choices from state to state,
  set by hand, learned from examples, or from the usual root
  progressions of tonal harmony (`bk_markov_harmony`). A walk can be told
  where to end, so a phrase lands on V (a half cadence) and the piece
  on I, by the weights all the way.
- **Motifs** (`bk_motif`): a few notes in scale degrees, generated
  (mostly stepwise, recovering from leaps) or written, then developed:
  transposed, inverted, reversed, stretched, cut to a fragment, mutated
  a little, given a new ending. Written into a sequence in any key, a
  motif can fit itself to the chords there: notes on the beat move to a
  chord tone in the direction the line was going.
- **Forms** (`bk_seq_form`): `"AABA"`, `"AA'BA"` and so on arrange
  motifs into sections; a primed letter is a variation that returns the
  same each time, a letter without a motif is a contrast derived from
  A, and the last section closes on the tonic.

```c
bk_markov chain;
bk_markov_harmony(&chain);
int bars[4];
bk_markov_walk(&chain, 0, 4, 4, bars, seed);             /* I ... V */
bk_seq_progression(seq, key, BK_SCALE_MAJOR, bars, 4, 3, 3, BK_VOICING_CLOSE, 1, &chords);
bk_motif a;
bk_motif_generate(&a, 16.0, 0.5, 20, -1, 6, 0.3f, seed);
bk_form_place form = { { key, BK_SCALE_MAJOR, 5, 0.0, lead, 0.85f, 0.9f, 1 }, 16.0, 0.35f, 1 };
bk_seq_form(seq, "AA'BA", &a, 1, &form, seed);           /* fitted to the chords */
```

`examples/generative.c` recomposes a loop on every pass;
`examples/song.c` composes a short AA'BA tune (chords that know where
they are going, a melody developed from a one-bar idea);
`examples/mixdown.c` plays a written song with mix automation.

### The engine: games and other hosts

`bk_engine` runs a sound world on the audio thread: one root unit
(usually a mixer), the transport, and sequence players for the music.
The audio callback calls `bk_engine_process`; the game talks to it from
any thread through a lock-free command queue: notes, params, tempo,
play/stop, and sequences. Commands can be quantized, landing exactly on
the next sixteenth, beat or bar, so game events meet the music on the
beat. Several players can switch sections together on a bar, and a
player can fire a stinger once. `bk_engine_time` tells the game where
the music is (beat, bar, tempo) from any thread.

```c
bk_engine *e = bk_engine_new(mix_class, 48000.0f);
int music = bk_engine_add_player(e), stinger = bk_engine_add_player(e);
bk_engine_queue(e, music, explore, BK_NOW);
bk_engine_play(e, 1);
/* audio callback */  bk_engine_process(e, NULL, out, frames);
/* game thread */     bk_engine_queue(e, music, combat, BK_NEXT_BAR);
                      bk_engine_play_once(e, stinger, alarm, BK_NEXT_BEAT);
                      bk_engine_collect(e);   /* frees finished sequences */
```

**Macros** turn one game value into many musical moves. A macro is a
control from 0 to 1 that the game sets (at once, gliding over seconds,
or from the next beat or bar); each of its mappings moves a param, or a
player's note density, across a window of the macro's range. One
"tension" macro can fade the bass in first, then the kick, then the
hats (equal-power fades, so mirrored layers crossfade evenly), fill the
drums in from their downbeats out, open a filter and dry the reverb:

```c
int tension = bk_engine_add_macro(e, 0.1f);
bk_macro_map kick = { BK_MACRO_PARAM, 0, bk_mixer_param_index(mix, kick_strip, BK_MIXER_LEVEL),
                      0.3f, 0.6f, -80.0f, -13.0f, BK_MACRO_FADE };
bk_macro_map hats = { BK_MACRO_DENSITY, music, hat_strip, 0.4f, 1.0f, 0.5f, 1.0f, BK_MACRO_LINEAR };
bk_engine_macro_map(e, tension, &kick);
bk_engine_macro_map(e, tension, &hats);
...
bk_engine_macro(e, tension, 1.0f, 2.4, BK_NEXT_BAR);   /* the fight starts: build over a bar */
```

Note density (`bk_sequence_player_set_density`) thins a part without
rewriting it: off-beat notes go first, downbeats last, always the same
ones, so a rising density only adds notes.

The engine also knows the harmony: `bk_seq_progression` writes a
harmony marker (key, scale, chord) for each chord, the engine follows
the markers of the music player's sequence (or a harmony the game sets
with `bk_engine_harmony`), hands it to every unit through the
transport, and reports it in `bk_engine_time`, so anything can play in
key with whatever the music is doing.

### Sound effects

`bk_sfx` builds a sound effects unit from a list of effects, each any
note-driven voice: a synthesized recipe, a patch of your own, or a
sampler. It is one mixer source strip (so effects get a fader, sends,
and can key a sidechain), and the game fires effects with
`bk_engine_sfx`, which can be quantized like any command:

- **Placement (2D)**: an effect happens at x, y relative to the
  listener; it is panned by direction, falls in level with distance
  past a reference distance, gets darker as air absorbs the highs, and
  is not played past a max distance. UI sounds are marked not spatial.
- **Voices**: each effect has a number of instances (a new trigger
  takes over its own oldest), and the unit a voice budget: past it, a
  trigger takes the place of the oldest voice of the lowest priority at
  or below its own, or is skipped. Voices taken over fade out in 3 ms.
- **Cooldown and variation**: triggers too close together are merged,
  and each one is varied a little in pitch and level, so repeats don't
  sound mechanical.
- **Musical effects** are tuned to the chord the music is playing (or
  its scale), so a pickup or a menu blip always fits.

```c
bk_sfx_builder *b = bk_sfx_builder_new("sfx", "Sound Effects", 24);
const bk_unit_class *coin_voice = bk_sfx_recipe_build(BK_SFX_COIN);
bk_sfx_def coin = bk_sfx_recipe_def(BK_SFX_COIN, coin_voice);   /* musical */
int c = bk_sfx_add(b, "coin", &coin);
const bk_unit_class *sfx = bk_sfx_build(b);
int strip = bk_mixer_add_source(mixer, "sfx", sfx, BK_MIXER_MASTER);
...
bk_engine_sfx(e, strip, c, 0.0f, 0.0f, 0.0f, 0.9f, BK_NEXT_SIXTEENTH);
bk_engine_sfx(e, strip, laser, enemy_x, enemy_y, 0.0f, 0.8f, BK_NOW);
```

`bekkr/sfx_recipes.h` has synthesized effects that need no samples:
coin, laser, jump, blip, footstep, hit and explosion. `examples/game.c`
plays a simulated minute of a game: generative music that switches
between an exploring and a combat loop on the bar, with a tension macro
bringing its layers in and out as danger builds and fades, footsteps, tuned
coins on the beat, enemy fire placed around the player, and impacts on
a strip of their own that the music ducks under.

### Saving and loading

A library file is JSON that describes a whole sound world: patches,
instruments, mixers, sound effects, sequences and engine setups, as
named items that refer to each other by name (`bekkr/library.h`;
[docs/format.md](docs/format.md) describes the format). Params and
ports are named by their ids and values are in real units, so files
are readable, diff well, and survive units gaining params. A game loads
the file and asks for what it needs:

```c
bk_library *lib = bk_library_load(text, len, NULL, &err);
bk_engine *e = bk_library_engine(lib, "game", 48000.0f);
int tension = bk_library_macro(lib, "game", "tension");
bk_engine_macro(e, tension, 1.0f, 12.0, BK_NEXT_BAR);
```

Tools edit the same document through `bekkr/json.h`, a small JSON
model that keeps key order, accepts comments and trailing commas when
reading, and writes numbers exactly. They then rebuild and save. Keys
bekkr doesn't know are kept, and `"ui"` blocks hold a tool's own data.
Errors point into the document (`items.acid.wires.2: node 'osc' (osc)
has no output 'outt'`). A resolver callback supplies samples and the
host's own units.

A synth item describes an instrument the way a synth panel does:
- two oscillators of eight kinds, a sub and noise;
- two multi-mode filters, in series or parallel;
- amp and modulation envelopes, and two LFOs;
- an 8-slot modulation matrix and four macros;
- unison voicing and an effects chain.

It builds into an ordinary instrument whose params are its knobs
(`filter2.cutoff`, `macro1`), so turning one is instant and a game can
automate it.

A score item describes how to compose rather than what to play:
- a progression from a Markov chain;
- a bass on the chords' roots;
- a theme in an AA'BA form;
- euclidean drums with swing.

Each pass is composed anew from its seed and the pass number. A game
calls `bk_library_update` once a frame to keep the next pass queued, so
the music never quite repeats. Parts marked `"vary": false` stay put,
which keeps the theme recognizable. `examples/library.c` plays
`examples/world.json` the way a game would.

### Metering

Meters run on the audio thread and publish a snapshot every 2 ms that
any thread can read without blocking it (`bekkr/meter.h`). Readings are
in dB, ready to draw, with silence at a fixed floor of -120 dB, and the
ballistics (needle fall, peak hold, RMS window, clip level) are params.

- **Level** (`bk_level_reading`): peak needle, peak hold, RMS, the
  highest peak since reset and a clip count, per side; plus stereo
  correlation and balance (`bk_stereo_reading`). Every mixer strip
  meters itself post- and pre-fader (`bk_mixer_meter_level`,
  `bk_mixer_meter_stereo`); `level_meter` meters anything in a patch and
  gives its level as control signals too.
- **Loudness** (`bk_loudness_reading`): momentary, short-term and
  integrated LUFS, loudness range and 4x-oversampled true peak, per
  BS.1770-4 / EBU R 128, from `loudness_meter`.
- **Gain reduction** (`bk_dynamics_reading`): current and deepest since
  reset, from the compressors, glue, multiband, dynamic EQ, ducker and
  limiter.

Any unit's meters can be found through the class's `meter` hook, and a
mixer's inserts through `bk_mixer_insert_unit`, so a host can meter a
whole mix without knowing what is in it. `examples/mixdown.c` prints a
full set of readings at the end.

`bekkr/harmony.h` builds the chords: scales, chord qualities, diatonic
chords, voicings and inversions, and voice leading.
`bekkr/chord_instruments.h` puts it together: ready-made pad, bell and
noise-chord instruments and a chord follower that walks them through a
progression (see `examples/chord_pad.c`).

Units that take notes follow one rule: `note_off(f)` releases only the
note started with `f`. So retriggering is note_off(old) then
note_on(new), and legato is note_on(new) then note_off(old).

## Units

100 units. Each links to its entry in the generated parameter reference,
[docs/units.md](docs/units.md).

| Category | Units |
|---|---|
| oscillator | [`additive`](docs/units.md#additive), [`fm_osc`](docs/units.md#fm_osc), [`formant_osc`](docs/units.md#formant_osc), [`morph_osc`](docs/units.md#morph_osc), [`noise`](docs/units.md#noise), [`osc`](docs/units.md#osc), [`phase_distortion`](docs/units.md#phase_distortion), [`pulse_osc`](docs/units.md#pulse_osc), [`sampler`](docs/units.md#sampler), [`saw_stack`](docs/units.md#saw_stack), [`sub_osc`](docs/units.md#sub_osc)
| voice | [`blown_pipe`](docs/units.md#blown_pipe), [`bowed_string`](docs/units.md#bowed_string), [`fm_voice`](docs/units.md#fm_voice), [`plucked_string`](docs/units.md#plucked_string)
| drum | [`clap`](docs/units.md#clap), [`hat`](docs/units.md#hat), [`kick`](docs/units.md#kick), [`rim`](docs/units.md#rim), [`snare`](docs/units.md#snare)
| filter | [`comb_resonator`](docs/units.md#comb_resonator), [`dj_filter`](docs/units.md#dj_filter), [`filter_bank`](docs/units.md#filter_bank), [`formant_filter`](docs/units.md#formant_filter), [`ladder`](docs/units.md#ladder), [`lowpass_gate`](docs/units.md#lowpass_gate), [`resonator`](docs/units.md#resonator), [`svf`](docs/units.md#svf), [`vocoder`](docs/units.md#vocoder)
| eq | [`parametric_eq`](docs/units.md#parametric_eq), [`parametric_eq_stereo`](docs/units.md#parametric_eq_stereo), [`tilt_eq`](docs/units.md#tilt_eq)
| dynamics | [`compressor`](docs/units.md#compressor), [`ducker`](docs/units.md#ducker), [`dynamic_eq`](docs/units.md#dynamic_eq), [`glue_compressor`](docs/units.md#glue_compressor), [`maximizer`](docs/units.md#maximizer), [`multiband_compressor`](docs/units.md#multiband_compressor), [`step_gate`](docs/units.md#step_gate), [`transient_shaper`](docs/units.md#transient_shaper), [`vca`](docs/units.md#vca)
| distortion | [`air_exciter`](docs/units.md#air_exciter), [`bitcrusher`](docs/units.md#bitcrusher), [`bus_color`](docs/units.md#bus_color), [`bus_drive`](docs/units.md#bus_drive), [`distort`](docs/units.md#distort), [`saturate`](docs/units.md#saturate), [`tape`](docs/units.md#tape), [`wavefolder`](docs/units.md#wavefolder)
| modulation | [`chorus`](docs/units.md#chorus), [`flanger`](docs/units.md#flanger), [`phaser`](docs/units.md#phaser), [`ring_modulator`](docs/units.md#ring_modulator), [`rotary`](docs/units.md#rotary), [`wobble_dust`](docs/units.md#wobble_dust)
| pitch | [`pitch_shift`](docs/units.md#pitch_shift)
| delay | [`delay`](docs/units.md#delay), [`multitap_delay`](docs/units.md#multitap_delay), [`reverse`](docs/units.md#reverse), [`swell_echo`](docs/units.md#swell_echo), [`tape_echo`](docs/units.md#tape_echo)
| reverb | [`cloud`](docs/units.md#cloud), [`hall`](docs/units.md#hall), [`plate`](docs/units.md#plate), [`room`](docs/units.md#room), [`rumble`](docs/units.md#rumble), [`spring`](docs/units.md#spring)
| granular | [`granular_blur`](docs/units.md#granular_blur), [`granular`](docs/units.md#granular), [`granular_freeze`](docs/units.md#granular_freeze), [`granular_scrub`](docs/units.md#granular_scrub)
| looper | [`stutter`](docs/units.md#stutter), [`tape_loop`](docs/units.md#tape_loop)
| stereo | [`multiband_imager`](docs/units.md#multiband_imager), [`pan`](docs/units.md#pan), [`spectral_drift`](docs/units.md#spectral_drift), [`stereo_spread`](docs/units.md#stereo_spread), [`stereo_width`](docs/units.md#stereo_width)
| control | [`combine`](docs/units.md#combine), [`env_ad`](docs/units.md#env_ad), [`env_adsr`](docs/units.md#env_adsr), [`env_ahd`](docs/units.md#env_ahd), [`env_follower`](docs/units.md#env_follower), [`gusts`](docs/units.md#gusts), [`lfo`](docs/units.md#lfo), [`lorenz`](docs/units.md#lorenz), [`mod_delay`](docs/units.md#mod_delay), [`mod_invert`](docs/units.md#mod_invert), [`noise_walk`](docs/units.md#noise_walk), [`pitch_sequencer`](docs/units.md#pitch_sequencer), [`random_lfo`](docs/units.md#random_lfo), [`sample_hold`](docs/units.md#sample_hold), [`slew`](docs/units.md#slew), [`step_sequencer`](docs/units.md#step_sequencer), [`tides`](docs/units.md#tides)
| utility | [`channel`](docs/units.md#channel), [`gain`](docs/units.md#gain), [`level_meter`](docs/units.md#level_meter), [`loudness_meter`](docs/units.md#loudness_meter), [`trim`](docs/units.md#trim)

## Building

Using CMake:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build          # or ./build/bekkr_tests
./build/bekkr_docgen > docs/units.md
```

Or add `src/*.c` to your own build with `include/` on the include path.
There is nothing to configure.

## References

The designs draw on published work. Each unit lists its own references
in `docs/units.md` and its header.

- R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients". (EQs, dynamic_eq, bus_color, air_exciter, multiband_imager)
- J. Chowning, "The synthesis of complex audio spectra by means of frequency modulation", *J. Audio Eng. Soc.* 21(7), 1973. (`fm_voice`)
- J. Dattorro, "Effect Design, Part 1: Reverberator and Other Filters", *J. Audio Eng. Soc.* 45(9), 1997. (`plate`)
- H. Dudley, "Remaking speech", *J. Acoust. Soc. Am.* 11(2), 1939. (`vocoder`)
- D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range Compressor Design—A Tutorial and Analysis", *J. Audio Eng. Soc.* 60(6), 2012. (compressors, `dynamic_eq`)
- A. Huovilainen, "Non-linear digital implementation of the Moog ladder filter", *Proc. DAFx-04*, 2004. (`ladder`)
- ITU-R Recommendation BS.1770-4, "Algorithms to measure audio programme loudness and true-peak audio level", 2015. (`maximizer` loudness meter)
- P. R. Cook, *Real Sound Synthesis for Interactive Applications*, A K Peters, 2002. (`blown_pipe`)
- N. H. Fletcher and T. D. Rossing, *The Physics of Musical Instruments*, 2nd ed., Springer, 1998. (`blown_pipe`)
- D. A. Jaffe and J. O. Smith, "Extensions of the Karplus-Strong plucked-string algorithm", *Computer Music Journal* 7(2), 1983. (string and pipe models)
- J.-M. Jot and A. Chaigne, "Digital delay networks for designing artificial reverberators", 90th AES Convention, 1991. (`hall`, `room`)
- K. Karplus and A. Strong, "Digital synthesis of plucked-string and drum timbres", *Computer Music Journal* 7(2), 1983. (`plucked_string`, `comb_resonator`)
- P. Kellet, pink noise filter ("economy" version), music-dsp source code archive. (`noise`)
- O. Niemitalo, "Polynomial interpolators for high-quality resampling of oversampled audio", 2001. (`sampler`)
- EBU Tech 3341, "Loudness Metering: 'EBU Mode' metering to supplement EBU R 128 loudness normalization", and EBU Tech 3342, "Loudness Range", 2016. (`loudness_meter`)
- G. Toussaint, "The Euclidean Algorithm Generates Traditional Musical Rhythms", Proc. BRIDGES, 2005. (`bk_euclid`)
- D. Vyukov, "Bounded MPMC queue", 1024cores.net, 2010. (`bk_engine` command queue)
- W. Piston, *Harmony*, 1941: the table of usual root progressions. (`bk_markov_harmony`)
- E. N. Lorenz, "Deterministic nonperiodic flow", *J. Atmos. Sci.* 20(2), 1963. (`lorenz`)
- S. H. Linkwitz, "Active Crossover Networks for Noncoincident Drivers", *J. Audio Eng. Soc.* 24(1), 1976. (multiband units)
- R. Orban, "A rational technique for synthesizing pseudo-stereo from monophonic sources", *J. Audio Eng. Soc.* 18, 1970. (`stereo_spread`)
- G. Marsaglia, "Xorshift RNGs", *J. Statistical Software* 8(14), 2003. (random generator)
- M. E. McIntyre, R. T. Schumacher and J. Woodhouse, "On the oscillations of musical instruments", *J. Acoust. Soc. Am.* 74(5), 1983. (`bowed_string`)
- M. R. Schroeder, "Natural Sounding Artificial Reverberation", *J. Audio Eng. Soc.* 10(3), 1962. (diffusers, comb reverbs)
- M. R. Schroeder, "An artificial stereophonic effect obtained from a single audio signal", *J. Audio Eng. Soc.* 6, 1958. (`stereo_spread`)
- K. Perlin, "Improving noise", *ACM Trans. Graphics* 21(3) (Proc. SIGGRAPH 2002), 2002. (`noise_walk`)
- A. Simper, "Solving the continuous SVF equations using trapezoidal integration and equivalent currents", technical paper. (drum filters, `air_exciter`)
- J. O. Smith, "Efficient simulation of the reed-bore and bow-string mechanisms", *Proc. ICMC*, 1986. (`bowed_string`)
- J. O. Smith, "Physical modeling using digital waveguides", *Computer Music Journal* 16(4), 1992. (`bowed_string`, `blown_pipe`)
- V. Välimäki and A. Huovilainen, "Antialiasing oscillators in subtractive synthesis", *IEEE Signal Processing Magazine* 24(2), 2007. (polyBLEP oscillators)
- V. Zavalishin, *The Art of VA Filter Design*, 2012. (state-variable filters)

## License

MIT. See [LICENSE](LICENSE).

## Patch designer

`tools/patch_designer` edits the synth items of a library file with a
synth-style panel: oscillators, filters, envelopes, LFOs, a modulation
matrix (drag a source onto a knob), macros and effects, played from the
computer keyboard, the piano strip or a sample loop. It uses raylib,
which CMake fetches when tools are on:

    cmake -S . -B build-tools -DBEKKR_BUILD_TOOLS=ON
    cmake --build build-tools --target patch_designer
    ./build-tools/patch_designer my_sounds.json

Without a file it opens `tools/patch_designer/presets.json`.
