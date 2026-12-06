# Changelog

Each release of Spectral Morph, newest first. This is the short version. `spec.md` has the full record, and
`PROVENANCE.md` gives the source of every choice. The version is set once, in `plugin/CMakeLists.txt`.

## 1.1.0 (2026-12-06)

Built on 2026-12-05 on the branch `feature/dry-wet-envelope` (pull request #1). Paul accepted it on
2026-12-06 after listening checks L1–L6 in Logic. Specified in `docs/features/dry-wet-envelope.md`; what shipped,
and how it differs from that plan, is in `spec.md` §5b.

**Added**

- **An output mixer** with Wet, Dry Main and Dry Sidechain faders (−∞ to +6 dB). Both dry signals are delayed by
  exactly the engine latency, so they stay sample-aligned with the wet signal at every window, overlap and
  transient setting. This was measured at lag 0 across 476 configurations.
- **Envelope shaping.** A Shape switch next to each dry fader multiplies that dry signal by a per-channel
  envelope follower that tracks the wet signal. Attack (0.1–100 ms), Release (10–2000 ms) and Link (0–100 %)
  control it. The gain is capped at 1, so shaping only attenuates.
- **A latency-compensated bypass** through `processBlockBypassed`. The output is the input delayed by exactly
  the latency, with a 20 ms switching ramp. Logic's bypass button uses this route (L4).
- A Mix section in the editor, which is now 720 × 600, with tooltips on the new controls.
- New `offline_render` flags: `--wet-db`, `--dry-main-db`, `--dry-sc-db`, `--shape-main`, `--shape-sc`,
  `--attack-ms`, `--release-ms`, `--link`.
- New tests: `mix_alignment_test` (T2) and `envelope_test` (T3, no JUCE). `processor_test` gains T1 and T3–T7,
  plus editor, oversized-block and stale-latency checks.

**Fixed (in 1.0 code)**

- **Window-settings changes faded into silence.** The output dropped out for up to the new latency (159 ms
  measured at 1024 → 8192 with overlap 8), then restarted abruptly. The new engine now warms up before the 50 ms
  crossfade.
- **Each settings change rebuilt the engine twice.** It now rebuilds once.
- **The host latency update could run on a destroyed processor.** This was a use-after-free if the plugin was
  removed shortly after a window change. It now goes through `juce::AsyncUpdater`.
- **The audio thread allocated memory.** Each block allocated an input copy, and an engine set could be freed
  on the audio thread. Both are gone, and host blocks of any size are processed in chunks.
- **Loading a state left missing parameters unchanged.** It now sets them to their defaults.

**Unchanged**

- `engine/`, `model/` and `model/golden/`.
- At default settings the output is bit-identical to 1.0, and so is the reported latency.
- The AU identity (`Spmo`/`Pjeb`) and the 1.0 parameters' indices, so sessions and automation saved with 1.0
  load as before.

## 1.0.0 (2026-11-19)

The first release: a clean-room re-creation of the cross-synthesis behaviour described in `spec.md`, built in
seven phases (research, measurement, Python reference model, C++ engine, JUCE AU wrapper, UI and presets,
verification).

- AU v2 effect with a stereo main bus and a stereo sidechain.
- 13 parameters, the eight factory presets and the balance macros.
- Identity null of −285 dB through the full plugin.
- The A/B comparison against the original was judged good by Paul on 2026-11-19.

Earlier internal versions of the specification (v0.2–v0.13) are marked inline in `spec.md`.
