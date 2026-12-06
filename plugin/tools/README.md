# ABX material prep (spec.md section 6, criterion 7)

Criterion 7 needs a structured blind listen on 10 musical pairs (cello, voice, drums, synth), each pair being
the same source material through the real `supervp.cross~` and through Spectral Morph at matching settings. This
can't be done from a coding session: it needs real musical recordings (none are in this repo — the harness only
has synthetic test signals) and Paul's own ears. What follows removes everything else from Paul's plate.

## 1. `offline_render`: the "plugin" half of each pair, without opening Logic

Renders a WAV file through the exact same `SpectralMorphAudioProcessor` code the AU ships — no CoreAudio session,
so it can produce the "plugin" half of an ABX pair as fast as a script runs.

```
plugin/build/offline_render --main cello.wav --sidechain voice.wav --out pair1_plugin.wav --preset 3
plugin/build/offline_render --main cello.wav --sidechain voice.wav --out pair1_plugin.wav \
    --X 1 --Y 0.5 --x 0 --y 0.5 --q 0 --e 0.5 --phasesync 0.5 --window 2048 --overlap 8 --transients
```

`--preset 1`-`8` picks one of the help-patch presets (spec.md section 3.3); otherwise give `--X --Y --x --y
--q --e --phasesync` directly. `--window`/`--fftover`/`--overlap`/`--transients` default to 1024/0/4/off. Output
is 32-bit float stereo WAV, same sample rate as `--main`, with the engine's own startup delay baked in exactly
as a real render has (do not trim it before comparing against the original).

### Dry/wet mix and envelope shaping (v1.1)

The mixer parameters of `docs/features/dry-wet-envelope.md` have flags too, so the feature can be rendered
without Logic:

```
--wet-db v   --dry-main-db v   --dry-sc-db v       levels in dB, -72 to +6; each accepts -inf
--shape-main   --shape-sc                         envelope-shape the dry main / dry sidechain signal
--attack-ms v   --release-ms v   --link v         0.1-100 ms (default 5), 10-2000 ms (default 150), 0-100 %
```

Defaults are Wet 0 dB, both dry -inf, shaping off, which renders exactly what 1.0 rendered. Examples:

```
# Dry sidechain pulsing with the cross-synthesis (amplitudes from main), wet signal muted:
plugin/build/offline_render --main drums.wav --sidechain pad.wav --out pulse.wav --preset 3 \
    --wet-db -inf --dry-sc-db 0 --shape-sc --attack-ms 2 --release-ms 120
# Half wet, half dry main (the dry is delayed by the plugin's latency, so the two stay aligned):
plugin/build/offline_render --main cello.wav --sidechain voice.wav --out blend.wav --preset 3 \
    --wet-db -6 --dry-main-db -6
```

A value outside a parameter's range is rejected rather than clamped.

For the "original" half of each pair, render the same `--main`/`--sidechain` WAVs through the real
`supervp.cross~` in Max with the same X/Y/x/y/q/e/phasesync/window/overlap/transients, the same way the
harness renders were made (`harness/README.md`).

## 2. A blind listening procedure

Logic has no built-in ABX tool, so here's a simple, honest substitute: for each of the 10 pairs, flip a coin
(or ask someone else, or use the snippet below) to decide which file is "A" and which is "B" **without telling
yourself**, listen to both, and write down which one you think is the original. Do this once per pair, in one
sitting if possible (fatigue and expectation bias are the whole point of blinding).

To avoid even unconsciously remembering filenames, rename the pair to hide which is which until after you've
logged your guess:

```python
import random, shutil, json
pairs = [("pair1_original.wav", "pair1_plugin.wav"), ...]  # your 10 pairs
key = {}
for i, (orig, plugin) in enumerate(pairs, 1):
    swap = random.random() < 0.5
    a, b = (plugin, orig) if swap else (orig, plugin)
    shutil.copy(a, f"trial{i:02d}_A.wav")
    shutil.copy(b, f"trial{i:02d}_B.wav")
    key[i] = "B" if swap else "A"   # which label is the real original
json.dump(key, open("key.json", "w"))   # don't look at this until you've logged all 10 guesses
```

Listen to `trial01_A.wav`/`trial01_B.wav` through `trial10_A.wav`/`trial10_B.wav`, write down A or B for "which
is the original" each time, then compare against `key.json`.

**Reading the result:** 10 trials, 2 choices each, so 5/10 right is chance. Scoring 8 or more out of 10 is the
usual bar for "could reliably tell" (binomial test, one-sided, p < 0.055 at 8/10, p < 0.011 at 9/10). Anything
5-7 out of 10 supports "cannot reliably pick the original" — criterion 7 met.
