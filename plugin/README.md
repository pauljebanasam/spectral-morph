# Phases 5-6: AU wrapper, UI and presets

A JUCE 8 AudioProcessor wrapping the Phase 4 engine (`../engine`) as an AU v2 effect, product name **Spectral Morph**
(clean-room: no IRCAM or SuperVP names anywhere in it, per `spec.md` section 2).

| Path | What it is |
| --- | --- |
| `source/Params.h` | Parameter IDs and `AudioProcessorValueTreeState` layout (spec.md section 3.2). Window size, FFT oversampling and overlap are non-automatable (`NonAutomatableChoiceParameter`); Amp/Freq Balance are flagged as meta parameters (see below) |
| `source/Presets.h` | The 8 supervp.cross~ help-patch presets (spec.md section 3.3) |
| `source/PluginProcessor.*` | The `AudioProcessor`: buses, `processBlock`, the background-thread engine reinit + crossfade when window/overlap/fftover/transients change, the "duplicated sidechain = no sidechain" quirk, the Amp/Freq Balance push-through, the 8 factory presets, state save/load |
| `source/PluginEditor.*` | The custom editor: rotary sliders for the 7 core + 2 macro parameters, 3 combo boxes for window/fftover/overlap, a transients toggle, and a preset combo box |
| `source/EnvelopeFollower.h` | **[v1.1]** The dry-signal envelope follower and Link (no JUCE dependency) |
| `tests/processor_test.cpp` | Drives `SpectralMorphAudioProcessor::processBlock` directly (no CoreAudio): bus wiring, the identity preset end to end, the sidechain quirk, state round-trip, a live window-size change, the balance macros, and all 8 presets |
| `tests/mix_alignment_test.cpp` | **[v1.1]** T2: dry/wet alignment at every window × overlap × transients setting |
| `tests/envelope_test.cpp` | **[v1.1]** T3: unit tests for `EnvelopeFollower.h`, plain C++ |
| `tests/test_helpers.h` | **[v1.1]** Shared test signals and runners |
| `CMakeLists.txt` | Fetches JUCE 8.0.17-security, builds AU + Standalone, builds the tests (`processor_test`, `mix_alignment_test`, `envelope_test`, all registered with CTest) and `offline_render` |

## Build, install, validate

```
cmake -S plugin -B plugin/build
cmake --build plugin/build -j
```

The AU is copied to `~/Library/Audio/Plug-Ins/Components/Spectral Morph.component` automatically
(`COPY_PLUGIN_AFTER_BUILD`); ad-hoc code signing is enough for personal use (spec.md section 5).

```
plugin/build/processor_test                       # the checks above
cd plugin/build && ctest                          # same, via CTest
auval -v aufx Spmo Pjeb                            # Apple's AU validator
```

Both pass as of 2026-11-16: `processor_test` reports identity and sidechain-quirk residuals around −285 dB,
correct bus channel counts (4 in / 2 out) and latency (1280 samples at the default 1024/0/4), a correct state
round-trip, a correct latency update after a live window-size change, correct Amp/Freq Balance push-through,
and all 8 presets setting exactly the values in spec.md section 3.3; `auval` reports `AU VALIDATION SUCCEEDED`.

## Design notes

- **Buses.** Main stereo in → stereo out, plus a stereo "Sidechain" input bus (spec.md section 3.1: left
  stream = main bus, right stream = sidechain bus). `isBusesLayoutSupported` only accepts stereo main
  in/out with the sidechain disabled or stereo — **not** the mono main bus the spec also lists as supported.
  Allowing mono made `auval` fail ("mismatch between reported channel layouts and reported numChannels"),
  because JUCE's AU wrapper could not emit one consistent `AUChannelInfo`/layout-tag list for a main bus
  whose channel count varies alongside an aux/sidechain bus. Revisit if a future JUCE fixes this
  (`PROVENANCE.md`).
- **Non-real-time parameter changes.** Window size, FFT oversampling, overlap and the transients switch each
  re-initialise the engine (spec.md section 3.2). `processBlock` never allocates: a background `juce::Thread`
  builds a whole new pair of `crossvp::Engine`s off the audio thread, hands it over through an atomic pointer,
  and the audio thread crossfades into it over ~50 ms. Freed engines are deleted on the background thread, not
  the audio thread. **[v1.1]** The crossfade now starts only after the new engine has warmed up (its latency
  plus one window), each change rebuilds once rather than twice, and the latency update goes through
  `juce::AsyncUpdater` (`spec.md` section 5).
- **[v1.1] Output mixer and bypass.** See `docs/features/dry-wet-envelope.md` and `spec.md` section 3.5. One
  shared dry delay line feeds both dry faders and the bypass, read at exactly the active engine set's latency.
  `processBlockBypassed` is overridden and no bypass parameter is declared, because JUCE's AU wrapper only
  routes the host's bypass there when there is none.
- **Sidechain quirk.** Some Logic versions pass the main input as the sidechain when its menu is set to "None".
  Each block, a bit-identical sidechain channel is treated as no sidechain (silence fed to the engine's right
  stream instead), so a nonzero Amp/Freq Right does not self-modulate against a false sidechain.
- **Amp/Freq Balance.** Real automatable parameters (`ampBalanceId`/`freqBalanceId`), one-way push-through to
  Amp/Freq Left/Right via an `AudioProcessorValueTreeState::Listener` — they do not read back from those four,
  so direct automation of Amp/Freq Left/Right never fights with the balance knobs. Both are flagged
  `AudioParameterFloatAttributes().withMeta(true)`: without it, `auval` fails ("Parameter values are different
  since last set"), because a non-meta parameter is not supposed to change another parameter's value.
- **Presets.** The 8 help-patch presets are exposed through JUCE's `getNumPrograms`/`setCurrentProgram`/
  `getProgramName`, which maps directly to AU factory presets — Logic's own plugin-header preset menu lists and
  recalls them with no extra UI. `PluginEditor`'s preset combo box gives the same list inside the plugin window
  and in the Standalone app, where that header is absent. A preset sets only the mixing coefficients and
  phasesync; it never touches window size, FFT oversampling, overlap or transients, so recalling one never
  triggers an engine reinit.
