# Spectral Morph

A spectral cross-synthesis Audio Unit for macOS. Two audio streams go in, one comes out: the output takes its
amplitudes from one stream, its frequencies from the other, or any blend of the two, with optional transient
preservation and phase synchronisation.

**Version 1.1.0** · AU v2 effect, stereo, with a sidechain input · developer: Paul Jebanasam

It is a phase vocoder working in amplitude/frequency representation. Both inputs are analysed with the same
short-time Fourier transform. For every frequency bin, the amplitude and the instantaneous frequency are mixed
independently with their own weights, phases are rebuilt by integrating the mixed frequencies, and the result
is resynthesised by inverse transform and overlap-add.

```
Amp(out) = X·Amp(A) + x·Amp(B) + q·(Amp(A)·Amp(B))^e
Fre(out) = Y·Fre(A) + y·Fre(B)
```

The two balance macros in the UI drive those four weights; the rest of the controls set the product term, the
phase synchronisation width, the transient switch, and the analysis geometry (window, FFT oversampling,
overlap).

Since 1.1, an output mixer blends the cross-synthesis with the two inputs: Wet, Dry Main and Dry Sidechain
faders, with both dry signals delayed by exactly the plugin's latency so they stay sample-aligned, and an
optional Shape switch per dry signal that imposes the wet signal's dynamics on it through an envelope follower
(Attack, Release, Link). Bypass is latency-compensated. At default settings the output is identical to 1.0.
Specification: `docs/features/dry-wet-envelope.md`. What shipped, and how it differs from that plan:
`spec.md` §5b. Release history: `CHANGELOG.md`.

## Build

Requires macOS, CMake 3.22 or newer, and the Xcode command line tools. JUCE 8 is fetched automatically on the
first configure, so that step needs a network connection.

```
cmake -S plugin -B plugin/build
cmake --build plugin/build -j
```

That produces the Audio Unit, a standalone app, and two command line tools, and installs the component to
`~/Library/Audio/Plug-Ins/Components/`. To validate it:

```
auval -v aufx Spmo Pjeb
```

The engine builds on its own, without JUCE, if you only want the DSP library and its tests:

```
cmake -S engine -B engine/build -DCROSSVP_ENGINE_BUILD_TESTS=ON
cmake --build engine/build -j
```

## Tests

| Command | What it checks |
| --- | --- |
| `plugin/build/processor_test` | The whole processor: identity path, sidechain handling, latency reporting, state save and restore, window changes crossfading cleanly, the balance macros, the factory presets; since 1.1 also the mixer (defaults bit-identical to 1.0, shaping, bypass, 1.0 session load, engine transitions without a gap) and the editor layout |
| `plugin/build/mix_alignment_test` | Dry/wet alignment at every window, overlap and transient setting (about two minutes) |
| `plugin/build/envelope_test` | The envelope follower's step response, cap and Link, without JUCE |
| `engine/build/golden_test model/golden` | The C++ engine against the Python reference model on 28 cases. All 28 currently pass at −125 to −340 dB |
| `engine/build/fft_test` | The vDSP transform wrapper against a direct transform |
| `engine/build/cpu_bench` | Processing cost across the configuration matrix. Prints, does not assert |

## Layout

| Path | What it is |
| --- | --- |
| `plugin/` | The Audio Unit: JUCE wrapper, parameters, editor, factory presets, plus an offline renderer |
| `engine/` | The real-time DSP library. Framework free, no JUCE, Apple Accelerate for the transform |
| `model/` | The Python reference implementation. The engine is a port of this, and the golden tests compare them |
| `harness/` | The measurement rig: stimulus generation, a Max patch and driver, and the analysis scripts |
| `AB Tests/` | The comparison rig: renders a parameter matrix through the engine and through Max, aligns both onto one timeline, and reports per-row agreement |
| `spec.md` | The specification and the source of truth. Every claim carries a confidence tag and a source |
| `PROVENANCE.md` | Where every algorithmic choice came from. Append to this rather than rewriting it |
| `CHANGELOG.md` | What changed in each release |
| `docs/features/` | Specifications for features added after 1.0, one file per feature |
| `docs/research-notes.md` | The research synthesis, with citations into the papers and documentation |
| `roadmap.md` | Known gaps, open questions, and ideas for further development |

## Data that is not in the repository

Three things are deliberately excluded by `.gitignore`, because they are large, private, or not mine to
redistribute.

- **Test signals** (20 MB). Regenerate with `python3 harness/generate_stimuli.py`.
- **The Max external recordings** (2.3 GB) that the measurements were taken from. The measurements themselves,
  `harness/renders/results.csv` and `harness/renders/report.md`, *are* tracked, since the specification cites
  them line by line.
- **The reference documentation and papers.** `docs/research-notes.md` cites them by filename and section;
  obtain them from their original sources.

One large directory *is* tracked, deliberately: `model/golden/` at 65 MB, largest file 1.6 MB. It cannot be
rebuilt from this repository, because `model/evaluate.py` derives it from those excluded recordings, and
without it the engine loses its only test against the reference model. Keep it in.

Python tooling needs 3.11 or newer with numpy, scipy and soundfile. Run the scripts from the repository root.

## How this was built, and one thing to decide before publishing

The behaviour being reproduced is that of a commercial Max external. It was reproduced under clean-room rules,
which are binding on any future work here and are set out in `CLAUDE.md`: no binary was ever decompiled,
disassembled or statically analysed. The only sources were published papers, public documentation and forum
posts, the external's own public help patch, and black-box measurement, meaning signals in and signals out.
`PROVENANCE.md` records which of those each decision came from, and the plugin carries no third-party name.

That said, `spec.md`, `PROVENANCE.md`, `docs/research-notes.md`, `harness/` and `AB Tests/` describe that
black-box measurement in detail, and name the product being measured throughout. Making the code public is one
decision; making the measurement record public is a separate one. If you want a code-only repository, exclude
those five paths and keep them in a private clone. Decide before the first push, because a published git
history is awkward to retract.
