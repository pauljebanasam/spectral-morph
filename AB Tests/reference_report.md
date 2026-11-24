# Reference report (not from your run)

Produced by this system from material we already had: the two channels of `harness/stimuli/S01.wav`
(sine 440 Hz as Sound1, sine 660 Hz as Sound2) as input, and `harness/renders/001_A_S01.aif` ...
`008_A_S01.aif` - real supervp.cross~ recordings from the Phase 2 measurement rounds - standing in for the
Max side. It is kept here as a baseline: this is what the numbers look like on simple synthetic tones, where
the engine is known to be good. Real musical material will score worse, especially on presets 3, 4, 7 and 8.

Sample rate 44100 Hz. One pair per preset in `outputs/`: `preset-N_cross-engine.wav` (the plugin engine) and `preset-N_cross_external.wav` (supervp.cross~ in Max), both on the same timeline.

`Offset` is how far apart the two sides sit in time; both files share the input's timeline, so 0 means the engine's latency matches the external's exactly, and anything else is a real latency difference. `Residual` is the engine measured against the external with that offset removed and a global gain fit applied, so it is about timbre rather than timing (lower is better; it is a null-test number, not a perceptual one). `Gain` is that fitted level difference, `RMS` each side's own level.

| Preset | Settings (X Y x y q e / ps / win) | Offset | Residual (dB) | Gain (dB) | Ext RMS (dB) | Eng RMS (dB) |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 1 1 0 0 0 0.5 / 0.5 / 1024/0/4 | +0 | -117.7 | -0.00 | -16.3 | -16.3 |
| 2 | 0 0 1 1 0 0.5 / 0.5 / 1024/0/4 | +0 | -117.0 | -0.00 | -16.3 | -16.3 |
| 3 | 1 0 0 1 0 0.5 / 0.5 / 1024/0/4 | +0 | -38.1 | -0.02 | -29.6 | -29.6 |
| 4 | 0 1 1 0 0 0.5 / 0.5 / 1024/0/4 | +0 | -38.2 | -0.02 | -29.3 | -29.2 |
| 5 | 1 1 0 0 1 0.75 / 0.75 / 1024/0/4 | +0 | -81.7 | -0.00 | -15.5 | -15.5 |
| 6 | 0 0 1 1 1 0.75 / 0.75 / 1024/0/4 | +0 | -67.4 | +0.01 | -15.7 | -15.7 |
| 7 | 1 0 0 1 1 0.75 / 0.75 / 1024/0/4 | +0 | -37.8 | -0.01 | -28.1 | -28.0 |
| 8 | 0 1 1 0 1 0.75 / 0.75 / 1024/0/4 | +0 | -38.9 | -0.02 | -28.4 | -28.4 |

Reminder: a residual of −20 dB is already a close match by null-test standards, and the project's own target for the single-frequency-source cases was −30 dB (spec.md section 6). Presets that mix both frequency sources (3, 4, 7, 8 and anything with Y·y > 0) are expected to score worse here: that is the known open item Q12, not a new fault. Trust your ears over this table for the A/B decision; use the table to spot a preset that is wrong in an obvious way (level offset, latency mismatch, or a residual far worse than its neighbours).
