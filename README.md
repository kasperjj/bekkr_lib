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

## Units

The full parameter reference is generated from the units' own metadata:
[docs/units.md](docs/units.md).

| Unit | Category | |
|---|---|---|
| `osc` | oscillator | Sine, triangle, anti-aliased saw and square; glide, detune, bend |
| `ladder` | filter | Nonlinear 12/24 dB ladder lowpass with drive |
| `delay` | delay | Feedback delay with darkening, saturating repeats and tape-style time glide |
| `plate` | reverb | Stereo figure-eight plate reverb |

More units are being ported from Bekkr.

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

The designs draw on published work:

- J. Dattorro, "Effect Design, Part 1: Reverberator and Other Filters",
  *J. Audio Eng. Soc.* 45(9), 1997. (`plate`)
- A. Huovilainen, "Non-linear digital implementation of the Moog ladder
  filter", *Proc. DAFx-04*, 2004. (`ladder`)
- V. Välimäki and A. Huovilainen, "Antialiasing oscillators in subtractive
  synthesis", *IEEE Signal Processing Magazine* 24(2), 2007. (`osc`)

## License

MIT. See [LICENSE](LICENSE).
