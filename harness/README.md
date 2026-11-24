# Max measurement harness

## What a measurement harness is

A measurement harness is an automated test rig. It's the software version of putting a hardware effect on the
bench, feeding it test tones from a signal generator and recording what comes out.

This harness plays known test signals (sines, sweeps, noise, clicks, a sawtooth) through the **real**
supervp.cross~ in Max. It runs them at about 190 combinations of settings, all eight help-patch presets
included, and records every result to a file. A Python script then compares those recordings with the published
SuperVP equations and measures what the papers don't tell us: latency, gain, window behaviour, how frequency mixing
behaves, what `phasesync` does, and how transient preservation responds.

The renders serve two purposes:

1. **They answer the open questions in `spec.md` §8**, so Phase 3 starts from facts rather than guesses.
2. **They are the reference recordings for every later test.** The Python model (Phase 3) and the C++ plugin
   (Phase 4) are run on the same stimuli and compared against these files.

This is black-box testing, which the clean-room rules permit: it observes what the external does, not how its code
is written.

## Files

| File | What it does |
| --- | --- |
| `generate_stimuli.py` | Makes the test signals (`stimuli/*.wav`) and the case list (`cases.txt`, `cases.csv`) |
| `supervp_cross_harness.maxpat` | The Max patch: sfplay~ → supervp.cross~ → sfrecord~, driven by the script below |
| `harness_runner.js` | Runs inside the patch: steps through every case, sets the parameters, plays, records |
| `analyse.py` | Measures the renders and writes `renders/report.md` and `renders/results.csv`. Includes a model-in-the-loop section that re-renders each case with candidate models and scores them against the real render |
| `candidates.py` | The candidate renderers (window type, frequency estimator, phase locking) used by `analyse.py`. A measurement instrument, not the Phase 3 model |
| `selftest.py` | Checks `analyse.py` with a toy model and a known answer, without Max |

Each stimulus file has two channels: channel 1 feeds the **left stream**, channel 2 the **right stream**. Each
render has four channels: 1–2 = supervp.cross~ output, 3 = left stream input, 4 = right stream input. Keeping the
inputs in the same file makes latency measurement sample-accurate.

## How to run it

1. **Python setup** (once): `python3 -m pip install numpy scipy soundfile`
2. **Check Max's sample rate** (Options → Audio Status). Generate stimuli at the same rate, and start with the
   quick set:

   ```
   cd harness
   python3 generate_stimuli.py --sr 48000 --quick
   ```

3. **Optional:** `python3 selftest.py` confirms the analysis works on your Mac. It should report a latency of
   exactly 1000 samples and fitted exponents equal to `qexp`.
4. **Open `supervp_cross_harness.maxpat` in Max** from this folder. The patch must stay next to `cases.txt` and
   `harness_runner.js`. The SuperVP for Max package must be installed, as for the help patch.
5. Click `; dsp start` (or turn audio on), then click **start**. The Max console shows `case 1 of N …` and ends
   with `done`. The quick set takes about 2 minutes. You'll hear the output quietly through the speakers.
6. **Analyse:** `python3 analyse.py`, then open `renders/report.md` (add `--no-models` for a quick look).
7. If the quick run looks right, run the full set: `python3 generate_stimuli.py --sr 48000` (about 190 cases,
   roughly 17 minutes, about 620 MB of renders), then steps 4–6 again.

## Round 2

Round 2 adds the cases that round 1 left open (see `spec.md` §8): `phasesync` against the relative frequency
weight, transients on with alignable material, tonal identity and frame-rate cases for every window, more
non-power-of-two windows, and the silence rule. Round-1 case IDs and stimuli do not change.

```
cd harness
python3 generate_stimuli.py --sr 44100 --round 2      # cases.txt = round 2 only; cases.csv = rounds 1 + 2
```

Then run the Max patch as before (about 16 minutes, 197 cases) and `python3 analyse.py`. The new renders land
next to the round-1 ones (IDs 201 and up); `harness_log.txt` is appended to, so the round-1 replies are kept. `analyse.py` takes about 10 minutes because of the model section;
`--no-models` skips it.

## What to bring back

Put these in the repo, or attach them to the project, for Phase 2b:

- `renders/report.md`, `renders/results.csv` and `renders/harness_log.txt` (latency and the transient setting
  reported by supervp.cross~ itself)
- The `renders/` folder stays on your Mac. Phase 3 reads it from there in Claude Code.

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| Console: `cannot read …cases.txt` | Run `generate_stimuli.py` first. Make sure the patch is saved in this folder |
| Patch cords missing around supervp.cross~ | The object box must read `supervp.cross~ 2 1024 0 4`: two channels per stream gives four signal inlets, as in the help patch |
| Error about `samptype` | Delete the `outlet(2, "samptype", "float32");` line in `harness_runner.js`. Renders will be 16-bit, which is still usable |
| `analyse.py` warns about sample rate | Re-run `generate_stimuli.py --sr <Max's rate>`, then render again |
| Clicks at the start of a case | Expected after window changes. The script waits 1.2 s after each re-initialisation, and the analysis skips the first 0.2 s of every signal |
