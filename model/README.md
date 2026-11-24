# Phase 3: Python reference model

`crossvp.py` is the reference implementation of the cross-synthesis phase vocoder described in `spec.md` §9.
It is float64, frame-level and deliberately plain; the C++ engine (Phase 4) ports it one-to-one and must match
the golden files to −90 dB.

| File | What it is |
| --- | --- |
| `crossvp.py` | `Params` (the plugin's parameters), `Tuning` (fitted constants, with sources), `CrossVocoder` (per-hop analysis, mixing, synchronisation, transients, synthesis) and `render()` (offline driver on the hop grid) |
| `evaluate.py` | Renders harness cases with the model and scores them against the supervp.cross~ renders; writes `fit_report.md`; `--golden` writes `golden/<case>.wav` |
| `fit_report.md` | Current fit over all 387 harness cases (both rounds) |
| `golden_cases.txt`, `golden/` | 28 representative cases rendered by the model for the Phase 4 tests |

Run from the repo root:

```
python3 model/evaluate.py --transients all          # everything, ~3 minutes
python3 model/evaluate.py 061_C_S01 054_C_S01       # a few cases
python3 model/evaluate.py --group H --tuning setrule=region,disconnect=radius,radius_k=3
python3 model/evaluate.py --transients all --golden $(grep -v '^#' model/golden_cases.txt)
```

Metrics: `td` = time-domain residual after a global gain and ±4-sample shift (dB; −118 dB is float precision);
`mr60` / `mr40` = multi-resolution log-magnitude error (median |dB| over bins within 60 / 40 dB of the maximum,
at windows 256/1024/4096). `mr40` is the perceptually relevant one.

## Fit (2026-11-16)

| Category | Cases | Median td | Median mr40 | Notes |
| --- | --- | --- | --- | --- |
| Single frequency source (Y·y = 0) | 207 | −34 dB | 0.03 dB | Identity −103…−118 dB; clicks after silence 10–13 dB mr60 (displacement pattern a few samples off) |
| Product term (q > 0) | 44 | −59 dB | 0.00 dB | |
| Mixed frequency sources (Y·y > 0) | 73 | — | 3.2 dB | Main lines within 0.1 Hz and the strongest sidebands within ~2 dB; lines 30 dB and more down not reproduced (open: cross_ps disconnection function) |
| Transients on | 63 | −16 dB | 0.12 dB | Clicks all land at the measured delay; amplitude pattern within ~0.05; `phasesync 0` + transients is not modelled (the external's output is broken there) |

What is fitted rather than sourced (all in `Tuning`, each with its evidence):

- window: periodic Hann; frame grid anchored at the stream start, `round(u·hop)` for fractional hops;
- per-peak (region) frequency propagation; silent bins at frequency 0; frozen synthesis phase for silent output bins;
- synchronisation off only for equal frequency weights (`cross_ps` = 0.5); set = magnitude region; all set bins
  identity-locked to the master; bins outside every set use per-bin estimates;
- transients: slot-based band statistic (slots one peak wide), pre-attack rule inside detected attacks only,
  detection and reinitialisation on the frequency (sync) track, restart gain 1.18 + 0.56/overlap;
- the external's extra grid phase with transients on (24–190 samples, configuration-dependent) is not modelled.

Open items (also in `spec.md` §8): the cross_ps disconnection function for mixed weights (lines ≥ 30 dB down);
false transient detections on noise at short windows (512/4 pink noise: the external stays an exact copy, the
model detects a few events and drifts to −0.4 dB); `phasesync 0` with transients on.
