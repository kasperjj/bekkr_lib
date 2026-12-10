# The library format

A bekkr library is a JSON file that describes a sound world as data:
synth patches, instruments, mixers, sound effects, sequences, scores
(music composed afresh every time it comes round) and engine setups. A game loads one and builds what it needs. Tools edit the same
document and save it back. `bekkr/library.h` is the API and
`bekkr/json.h` the document model.

```json
{
  "bekkr": 1,
  "items": {
    "pluck":  { "kind": "patch", "nodes": { ... }, "wires": [ ... ] },
    "lead":   { "kind": "poly", "voice": "pluck", "voices": 6 },
    "main":   { "kind": "mixer", "strips": { "lead": { "source": "lead" } } },
    "verse":  { "kind": "sequence", "mixer": "main", "notes": [[0, 1, 72, 0.8, "lead"]] },
    "game":   { "kind": "engine", "root": "main", "players": { "music": { "sequence": "verse" } } }
  }
}
```

## Ground rules

- **Reading is forgiving.** Comments (`//` to the end of the line and
  `/* ... */`) and a trailing comma after the last element are accepted,
  so files are pleasant to write by hand.
- **Writing is plain JSON.** It is indented, keeps keys in their
  original order, and writes numbers in the shortest form that reads back
  exactly, so saving a file you just loaded gives the same text. Comments
  are not kept.
- **Version.** `"bekkr"` is the format version. A file from a newer
  version is refused rather than misread.
- **Everything is named.**
  - Items refer to items by name.
  - Params and ports are referred to by their ids (as in
    [units.md](units.md)).
  - Strips and patch nodes are referred to by name.

  Indices never appear, so reordering a list or adding a param to a unit
  doesn't break files.
- **Names:**
  - Item, node and strip names use letters, digits, `_` and `-`.
  - A unit is found by trying, in order: an item of the library, a
    built-in unit id (`osc`, `ladder`, `delay`, ...), then the host's
    resolver.
- **Values are in the params' own units:** Hz, seconds, dB and so on.
  - Enum params take their choice name (`"waveform": "saw"`); case, `_`
    and `-` don't matter.
  - Bool params take `true` / `false`.
  - Values outside a param's range are clamped, with a warning.
- **Missing fields take their defaults**, so a minimal file is short.
- **Unknown keys are kept but warned about.** Typos show up, and newer
  files still load. Building never changes the document.
- **`"ui"`** is the place for a tool's own data (node positions, colors,
  notes), on any item or inside one. bekkr never reads it, never warns
  about it, and saves it untouched.
- **Errors give a path into the document:**
  `items.acid.wires.2: node 'osc' (saw_stack) has no output 'outt'`.

Every item takes `"kind"`, an optional display `"name"` and `"ui"`.

## unit

A built-in or host unit with its own defaults.

```json
"slapback": { "kind": "unit", "unit": "delay", "params": { "time": 0.09, "feedback": 0.1 } }
```

The item is a class of its own (its id is the item name). Its `params`
are both the defaults it reports and the values set on every new
instance.

## preset

The ready-made instruments: `pad`, `bell`, `noise_chord`, their single
voices `pad_voice`, `bell_voice` and `noise_chord_voice`, and the sound
effect voices `sfx_coin`, `sfx_laser`, `sfx_jump`, `sfx_blip`,
`sfx_footstep`, `sfx_hit` and `sfx_explosion`. It takes `params` like a
unit item.

```json
"chords": { "kind": "preset", "preset": "pad", "params": { "attack": 0.4 } }
```

## sampler

```json
"kick": { "kind": "sampler", "sample": "drums/kick.wav", "params": { "tune": -12 } }
```

`sample` is handed to the resolver's `sample` callback. The host decides
what it means (a path, an asset id) and owns the audio.

## patch

A modular voice or effect (bekkr/patch.h).

```json
"acid": {
  "kind": "patch", "name": "Acid Bass", "category": "voice",
  "description": "A saw through a squelchy ladder.",
  "nodes": {
    "osc":    { "unit": "osc", "params": { "waveform": "saw", "glide": 0.03 } },
    "filter": { "unit": "ladder", "params": { "cutoff": 300, "resonance": 0.7 } },
    "env":    { "unit": "env_adsr", "params": { "attack": 0.002, "decay": 0.25, "sustain": 0 } },
    "amp":    "vca"
  },
  "outputs": ["out"],
  "wires": [["osc.out", "filter.in"], ["filter.out", "amp.in"], ["amp.out", "patch.out"]],
  "mods": [["env.env", "amp.gain", 1], ["env.env", "filter.cutoff", 0.5]],
  "params": [
    { "id": "cutoff", "name": "Cutoff", "param": "filter.cutoff" },
    { "id": "squelch", "param": "filter.resonance", "also": [["filter.drive", 0, 12]] }
  ]
}
```

- **`nodes`:** name → unit. Use the unit's name alone, or an object with:
  - `unit` (required);
  - `params`;
  - `notes`: `false` keeps notes away from the node. Notes reach every
    node by default.
  - `zone`: the notes it answers, with these fields:
    - `key_lo`, `key_hi`, `vel_lo`, `vel_hi`;
    - `key_fade`, `vel_fade`;
    - `transpose`, `detune`, `delay`.
- **`inputs`, `outputs`:** the patch's own ports. Write a port as an id,
  or as an object with:
  - `id`, `name`;
  - `kind`: `audio`, `control` or `key`;
  - `min`, `max`, `unit`, `description`.
- **`wires`:** `["node.port", "node.port"]`, source first. The node name
  `patch` stands for the patch's own ports: `patch.in` as a source and
  `patch.out` as a destination. A port can also be given by its number.
- **`mods`:** `["node.port", "node.param", depth]` modulates a param from
  a control output.
- **`params`:** what the patch shows outside. Each entry has:
  - `id`, `name` and `param` (`"node.param"`);
  - `also`: extra params it moves at the same time, as
    `["node.param", from, to]`.

## poly

```json
"bass": { "kind": "poly", "voice": "acid", "voices": 1, "params": { "poly_mode": "legato" } }
```

`voice` is any unit that plays notes: a patch item, a preset voice, or
a unit. `voices` defaults to 8. Its `params` are defaults for the poly's
own params (all `poly_` ids) and for the voice's.

## mixer

A bk_mixer. Strips are keyed by name; `master` always exists.

```json
"main": { "kind": "mixer", "strips": {
  "music":  { "level": -4 },
  "bass":   { "source": "bass", "to": "music", "level": -6, "sends": { "room": -18 } },
  "chords": { "source": "chords", "to": "music", "params": { "attack": 0.4 }, "expose": ["attack"] },
  "voice":  { "input": 1, "pan": 0.1 },
  "room":   { "inserts": { "verb": { "unit": "plate", "params": { "decay": 2.5 } } } },
  "sfx":    { "source": "effects", "sends": { "room": { "level": -12, "pre": true } } },
  "master": { "inserts": { "glue": { "unit": "glue_compressor", "key": "sfx" } } }
} }
```

- **What kind of strip it is:**
  - `source` (an item or unit name) makes a source strip that plays notes
    and events.
  - `input` (a channel count, 1 or 2) makes an input strip for the
    engine's audio input.
  - With neither, the strip is a bus.
- **`to`:** the bus it feeds. Default: `master`.
- **Controls:**
  - `trim`, `level` (dB);
  - `pan` (−1 .. 1);
  - `polarity`, `mute`, `solo` (true / false).
- **`params`, `expose`:** the source unit's settings, and the source
  params the mixer offers as its own (`"<strip>.source.<param>"`).
- **`inserts`:** effects in order, by name. Each one has:
  - `unit`, `params`;
  - `expose`, which offers the param as `"<strip>.<insert>.<param>"`;
  - `key`: the strip whose sound drives the insert's sidechain;
  - `key_pre`: take the key before that strip's fader.
- **`sends`:** bus name → level in dB, or `{ "level": dB, "pre": true }`
  for a pre-fader send.

Mixer params are named as in bekkr/mixer.h:

- `"bass.level"`, `"bass.pan"`;
- `"bass.send.room"`;
- `"room.verb.decay"`;
- `"chords.source.attack"`.

Sequences and engines use these names.

## sfx

A bk_sfx set of sound effects with a shared voice budget.

```json
"effects": { "kind": "sfx", "voices": 16, "effects": {
  "coin":  { "recipe": "coin", "cooldown": 0.05 },
  "zap":   { "voice": "zap_patch", "key": 72, "pitch_spread": 0.5, "priority": 2 },
  "boom":  { "recipe": "explosion", "max_instances": 2, "spatial": true }
} }
```

Each effect needs a `recipe` (`coin`, `laser`, `jump`, `blip`,
`footstep`, `hit`, `explosion`), which also supplies its defaults, or a
`voice`. Its other fields are those of `bk_sfx_def`:

- `key`, `level`;
- `max_instances`, `cooldown`, `priority`;
- `pitch_spread`, `level_spread`;
- `length`, `tail`;
- `spatial`, `musical`.

## sequence

```json
"verse": { "kind": "sequence", "length": 16, "mixer": "main",
  "notes": [[0, 0.5, 48, 0.9, "bass"], [0, 4, 60, 0.5, "chords"]],
  "lanes": [{ "param": "bass.level", "points": [[0, -12], [8, -6, "smooth"]] }],
  "harmony": [{ "beat": 0, "key": "A", "scale": "minor", "chord": [57, 60, 64] }]
}
```

- **`length`:** in beats. Default 16.
- **`notes`:** `[start, length, key, velocity, target]`, in beats.
  - `key` is a MIDI note; fractions are allowed.
  - The target is a strip name of `mixer`, or an event target number.
    Without one, the note goes to target 0.
- **`lanes`:** automation. Each lane has:
  - `target`: a strip, default 0;
  - `param`: an id on that target (a mixer param for target 0), or an
    index;
  - `points`: `[beat, value, curve]`. The curve is `step`, `linear`
    (the default) or `smooth`, and shapes the way *to* that point.
- **`harmony`:** markers for what the music is doing harmonically. Each
  has:
  - `beat`;
  - `key`: a note name or 0..11;
  - `scale`: a name from `bk_scale_name`;
  - `chord`: MIDI notes.

## score

How to compose a sequence, rather than the sequence itself. Every pass
is composed anew from the score's seed and the pass number. Pass *n* is
always the same music, and pass *n* + 1 is a new take on it. An engine
player that names a score keeps going this way, one pass after another.

```json
"chase": { "kind": "score", "length": 32, "mixer": "main", "seed": 7, "key": "A", "scale": "minor",
  "motifs": {
    "idea":  { "generate": { "length": 4, "step": 0.5, "notes": 5, "low": -2, "high": 5 } },
    "reply": { "from": "idea", "ops": [{ "retrograde": true }, { "end_on": 4 }] }
  },
  "parts": {
    "chords": { "make": "progression", "target": "chords", "step": 8, "markov": { "start": "i", "end": "V" } },
    "bass":   { "make": "rhythm", "target": "bass", "pattern": "x..x..x.x..x.x..", "note": "root", "octave": 2 },
    "kick":   { "make": "euclid", "target": "kick", "steps": 16, "pulses": 4, "note": 36 },
    "hats":   { "make": "euclid", "target": "hats", "steps": 16, "pulses": 11, "note": 72,
                "transform": [{ "thin": 0.85 }, { "swing": [0.5, 0.3] }] },
    "theme":  { "make": "form", "target": "lead", "form": "AA'BA", "motifs": ["idea", "reply"],
                "section": 8, "vary": false },
    "fill":   { "make": "walk", "target": "lead", "start": 28, "every": 2, "offset": 1 },
    "open":   { "make": "ramp", "param": "bass.source.cutoff", "from": 300, "to": 1200 }
  }
}
```

The score's own fields:

- `length` in beats (default 16);
- `mixer`, for strip names;
- `seed` (default 1);
- `key` and `scale`: the defaults for every part (C major if not
  given);
- `motifs` and `parts`.

### Parts

Parts are composed in order. Each part works on a sequence of its own
that holds the chords written by the parts before it, so later parts
can follow them. The part's transforms run on that sequence, and then
it is merged into the result. Put the progression first.

Every part takes:

- `make`: what to make (see below);
- `target`: the strip its notes go to;
- `start`, `end`: the span in beats. `end` 0 means the score's length.
- `step`: the grid in beats. `gate`: note length in steps.
  `velocity`: 0..1. Defaults depend on `make`.
- `key`, `scale`: override the score's.
- `vary`: default true. A part with `"vary": false` is the same in every
  pass: a theme to recognize, a groove that holds. Parts that fit to
  chords still follow the chords of the pass.
- `every`, `offset`: plays only on passes where
  `pass % every == offset`. A fill every other time round is
  `"every": 2, "offset": 1`.
- `chance`: the probability (0..1) that the part plays on a given pass.
- `transform`: a list applied in order. Each entry is one of:
  - `{"transpose": semitones}`;
  - `{"transpose_scale": degrees}`;
  - `{"thin": keep}`;
  - `{"quantize": [grid, strength]}`;
  - `{"swing": [grid, amount]}`;
  - `{"humanize": [timing, velocity]}`;
  - `{"velocity": [scale, offset]}`.

### What a part can make

| `make` | fields | what it does |
|---|---|---|
| `notes` | `notes`: `[start, length, key, velocity, target]` | as written, from `start` |
| `sequence` | `sequence`: an item | a sequence, or this pass of another score |
| `euclid` | `steps`, `pulses`, `rotation`, `note`, `octave` | an even spread of hits (Toussaint) |
| `rhythm` | `pattern` (`"x..x.x.."` or `[1,0,0,1]`), `note`, `octave` | a pattern, repeated |
| `progression` | `chords` (degrees or `"I"`, `"ii"`, `"V7"`, ...) or `markov`; `size`, `octave`, `voicing`, `voice_lead` | block chords, one per `step` (default 4), with harmony markers |
| `arpeggio` | `chord` (notes), `pattern` (`up`, `down`, `up_down`, `random`, `as_given`), `octaves` | broken chords; without `chord`, the chords so far, each over its own span |
| `walk` | `octave`, `low`, `high`, `max_step`, `pattern` | a random walk through the scale |
| `motif` | `motif`, `octave`, `fit` | a motif, repeated to fill the span |
| `form` | `form` (`"AA'BA"`), `motifs` (A, B, ...), `section`, `variation`, `cadence`, `octave`, `fit` | motifs arranged into a piece (bekkr/motif.h) |
| `ramp` | `param` (and `target`), `from`, `to`, `curve` | an automation move over the span |
| `wave` | `param` (and `target`), `wave`, `period`, `lo`, `hi` | an automation wave |

For `euclid` and `rhythm`, `note` sets what each hit plays:

- a note number;
- `"root"`: the chord's root in `octave` (default 2);
- `"chord"`: the whole chord.

`markov` makes a progression from a Markov chain over the seven
degrees (bekkr/markov.h). It takes:

- `harmony`: use the common-practice root progressions (Piston). This
  is the default unless `learn` is given.
- `learn`: example progressions to learn from;
- `count`: chords (default: as many as fit);
- `start` and `end` degrees. With `end`, the walk is made to arrive
  there.

### Motifs

A motif is one of the following:

- `{"notes": [[start, length, degree, velocity], ...], "length": beats}`;
- `{"generate": {"length", "step", "notes", "low", "high", "leap", "seed"}}`;
- `{"from": "another"}`;
- the name of one of the score's `motifs`.

Any of these can take `"ops"`, applied in order:

- `{"transpose": degrees}`;
- `{"invert": true}`, `{"retrograde": true}`;
- `{"stretch": factor}`;
- `{"fragment": [from, to]}`;
- `{"mutate": amount}`;
- `{"end_on": degree}`;
- `{"append": motif}`.

Degrees count scale steps from the tonic, so 7 is an octave up. A
score's named motifs are the same in every pass unless they say
`"vary": true`. That is what keeps a theme recognizable while
everything around it changes.

## engine

```json
"game": { "kind": "engine", "root": "main", "tempo": 96, "signature": [4, 4], "play": true,
  "players": { "music": { "sequence": "verse" }, "stinger": { "loop": false } },
  "harmony": "music",
  "macros": { "tension": { "value": 0.2, "maps": [
    { "param": "drums.level", "from": 0.3, "to": 0.8, "lo": -80, "hi": 0, "shape": "fade" },
    { "param": "room.verb.decay", "lo": 1.5, "hi": 4, "shape": "exp" },
    { "density": "music", "strip": "hats", "lo": 0.25, "hi": 1 }
  ] } }
}
```

- **`root`:** the item the engine runs, usually a mixer.
- **`tempo`:** BPM, default 120. **`signature`:** `[beats, unit]`.
- **`play`:** start the transport at once.
- **`players`:** each has:
  - `sequence`: queued at once; or
  - `score`: pass 0 queued at once, and each later pass composed and
    queued as the one before takes over (see `bk_library_update`);
  - `loop`: default true;
  - `origin`: in beats.
- **`harmony`:** the player whose harmony markers set the music's key
  and chord.
- **`macros`:** a starting `value` and `maps`. A map does one of two
  things:
  - Drive a param, named by `param` (and `strip`; without it, a param of
    the root).
  - Thin a player's notes, with `density`: the player, and optionally
    the `strip` whose notes thin.

  Its other fields:
  - `from`, `to`: the part of the macro's 0..1 travel that moves it;
  - `lo`, `hi`: its values there;
  - `shape`: `linear`, `exp` or `fade`.

  See bekkr/engine.h.

## In a game

```c
bk_library_resolver res = { assets, my_units, my_samples };  /* both callbacks optional */
bk_json_error err;
bk_library *lib = bk_library_load(text, len, &res, &err);
if (!lib) log("%s:%d:%d: %s", path, err.line, err.column, err.message);

bk_engine *e = bk_library_engine(lib, "game", 48000.0f);
if (!e) log("%s", bk_library_error(lib));
int tension = bk_library_macro(lib, "game", "tension");
int fx      = bk_library_strip(lib, "main", "sfx");
int coin    = bk_library_effect(lib, "effects", "coin");
/* each game frame: */
bk_library_update(lib, e);   /* composes the next pass of each score; collects */
/* ... bk_engine_macro(e, tension, 0.8f, 4.0, BK_NEXT_BAR); ... */
/* switch the music to another score at the next bar: */
bk_library_play_score(lib, e, bk_library_player(lib, "game", "music"), "boss", BK_NEXT_BAR);
bk_engine_free(e);
bk_library_free(lib);
```

`bk_library_check` builds every item and lists what fails. Run it in an
asset build step or a debug build.

## In a tool

Edit the document with the bk_json functions. Then free the instances
you made, call `bk_library_reset`, and build again. Save with
`bk_library_save`.

```c
bk_json *cut = bk_json_path(bk_library_doc(lib), "items.acid.nodes.filter.params");
bk_json_set_number(cut, "cutoff", 800);
bk_library_reset(lib);
```
