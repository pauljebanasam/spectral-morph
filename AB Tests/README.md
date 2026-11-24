# A/B test system: engine vs supervp.cross~

One test run takes two input sounds and produces a matched pair of files for every row in `ab_presets.txt` —
currently **9 rows, so 18 output files** in `outputs/`, plus `ab_report.md`:

```
preset-1_cross-engine.wav     the plugin engine (the same AudioProcessor code the AU ships)
preset-1_cross_external.wav   supervp.cross~ in Max, trimmed to the same timeline
...                           through preset-9
```

Both files in a pair sit on **one shared timeline**, so you can switch between them, or drop them on two
tracks in Logic, and hear only the difference. Each side keeps its own processing latency, so if the two ever
disagree about latency the report says so rather than hiding it.

## Folders

| Path | What goes there |
| --- | --- |
| `inputs/` | your two sounds: **`Sound1.wav`** (left / main stream) and **`Sound2.wav`** (right / sidechain stream) |
| `outputs/` | the result files plus `ab_report.md` |
| `raw/` | working files: what Max plays, the untrimmed recordings, and `ab_log.txt`. Ignore it |

`ab_presets.txt` holds the test matrix and is read by **both** sides, so they can never drift apart.
`ab_presets_8presets.txt` is the original 8-help-patch-preset matrix — copy it over `ab_presets.txt` to run
that comparison again. `reference_report.md` is a baseline from synthetic tones.

## What the current matrix tests

All 9 rows use **window 8192, FFT oversampling 3, overlap 8** — a 65536-point FFT.

**Why 3 and not the 4 you asked for:** supervp.cross~ will not accept 4 at window 8192. It clamps the value
itself and says so only in the Max console: `argument frequency oversampling too big (set to 3.000000)`. Left
at 4, the engine would run a 131072-point FFT against the external's 65536-point one and the two sides would
no longer be doing the same job. 3 is the largest the original accepts here (`spec.md` 3.2, Q19). `collect`
now cross-checks the settings the external reports against this matrix, so this cannot pass unnoticed again.

| Row | Tests |
| --- | --- |
| 1 | Amp Balance 0.5 (amplitudes 50/50, frequencies from Sound1) |
| 2 | Freq Balance 0.5 (amplitudes from Sound1, frequencies 50/50) |
| 3 | Q Factor 0.5, Q Exponent 0 |
| 4 | Q Factor 0, Q Exponent 0.5 |
| 5 | Q Factor 0, Q Exponent 0 |
| 6 | Transients On |
| 7 | Transients Off (otherwise identical to row 6) |
| 8 | Phase Sync 0 |
| 9 | Phase Sync 0.5 (otherwise identical to row 8) |

Each row is **fully specified** in `ab_presets.txt`; there is no hidden baseline. The X/Y/x/y columns differ
between rows on purpose, because several of these settings only do anything under particular conditions
(measured in Phase 2): Phase Sync does nothing unless both streams contribute frequencies with one stronger,
and transient preservation needs phase synchronisation active, which needs a clear stronger frequency track.
The comments in `ab_presets.txt` give the reasoning per row.

**Three outcomes to expect, so they don't look like faults:**

- **Rows 4 and 5 will be identical to each other** on both sides. Q Factor 0 removes the product term, so
  Q Exponent has no effect. They are a control: both sides should agree exactly.
- **Rows 8 and 9 will be identical on the engine side** and should differ on the external's. The engine
  currently uses Phase Sync only as an on/off gate for transient preservation and ignores it for phase
  locking; the external responds to it. That is a real gap, and these two rows are how you hear it.
- **Row 3 is deliberately extreme and will be loud.** With Q Exponent 0 the product term becomes a constant
  `q` added to every one of the 32769 bins, which is broadband. Drop your monitoring level before this one.

## Running a test

**0. Once:** build the engine renderer.

```
cmake -S plugin -B plugin/build && cmake --build plugin/build -j
```

**1.** Put `Sound1.wav` and `Sound2.wav` in `inputs/`. Mono or stereo, any length (mono is duplicated to
stereo, the shorter one padded). They must share a sample rate, or pass `--resample 44100`.

**2.** Render the engine side (add `--dither` if your material contains digital silence — see below):

```
python3 "AB Tests/ab_render.py" prepare
```

This writes the `*_cross-engine.wav` files, writes `raw/ab_input.wav` for Max, **prints the sample rate**, and
**warns if your material contains digital silence** (see below). Options: `--tail 1.5`, `--resample 44100`,
`--model` (render through the Python reference model instead of the C++ engine).

At these window settings expect roughly 10 seconds of rendering per row per minute of audio (49 s of material, 9 rows, took 1 min 26 s).

**3.** Set Max's audio sample rate (Options → Audio Status) to the rate step 2 printed. Also **raise Max's I/O
vector size to 512 or more**: at window 8192 / fftover 3 the engine alone costs 9–12% of one core per
channel, so about 18–24% for a stereo pair, and the external is doing the same work. A dropout in the Max
recording would show up as a glitch in the external file and spoil the comparison.

**4.** Open `ab_test.maxpat` in Max, turn audio on, click **start**. Each row plays once and is recorded. The
console shows `ab: preset N (…)` and finishes with `ab: done`.

**5.** Trim, align and compare:

```
python3 "AB Tests/ab_render.py" collect
```

Writes the `*_cross_external.wav` files and `outputs/ab_report.md`, and prints the table.

**6.** Listen, then delete `outputs/` and `raw/` contents and repeat from step 1.

### If only the engine side was wrong

When a setting in `ab_presets.txt` turns out to be one the external refuses, the Max recordings are still
good — the external ran at *its* value, which is the one you want on both sides. Correct the column, then:

```
python3 "AB Tests/ab_render.py" prepare --engine-only
python3 "AB Tests/ab_render.py" collect
```

`--engine-only` re-renders just the `*_cross-engine.wav` files, reusing `raw/main.wav` and `raw/sidechain.wav`
and leaving the recordings in `raw/` untouched, so you do not have to sit through the Max pass again. Because
it reads the input back from `raw/` rather than from `inputs/`, whatever the original `prepare` baked in
(padding, tail, `--dither`) is reproduced exactly and both sides stay on bit-identical input. `--tail`,
`--resample` and `--dither` are ignored with it, and it says so if you pass them.

## Digital silence in your material

**This matters, and it is half of why the first run was unreadable.** The engine mishandles exact digital
silence in the **main** input: a silent run long enough that one whole analysis window fits inside it
corrupts the phase for everything after it, permanently, and it never recovers. The external does not do
this. On such material even the identity preset goes from a perfect null to no null at all.

Measured threshold (window 1024, identity preset, 2026-11-19):

| Longest zero run in Sound1 | Identity null |
| --- | --- |
| none, 100, 500, 1024 samples | −257 to −260 dB (exact) |
| 2048 samples or more | 0.2 dB (destroyed) |

So the rule of thumb is: **a zero run of about the window size or longer breaks it.** For the current matrix
that is 8192 samples, roughly 0.19 s at 44.1 kHz. Leading and trailing silence count, and so does any gap in
the middle. A silent *sidechain* does not cause this — it was verified to make no difference either way.

`prepare` warns when it finds silence runs of 256 samples or more and tells you whether the longest is big
enough to matter at your window size.

**The fix is `--dither`**, which does in software exactly what `svpcross-device_noise_fix.maxpat` does in your
device — one shared noise sequence at −120 dBFS summed into both streams:

```
python3 "AB Tests/ab_render.py" prepare --dither          # 1e-6, i.e. -120 dBFS
python3 "AB Tests/ab_render.py" prepare --dither 1e-7     # or pick your own level
```

Both sides receive the identical dithered input, so the comparison stays fair. This is the recommended way to
run the test on real material: it preserves your audio (unlike trimming) and it puts both implementations into
the regime where they agree closely.

Why it works, and why you need it on the external too: the trigger is strictly *exactly-zero* samples. The
engine's identity on material with an 11025-sample gap goes from 0.7 dB (broken) to −258 dB (exact) with your
1e-6 floor, and even 1e-8 is enough. The project's own measurements show the same for the original: the same
click stimulus scores −0.2 dB engine-vs-external over exact silence and −83.1 dB over a −80 dB floor. Tracked
in `spec.md` section 4.9.

(The first run's other problem was simpler and unrelated: `Sound2.wav` had been exported with no audio, which
is why the four presets that take their amplitudes from Sound2 came out silent on both sides.)

## Reading the report

| Column | Means |
| --- | --- |
| `What it tests` | the description from `ab_presets.txt` |
| `Offset` | Samples between the two sides. **0 is correct.** Larger than ±8 is flagged `(!)` and means a genuine latency difference |
| `Residual` | Engine vs external, offset removed and level fitted — about timbre, not timing. Lower is better. A null-test number, not a perceptual one. **Near 0 dB means "no relationship at all", not "a small error"** — read `Spectral` instead when you see that |
| `Spectral` | Median multi-resolution log-magnitude error (`harness/candidates.py`, 60 dB range). 0 = identical spectra, under 1 dB is a close match, 5 dB+ means the two put energy in genuinely different places. This is the column that still works when the waveforms decorrelate |
| `Gain` | Level difference between the two sides, from the same fit as `Residual`, so it is only meaningful when `Residual` is low |
| `Ext RMS` / `Eng RMS` | Each side's own level. Unlike `Gain` these are always meaningful — compare them directly when `Residual` is near 0 |
| `Ext latency` | What supervp.cross~ itself reported for that pass. At these settings it reports **10304**, and **13248** with transients on |
| `Ext settings` | Whether the external confirmed the window, FFT oversampling and overlap in `ab_presets.txt`. `ok` means both sides really ran the same configuration. Anything else invalidates the run: the external clamps a setting it will not accept and mentions it only in the Max console, and since latency does not change with FFT oversampling, such a mismatch is otherwise invisible |

### What the first real run gave (2026-11-19, 49 s of real material)

Use this as the scale to judge your own runs against. The result splits in two along exactly the line the
earlier development phases predicted:

| Rows | What they are | Residual | Spectral | Reading |
| --- | --- | --- | --- | --- |
| 1, 7 | one frequency source, amplitudes mixed | **−79.6 dB**, offset 0 | **0.00 dB** | the engine reproduces the original |
| 6 | the same with transients on | −12.3 dB after a +960 shift | 0.58 dB | close, but the delay differs |
| 2, 3, 4, 5 | both streams supply frequencies | ~0 dB, decorrelated | **5.3–5.7 dB** | genuinely different (`spec.md` Q12) |
| 8, 9 | phase sync, frequencies 0.8 / 0.2 | ~0 dB, decorrelated | **7.4 dB** | the largest gap |

Three things worth knowing before you listen:

- **Rows 1 and 7 are the good news.** At a window never previously tested, on real material rather than
  synthetic stimuli, the two agree to −79.6 dB with identical magnitude spectra. The whole single-frequency-source
  path is right.
- **Row 6's `+960` offset is real, not an artefact.** At window 8192 with transients on the original's delay is
  about 960 samples (21.8 ms) longer than the plugin's; the rule measured at windows up to 4096 does not
  extrapolate to 8192 (`spec.md` 3.4, Q20). The plugin stays self-consistent with its host, so this is a
  fidelity gap rather than a compensation bug.
- **Rows 8 and 9 show the Phase Sync gap is a level effect.** The engine is bit-identical between them; the
  original's level moves 10 dB (−35.7 dB RMS at phasesync 0, −25.6 dB at 0.5) while the engine sits at −24.1 dB
  in both. At phasesync 0 the original is 11.6 dB quieter.

Trust your ears for the verdict. Use the table to catch something mechanically wrong: `Ext settings` not `ok`,
an unexpected `Ext latency`, or one row far worse than its neighbours.

## Changing the test conditions

`ab_presets.txt` is the single source of truth for both sides. Edit it and both sides follow. Add or remove
rows freely; the `preset` column only names the output files, and anything after `#` on a row becomes its
description in the report. If you want to probe Phase Sync where the engine *does* respond to it, add a row
with `transients` set to 1 and `phasesync` set to 0.

## If something goes wrong

| Symptom | Fix |
| --- | --- |
| Max console: `ab: cannot read …ab_presets.txt` | The patch must stay in this folder, saved, next to `ab_presets.txt` and `ab_runner.js` |
| Nothing is recorded, or `raw/` stays empty | Check the path the patch posts at startup (`ab: folder is …`). The space in `AB Tests` is the likely culprit: rename the folder to `AB_Tests` and everything still works |
| `collect` says a recording is missing | The Max run didn't finish — look for `ab: done`, then re-run it |
| `collect` says the rate doesn't match | Max's audio rate wasn't what step 2 printed. Set it and record again |
| `collect` warns "weak alignment match" | `Sound1.wav` is probably silent at the start. Trim it |
| Glitches or dropouts in the external files | Raise Max's I/O vector size; these window settings are heavy |
| An error about `samptype` in Max | Delete the `outlet(2, "samptype", "float32");` line in `ab_runner.js` |
| Max console: `argument frequency oversampling too big (set to N)` | The external refuses that FFT oversampling at this window and clamped it. Set the `fftover` column in `ab_presets.txt` to the value it reported, then `prepare --engine-only` and `collect` — the recordings stay valid |
| `collect` prints `PARITY BROKEN` | Same thing in general: the external did not run at a setting in `ab_presets.txt`. It names the setting and the value it used; copy that into the matrix and re-render with `--engine-only` |
| `Residual` is ~0 dB on a row | Not necessarily a fault. It means the two waveforms are unrelated, which is expected wherever both streams supply frequencies. Read the `Spectral` column, and compare `Ext RMS` with `Eng RMS` rather than `Gain` |
| `offline_render not found` | Run step 0 |
