# A/B test report

Sample rate 44100 Hz. One pair per preset in `outputs/`: `preset-N_cross-engine.wav` (the plugin engine) and `preset-N_cross_external.wav` (supervp.cross~ in Max), both on the same timeline.

`Offset` is how far apart the two sides sit in time; both files share the input's timeline, so 0 means the engine's latency matches the external's exactly, and anything else is a real latency difference. `Residual` is the engine measured against the external with that offset removed and a global gain fit applied, so it is about timbre rather than timing (lower is better; it is a null-test number, not a perceptual one). `Gain` is that fitted level difference, `RMS` each side's own level.

**Read `Spectral` first whenever `Residual` is near 0 dB.** Two phase vocoders can put the same energy in the same places frame by frame and still produce unrelated waveforms; when that happens the residual collapses to about 0 dB and stops carrying information, while the gain fit and the offset become meaningless too. `Spectral` is the median multi-resolution log-magnitude error (`harness/candidates.py`, 60 dB range), so it keeps working there: 0 dB is identical magnitudes, under about 1 dB is a close match, and 5 dB or more means the two are genuinely putting energy in different places.

`Ext latency` is what supervp.cross~ itself reported for that pass (from `raw/ab_log.txt`), next to the engine's own figure — at these window settings that is new ground for both sides, so a disagreement here is worth knowing about. `Ext settings` checks the window, FFT oversampling and overlap the external reported against `ab_presets.txt`: `ok` means both sides really did run the same configuration. The external clamps a setting it will not accept and mentions it only in the Max console, and latency does not change with FFT oversampling, so without this column such a mismatch is invisible.

| Preset | What it tests | Settings (X Y x y q e / ps / win) | Offset | Residual (dB) | Spectral (dB) | Gain (dB) | Ext RMS (dB) | Eng RMS (dB) | Ext latency | Ext settings |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | Amp Balance 0.5 (amplitudes 50/50, frequencies from Sound1) | 0.5 1 0.5 0 0 0.5 / 0.5 / 8192/3/8 | +0 | -79.6 | 0.00 | -0.00 | -26.7 | -26.7 | 10304 | ok |
| 2 | Freq Balance 0.5 (amplitudes from Sound1, frequencies 50/50) | 1 0.5 0 0.5 0 0.5 / 0.5 / 8192/3/8 | +1053 (!) | -0.6 | 5.71 | -7.47 | -35.8 | -37.1 | 10304 | ok |
| 3 | Q Factor 0.5, Q Exponent 0 (product term becomes a constant q on every bin - deliberately extreme, expect it loud) | 0.5 0.5 0.5 0.5 0.5 0 / 0.5 / 8192/3/8 | +985 (!) | -0.1 | 5.43 | -15.66 | -37.6 | -37.9 | 10304 | ok |
| 4 | Q Factor 0, Q Exponent 0.5 (product term off) | 0.5 0.5 0.5 0.5 0 0.5 / 0.5 / 8192/3/8 | +985 (!) | -0.1 | 5.28 | -14.79 | -38.0 | -38.4 | 10304 | ok |
| 5 | Q Factor 0, Q Exponent 0 (product term off - identical to row 4 by construction) | 0.5 0.5 0.5 0.5 0 0 / 0.5 / 8192/3/8 | +985 (!) | -0.1 | 5.28 | -14.79 | -38.0 | -38.4 | 10304 | ok |
| 6 | Transients On (amplitudes 50/50, frequencies from Sound1 so phase sync is active) | 0.5 1 0.5 0 0 0.5 / 0.5 / 8192/3/8 +tr | +960 (!) | -12.3 | 0.58 | -0.52 | -27.1 | -26.9 | 13248 | ok |
| 7 | Transients Off (same settings as row 6, transients off - compare the two) | 0.5 1 0.5 0 0 0.5 / 0.5 / 8192/3/8 | +0 | -79.6 | 0.00 | -0.00 | -26.7 | -26.7 | 10304 | ok |
| 8 | Phase Sync 0 (frequencies mixed 0.8/0.2 so phase sync has something to do) | 1 0.8 0 0.2 0 0.5 / 0 / 8192/3/8 | -4254 (!) | -0.1 | 7.37 | -28.28 | -35.7 | -24.1 | 10304 | ok |
| 9 | Phase Sync 0.5 (same settings as row 8 - compare the two) | 1 0.8 0 0.2 0 0.5 / 0.5 / 8192/3/8 | -2222 (!) | -0.1 | 7.38 | -19.78 | -25.7 | -24.1 | 10304 | ok |

Reminder: a residual of −20 dB is already a close match by null-test standards, and the project's own target for the single-frequency-source cases was −30 dB (spec.md section 6). Any row where **both** streams supply frequencies (y > 0: 2, 3, 4, 5, 8, 9) is expected to score worse, and to decorrelate entirely rather than degrade gracefully — that is the known open item Q12, not a new fault; judge those rows by `Spectral`, where the first real run gave 5.3–7.4 dB. Rows with one frequency source gave −79.6 dB residual and 0.00 dB spectral error on that run, so they should be close to exact. Trust your ears over this table for the A/B decision; use the table to spot a row that is wrong in an obvious way (`Ext settings` not ok, an unexpected `Ext latency`, or a row far worse than its neighbours).
