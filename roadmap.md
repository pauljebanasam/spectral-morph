# Roadmap

Where Spectral Morph stands at 1.0, what is known to be imperfect, and what could come next. Every gap below
is measured rather than suspected, and each one names the file that holds the evidence.

The project reproduces the behaviour of an existing Max external, and 1.0 is the point at which that
reproduction was judged good enough by ear. The interesting work from here is partly closing the remaining
distance and partly going past it, since several obvious features have no equivalent in the original.

## Where 1.0 actually stands

Measured on 49 seconds of real stereo material at window 8192, FFT oversampling 3, overlap 8, comparing the
plugin against the original. `Residual` is a null test, `Spectral` is median multi-resolution log-magnitude
error. Full table in `AB Tests/outputs/ab_report.md`.

| Case | Residual | Spectral | Status |
| --- | --- | --- | --- |
| One frequency source, amplitudes mixed | −79.6 dB | 0.00 dB | indistinguishable, left and right alike |
| The same, transient preservation on | −12.3 dB | 0.58 dB | close, but the delay differs |
| Both streams supplying frequencies | ~0 dB | 5.3 to 5.7 dB | genuinely different |
| Phase synchronisation, frequencies 0.8 and 0.2 | ~0 dB | 7.4 dB | the largest gap |

So the single-frequency-source path is finished, and everything still open lives in the cases where both
streams contribute frequencies.

## Known gaps

### 1. Mixed frequency sources (the main one)

When both inputs contribute frequencies, the plugin and the original produce spectra that differ by 5 to 7 dB
in the median bin and waveforms with no correlation at all. The suspected cause is how secondary spectral
lines are handled when two frequency estimates compete inside one peak region, which the current rule
resolves by region-wide propagation from the stronger source.

Tracked as open question 12 and acceptance criterion 3 in `spec.md`. This is the highest-value item: it is the
whole of the remaining audible distance, and it is the one place where more research would change the sound.

### 2. Phase synchronisation does nothing to the locking width

The engine uses the Phase Sync control only as an on or off gate for transient preservation. It has no effect
on phase locking, because the model fit settled on a rule that ignores it, and the output is bit-identical at
Phase Sync 0 and 0.5.

The original is not merely different here, it is different by a lot: its output level moves 10 dB between
those two settings, where the plugin does not move at all. Phase synchronisation evidently changes how much
energy survives the overlap-add, not only where the phases sit.

**The cause is identified.** The reference model has a single switch deciding whether the innermost bins of a
peak stay phase-locked when the control is at zero. It is currently on, which is why nothing cancels and the
level never moves. Turning it off reproduces the original's behaviour closely: a 10.6 dB drop against the
original's 10.1 dB, with the control at 0.5 unaffected. It was originally set that way to fit a measurement
taken with only one frequency source, where it is indistinguishable from the correct rule, and that choice did
not generalise. The fix is small; the work is re-scoring the whole corpus to confirm nothing else regresses.

### 3. Exact digital silence corrupts the phase

A run of exactly-zero samples in the main input, long enough to contain one whole analysis frame, corrupts the
phase for everything after it, permanently. At window 1024 the threshold sits between 1024 and 2048 samples.
A silent sidechain is harmless.

Two things make this less severe than it sounds. The original shares the same pathology, which is why using it
in production needs a noise floor on its inputs, and any dither at all fixes both, down to −160 dBFS. The
A/B tooling has a `--dither` flag for exactly this. Still worth fixing properly, since nothing should depend on
the input never being exactly zero. Tracked as criterion 6 and section 4.9 in `spec.md`.

### 4. Transient latency at window 8192

With transient preservation on at window 8192, the original's delay is about 960 samples longer than the
plugin's. The rule measured at windows up to 4096 does not extrapolate. The plugin stays self-consistent with
its host, so this is a fidelity gap rather than a compensation bug. Tracked as open question 20.

Cheap to narrow: add transients-on rows at windows 2048 and 4096 to `AB Tests/ab_presets.txt` and read the
offset column. That localises the break without any new tooling.

### 5. Settings the original would refuse

The plugin accepts window 8192 with FFT oversampling 4, a 131072-point transform. The original refuses it and
clamps to 3. Whether its limit is an absolute 65536-point transform or a hard ceiling on the oversampling
value is unresolved, and open question 19 gives the one-minute test that settles it. Until then the plugin
offers a configuration with no reference behaviour to compare against.

The same applies more broadly to the non-power-of-two windows in the menu, where the original's hop placement
and delay were measured but never reduced to a rule. The plugin uses its own consistent interpretation.

### 6. Mono is not supported

The main bus is fixed to stereo in and out. Allowing the channel count to vary while a sidechain bus exists
made `auval` fail, because the AU wrapper could not emit one consistent channel-capability list. Logic handles
mono tracks with its own channel conversion, so the practical cost is low, but a mono instance is cheaper and
some hosts will want one. The DSP side needs no work: the engine is already built per channel from a channel
count.

A mono sidechain source has never been tested, and the layout check currently accepts only a stereo or
disabled sidechain. Worth verifying before assuming it works.

## Done in 1.1

Specified in `docs/features/dry-wet-envelope.md`. Measurements are in `spec.md` §5a and `PROVENANCE.md`.
Differences from the plan are in `spec.md` §5b. Paul accepted it on 2026-12-06 after listening checks L1–L6 in
Logic; L4 confirmed that Logic's bypass button takes the latency-compensated route.

- **Bypass that compensates latency.** `processBlockBypassed` now outputs the input delayed by exactly the
  reported latency, with a 20 ms ramp, while the engines keep running so un-bypassing is seamless.
- **Dry/wet balance**, and more: Wet, Dry Main and Dry Sidechain faders, with both dry signals delayed by
  exactly the latency, and optional shaping of each dry signal by an envelope that follows the wet signal per
  channel (Attack, Release, Link).
- **Engine transitions no longer drop out.** Changing the window settings used to fade into silence for up to
  the new latency (159 ms measured at window 8192) and then restart abruptly, and every change rebuilt the
  engine twice. The new engine now warms up before the crossfade, and each change rebuilds once.

Still open from the same area: the mix has no look-ahead, there is no "impose" mode or shape-depth control, and
the latency is still reported to the host at handoff rather than when the fade completes (feature spec §12).

## Ideas for further development

### Things 1.0 should probably have had

- **Output level control**, and metering. Some parameter regions are dramatically louder than others. The
  constant product term at Q Exponent 0 is the obvious case.
- **User presets** beyond the eight factory ones, and a preset browser.
- **Tooltips** on the 1.0 controls, and a resizable window. The editor is a fixed 720 by 600; 1.1 added
  tooltips to its new Mix controls only.

### Going past the original

- **Frequency-dependent balance.** The amplitude and frequency weights are single numbers applied to every
  bin. Making them curves over frequency, so one stream dominates the low end and the other the top, is a
  small change to the mixing step and a large change to what the plugin can do.
- **Spectral envelope and formant handling.** The original's cross mode has none: it is amplitude and
  frequency encoding only. Separating envelope from fine structure would allow true formant transfer,
  independent of the amplitude and frequency weights.
- **Freeze.** Hold the current analysis frame and keep resynthesising it. Nearly free given the architecture.
- **Window type as a control.** Hann is used because it was measured as the original's window, not because it
  is the only sensible one.
- **Transient handling as a continuous control** rather than a switch, and better detection. The current
  detector is a reimplementation of the published method with parameters fitted to measurement.
- **Spectral gating or denoising** on either stream before mixing.
- **Stereo linking.** The two channels are independent, matching the original. Shared analysis, or mid-side
  processing, would be a different and useful behaviour.
- **Window length in milliseconds** rather than samples, so a setting means the same thing across sample
  rates.
- **Other plugin formats.** VST3 is a build-system change, since the engine and processor carry no AU-specific
  code.

### Engineering work with no user-visible feature

- **Performance.** At window 8192 with oversampling 4 the engine costs 17 to 23 percent of one core per
  channel, so a stereo instance approaches half a core. Oversampling 3 roughly halves that. Real-valued
  transform reuse across the two input streams, and SIMD in the amplitude and frequency mixing, are the
  obvious targets.
- **A continuous integration setup.** The tests are good and are currently run by hand.
- **Automation smoothness.** Parameters take effect at the next analysis frame, matching the original. At
  window 8192 that quantises automation to about 23 milliseconds, which may or may not be wanted.
- **Close the loop on the reference model.** The Python model in `model/` is the specification of the DSP and
  the golden tests compare the two. Any change to the engine should go through the model first, as every
  change so far has.
