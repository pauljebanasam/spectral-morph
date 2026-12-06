# spec.md: Cross-synthesis Audio Unit (clean-room re-creation of supervp.cross~)

Version 1.1 · 2026-12-06 (1.1.0 built 2026-12-05, accepted 2026-12-06; 1.0: 2026-11-19) · Owner: Paul · **[v1.1]** Adds an output mixer with envelope shaping of the dry signals, a latency-compensated bypass and a warm-up-then-fade engine transition (section 3.5; full specification in `docs/features/dry-wet-envelope.md`); at default settings the output is bit-identical to 1.0. All tests and Paul's six listening checks in Logic pass; what shipped, and how it differs from the feature spec, is in section 5b. Version history: `CHANGELOG.md`. Status at 1.0: Phases 1–6 complete; Phase 7 (verify) in progress. **[v0.13] First A/B run on real material (§6 criterion 7) splits cleanly:** with one frequency source the engine matches the original to **−79.6 dB** with identical spectra, while the cases where both streams supply frequencies differ by 5–7 dB of spectral error — Q12 and the Phase Sync gap are the whole of the remaining distance. Also new: supervp.cross~ caps FFT oversampling (at window 8192 it refuses 4 and clamps to 3, §3.2/Q19), and its transient-mode latency at window 8192 does not follow the rule fitted at smaller windows (§3.4, Q20). The silence-rule defect found on 2026-11-18 is real but re-assessed: **supervp.cross~ itself needs a noise floor to behave on silent input** (Paul's Max for Live device), and a −120 dBFS floor makes both implementations agree to −83 dB. See section 4.9

This spec describes **what the plugin must do** and **what is known, measured, inferred or unknown** about how
IRCAM's supervp.cross~ does it. Every claim carries a confidence tag and a source. Version 0.3 folds in the
Phase 1 research (`docs/research-notes.md`, which holds the quotes and citations behind every KNOWN item here)
and the Phase 2b interpretation of the 190 round-1 renders (`harness/renders/report.md`, `results.csv`).

Confidence tags:

- `KNOWN`: stated in IRCAM's documentation, help files, the Max package reference, or posts by IRCAM staff.
- `MEASURED`: established by a black-box render in `harness/renders/` (case IDs given).
- `INFERRED`: a strong inference from sources and/or measurements that has not been tested directly.
- `UNKNOWN`: not public and not yet measured. Round 2 measures it, or Phase 3 decides it as a design choice.
- `DECISION`: a choice made for this project, not a fact about SuperVP.

Changes from v0.2 are marked **[v0.3]**; round-2 results (197 further renders, IDs 201–397) are marked **[v0.4]**; the Phase 3 model fit is marked **[v0.5]**; the Phase 6 UI and presets are marked **[v0.8]**; Phase 7 verification is marked **[v0.9]**; the 1.1 feature is marked **[v1.1]**.

---

## 1. Scope

| Item | Decision |
| --- | --- |
| Use | Personal tool only. No free or commercial distribution (`DECISION`) |
| Host | Logic Pro on macOS, as an Audio Unit v2 effect (`.component`) (`DECISION`) |
| Architecture | Apple Silicon (arm64) first; universal binary optional (`DECISION`) |
| Fidelity target | A perceptual match to supervp.cross~, not a bit-exact one (`DECISION`). **[v0.3]** The measured engine is an *exact* identity and the candidate model already nulls single-source cases to −30…−86 dB, so Phase 3 aims for −30 dB residual on the round-1 single-source cases as a working target |
| Out of scope | Source-filter mode (supervp.sourcefilter~), time-stretching, pitch-shifting, shape-invariant mode and phase randomisation (`-shape`, `-rnd_*`: not exposed by supervp.cross~), VST3/AAX |

## 2. Clean-room rules

These rules apply to every phase, and to every Claude session working in this repo.

1. **No decompilation, disassembly or static analysis** of any IRCAM binary (`.mxo`, the SuperVP library or AudioSculpt).
2. Permitted sources: published papers; IRCAM's public documentation, help files and forum posts; the Max
   package's public reference and help patch; and **observing, studying and testing** the external by running it
   in Max (UK CDPA s.50BA; French CPI L.122-6-1).
3. Every algorithmic choice in code cites its source in `PROVENANCE.md`: a paper, a doc page, or a measurement file
   from `harness/renders/`.
4. No IRCAM or SuperVP names in the plugin's name, UI or bundle identifiers.

## 3. Behavioural spec (what the user sees)

### 3.1 Signal flow

- **Left stream** (supervp.cross~ left inlets, SuperVP "track 1", uppercase flags): the track the plugin is inserted
  on, i.e. the **main input bus**.
- **Right stream** (right inlets, "track 2", lowercase flags): the **sidechain bus**, chosen in Logic's sidechain menu.
- Output: one cross-synthesised stream, with the same channel count as the main bus.
- Stereo is processed as two independent mono engines (L with SC-L, R with SC-R). **[v0.14] `VERIFIED` against
  the original on genuinely stereo material** (`AB Tests`, 2026-11-19): the input's L−R difference sits only
  4 dB below its level, so the two channels really do carry different signals, and the engine's **right** channel
  matches the original's as closely as its left — −78.9 dB residual and 0.00 dB spectral error on rows 1 and 7,
  against −79.6 dB and 0.00 dB on the left, with every other row agreeing to within 0.3 dB of spectral error
  between the channels (except rows 8/9, the phase-sync gap, which differ per channel as that gap does). This
  also confirms the original itself treats the two channels independently, which rounds 1–2 could not show
  because every render there was mono-sourced. Earlier evidence follows. `MEASURED` **[v0.3]**: the two
  output channels of every mono render are identical (no case in `report.md` notes a difference), and the CLI's
  only inter-channel coupling (`-icps`, `-td_nosync`) is for time-stretching and transient detection respectively.
  Channel-synchronised transient detection (`-td_nosync` default "sync transients between channels") is
  `UNKNOWN` for the external; the plugin runs the detector per channel (`DECISION`, revisit in Phase 7).

### 3.2 Parameters

Defaults are supervp.cross~'s own (`supervp.cross~.maxref.xml` and `.maxhelp`, v2.15.4).

| Parameter | Range | Default | Maps to | Automatable | Confidence |
| --- | --- | --- | --- | --- | --- |
| Amp Left (X) | 0–1 (allow 0–2) | 1 | X in eq. A | yes | `KNOWN` |
| Freq Left (Y) | 0–1 | 1 | Y in eq. F | yes | `KNOWN` |
| Amp Right (x) | 0–1 (allow 0–2) | 0 | x in eq. A | yes | `KNOWN` |
| Freq Right (y) | 0–1 | 0 | y in eq. F | yes | `KNOWN` |
| Q Factor (q) | 0–1 (allow 0–2) | 0 | q in eq. A | yes | `KNOWN` |
| Q Exponent (e) | **0–2** | 0.5 | CE in eq. A (`-cross_exp`) | yes | `KNOWN`, `MEASURED` (exact, Q10). **[v0.11]** Lower bound corrected from 0.1 to 0: SuperVP accepts 0, which makes the product term a constant q on every bin |
| Amp Balance | 0–1 | n/a | sets X = 1 − b, x = b | yes (macro) | `KNOWN` (help patch `balance` message) |
| Freq Balance | 0–1 | n/a | sets Y = 1 − b, y = b | yes (macro) | `KNOWN` (help patch `balance` message) |
| Phase Sync (`phasesync`) | 0–1 | 0.5 | `-ps_fac`: intra-peak synchronisation width; 0 = off | yes | `INFERRED` **[v0.3]** (§4.5) |
| Transient Preservation | on/off | **off** | `-P1` transient mode | yes | `KNOWN`, `MEASURED` (Q9) **[v0.3]** |
| Window Size | 512–8192 samples | 1024 | STFT window length | **no** | `KNOWN` |
| Frequency Oversampling | 0–4 (**the original clamps it, see below**) | 0 | FFT size = next power of two ≥ window × 2^fftover | **no** | `KNOWN` **[v0.3]**; ceiling `MEASURED` **[v0.13]** |
| Overlap | 3, 3.5, 4, 4.5, 5, 6 (+8) | 4 | hop = window / overlap | **no** | `KNOWN` |

Notes:

- The help patch's Overlap menu offers 3–6. AudioSculpt's generated commands also use `-oversamp 8`. Allow 8.
- **[v0.3]** The help patch's Window Size menu: 512, 750, 1024, 1250, 1500, 1750, 2048, 2250, 2500, 2750, 3000, 3500,
  4096, 5000, 6000, 7000, 8192. The FFT is the next power of two (`KNOWN`, §4.2). The hop for non-integer
  window/overlap and the delay rule for these windows are `UNKNOWN` (Q2, round 2).
- **[v0.13] The original will not accept every (window, fftover) pair the menus allow.** At window 8192,
  `fftover 4` is refused: supervp.cross~ clamps it itself and posts `argument frequency oversampling too big
  (set to 3.000000)` to the Max console. `MEASURED` (Paul, first run of the widened `AB Tests` matrix,
  2026-11-19; the clamp is also visible in `AB Tests/raw/ab_log.txt`, which records the external's reply to
  `getfftover`). So the largest FFT the original will run at window 8192 is 8192 × 2³ = **65536 points**.
  Whether the limit is an absolute 65536-point FFT or a hard `fftover ≤ 3` is `UNKNOWN` (Q19) — one data point
  cannot separate them. Two consequences:
  - The plugin currently allows window 8192 with fftover 4, a 131072-point FFT, which the original cannot do.
    Left as it is for now rather than clamped on a single data point; Q19 says what would settle it. A user who
    sets that combination is outside the behaviour this project has any reference for.
  - The clamp is silent everywhere except the Max console. Latency does not change with fftover (§3.4, and
    re-confirmed 2026-11-19: `offline_render` reports 9216 samples at window 8192/overlap 8 for both fftover 3
    and 4), so a comparison run can sit at two different FFT sizes and look perfectly healthy. `AB Tests`
    now cross-checks the external's reported window/fftover/overlap against its matrix for this reason.
  - Scale of the error it caused: on 5 s of Paul's own A/B material the engine at fftover 3 versus fftover 4
    (Amp Balance 0.5, window 8192, overlap 8) differ by a **−53.4 dB** residual, so the mismatch sits well
    below the −20 to −38 dB the cross-synthesis cases score against the original, and the affected run is
    still usable. The pure identity path is unaffected (−238.9 dB, i.e. bit-exact): fftover only matters where
    the two streams interact.
- Changing window settings "will cause the re-initialisation of the SuperVP engine and may cause clicks" (help
  patch). `MEASURED` **[v0.3]**: toggling Transient Preservation also re-initialises (`harness_log.txt`:
  `reinitialized` after every `transients` change) and changes the delay (§3.4). Window settings and the transient
  switch are therefore non-automatable; changes are applied with a short engine crossfade and a latency update
  (`DECISION`).
- The help patch says "keep i/o vector size close to hop size" next to an I/O vector size menu. This is advice to
  Max users about scheduling; the plugin's block size is the host's.

### 3.3 Reference presets (from the help patch)

| # | X | Y | x | y | q | e | Character |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 1 | 1 | 0 | 0 | 0 | 0.5 | Left only (identity) |
| 2 | 0 | 0 | 1 | 1 | 0 | 0.5 | Right only |
| 3 | 1 | 0 | 0 | 1 | 0 | 0.5 | Left amplitudes, right frequencies |
| 4 | 0 | 1 | 1 | 0 | 0 | 0.5 | Right amplitudes, left frequencies |
| 5 | 1 | 1 | 0 | 0 | 1 | 0.75 | Preset 1 + product |
| 6 | 0 | 0 | 1 | 1 | 1 | 0.75 | Preset 2 + product |
| 7 | 1 | 0 | 0 | 1 | 1 | 0.75 | Preset 3 + product |
| 8 | 0 | 1 | 1 | 0 | 1 | 0.75 | Preset 4 + product |

All eight use window 1024, fftover 0, overlap 4, phasesync 0.5 or 0.75 (presets 5–8), in the help patch.

### 3.4 Latency **[v0.3, v0.4]**

`MEASURED` on 51 configurations (rounds 1 and 2, `report.md` "Delay per configuration"; identity nulls of
−95 to −100 dB on the sawtooth, first clicks at amplitude ratio 1.00):

| Condition | True input→output delay | What supervp.cross~ reports (`getlatency`) |
| --- | --- | --- |
| Power-of-two window, integer hop, transients off | **window + hop** (fftover irrelevant) | window + 2·hop + 64 |
| Power-of-two window, transients on | **window + hop + window/8 + 1** (512: 705/641; 1024: 1473/1345; 2048: 3009/2753; 4096: 6081/5569 for overlap 4/8) | reported(off) + hop |
| Other windows and overlaps (transients off) | a multiple of 64, no simple rule found (brute force over window/hop/FFT combinations): 750: 1152/960; 1024 at overlap 3/5/6: 1536/1344/1216; 1250: 1920/1600; 1500: 1920/1728; 1750: 2624/2240; 3000: 3776/3392 | mostly equal to the delay, sometimes larger |
| 1250, transients on | 2218 (overlap 4), 1934 (overlap 8) | 2240 / 2048 |

For non-integer hops the frame rate is nevertheless exactly window/overlap on average (sideband spacing on the
Y = 0.5 cases: 312.5, 341.3, 187.5, 437.5 …), i.e. frames are placed on a fractional grid (presumably rounded
per frame). The reported value is in samples although the reference says ms; the 64 is presumably Max's signal
vector size and the extra hop a scheduling margin. The reported figure is an upper bound, not the delay.

**What the plugin reports to Logic** (`DECISION`): its own true delay, which is deterministic:

- transients off: `window + hop` samples (hop rounded up for non-integer hops);
- transients on: `window + hop + window/8 + 1`, matching the measured look-ahead (Phase 3 implements the detector
  with exactly this look-ahead so that the model nulls against the renders);
- the plugin does not have to reproduce the external's odd delays for non-power-of-two windows; the harness
  comparison aligns each case by the measured table (`results.csv`, `delay_used`).

**[v0.5]** Q18 answered: Max ran with Signal Vector Size 64 and I/O Vector Size 1024. The external's reported
latency is therefore window + 2·hop + one signal vector, a scheduling upper bound; the true delay is as measured.

**[v0.13] Window 8192 measured for the first time** (`AB Tests` run of 2026-11-19, 49 s of real material,
overlap 8, fftover 3; `AB Tests/raw/ab_log.txt` and `outputs/ab_report.md`):

| Condition | Reported by the external | Rule predicts | Engine-vs-external offset measured |
| --- | --- | --- | --- |
| transients off (7 of the 9 rows) | **10304** | window + 2·hop + 64 = 10304 ✔ | **0 samples** on both rows where the engine matches closely (−79.6 dB residual, 0.00 dB spectral) |
| transients on (row 6) | **13248** | reported(off) + hop = 11328 ✘ (off by 1920) | **+960 samples**: the external is *later* than the engine |

- The transients-off rule is now confirmed at a window 2× larger than anything in rounds 1–2, and the true
  delay `window + hop` = 9216 is confirmed exactly: the offset is 0, with a −79.6 dB residual to prove the
  alignment is real and not a spurious correlation peak.
- The transients-on case does **not** follow the rule, in both the reported figure and the true delay. Taking
  the engine's own true delay of `window + hop + window/8 + 1` = 10241 and adding the measured +960 offset
  puts the external's true delay at about **11201** samples, i.e. its transient look-ahead at this window is
  roughly `2·hop − 64 + 1` = 1985 rather than `window/8 + 1` = 1025. No rule is fitted to a single point: see
  Q20 for the measurement that would settle it.
- **Consequence for the plugin:** at window 8192 with Transient Preservation on, the plugin reports (and has) a
  latency 960 samples ≈ 21.8 ms shorter than the original's. Everything the host does with that figure stays
  self-consistent, so this is not a bug in the plugin's own delay compensation; it is a fidelity gap against
  the original, and it is why row 6 of the A/B report needs a +960 shift before the two sides line up. At
  windows up to 4096 the rule was measured directly and holds, so this affects window 8192 only (and possibly
  other untested large windows).

### 3.5 Output mixer and envelope shaping **[v1.1]**

`DECISION` (Paul, 2026-12-05). Capability work, not fidelity work: the original has no dry/wet control, so
nothing here is checked against the renders; what is checked is that the defaults leave 1.0 untouched. The
binding specification is `docs/features/dry-wet-envelope.md`; this section summarises it.

| ID | Display name | Range | Default | Notes |
| --- | --- | --- | --- | --- |
| `wetLevel` | Wet Level | −∞ to +6 dB | 0 dB | the cross-synthesis output |
| `dryMainLevel` | Dry Main Level | −∞ to +6 dB | −∞ | the main input, delayed by the latency |
| `drySidechainLevel` | Dry Sidechain Level | −∞ to +6 dB | −∞ | the filtered sidechain (as the engine receives it), delayed |
| `dryMainShape` | Dry Main Shape | off / on | off | multiply the dry main signal by the wet signal's envelope |
| `drySidechainShape` | Dry Sidechain Shape | off / on | off | the same for the dry sidechain signal |
| `envAttack` | Envelope Attack | 0.1 to 100 ms | 5 ms | logarithmic |
| `envRelease` | Envelope Release | 10 to 2000 ms | 150 ms | logarithmic; the 10 ms floor is deliberate |
| `envLink` | Envelope Link | 0 to 100 % | 0 % | 0 = per channel, 100 = one shared envelope |

- **Alignment rule.** Each dry signal is read from one shared delay line at exactly the active engine set's
  `latency()`, stored once per set and never recomputed from the formula; no latency is added. `MEASURED`
  (`mix_alignment_test`, section 5a): at every window × overlap × transients setting the dry signal lines up
  with the wet signal at lag 0, and with transients off the identity preset nulls against the delayed dry
  signal to −245 dB or better. This also confirms that the engine's reported latency (section 3.4) is the true
  input→output delay through the plugin at every fractional overlap and non-power-of-two window, which had
  only been measured at 1024/0/4 before.
- **Envelope follower.** Per output channel, a peak detector on the wet signal before its fader, with separate
  attack and release branches; τ is the time a step takes to cover 63.2 % (1 − 1/e) of the way. Link blends
  each channel's envelope towards max(e_L, e_R); the gain is capped at 1, so shaping only attenuates.
- **Defaults reproduce 1.0** bit for bit (`MEASURED`, T1), and a session saved with 1.0 loads with the new
  parameters at their defaults (T7). Factory presets never change these parameters.
- **Version hints.** The eight parameters use `ParameterID` version hint 2 (1.0's use 1). `KNOWN` (JUCE 8
  `juce_AudioProcessorParameter.h`, "Rationale"): the AU wrapper sorts parameters by version hint, then by ID
  hash, so the 1.0 parameters keep their indices and Logic's index-based automation still resolves. Verified in
  the `auval` listing at 1.1.0: the 13 1.0 parameters come first, in their 1.0 order.
- **Status.** Shipped in 1.1.0 and accepted by ear in Logic (listening checks L1–L6, 2026-12-06). Section 5b
  records what was built, the acceptance results, and every difference from the feature spec.

## 4. DSP spec (how it works)

### 4.1 Overview

A phase vocoder in **amplitude/frequency representation**. Both streams are analysed with the same STFT. Each bin's
amplitude and instantaneous frequency are mixed (eqs. A and F). Phases are rebuilt by integrating the mixed
frequencies, then synchronised across the bins of each spectral peak. Frames are resynthesised by inverse FFT and
overlap-add with Σw² normalisation.

- `KNOWN`: SuperVP's help defines cross mode as "S1 and S2 are calculated in amplitude/freq representation".
- `KNOWN`: IRCAM staff state the cross mode "works with amplitude frequency encoding of spectra. There are no
  spectral envelopes there."
- `MEASURED` **[v0.3]**: the identity preset is an exact pass-through (null −118 dB, unity gain), so the engine
  has no hidden processing (no normalisation, no randomisation, no envelope) in the default path.

### 4.2 Analysis **[v0.3]**

| Item | Spec | Confidence |
| --- | --- | --- |
| Window length N | `windowsize` samples | `KNOWN` |
| FFT size | smallest power of two ≥ N × 2^fftover (`-N`, `-Np`). **[v0.13]** The original caps this: at N = 8192 it will not go past 65536 points (§3.2, Q19) | `KNOWN`; cap `MEASURED` **[v0.13]** |
| Hop Ra | N / overlap; integer when it divides | `KNOWN`; non-integer case `UNKNOWN` (Q2) |
| Frame grid | centres on multiples of the hop from the stream start after reset | `MEASURED` (grid-offset fit on 061: offset 0; multiples of 64 close; others far) |
| Window type | **Hann** | `MEASURED` (Q1; model in the loop, §6 and `report.md`) |
| Synthesis window | Same as analysis window. "Choosing a synthesis window different from the analysis is no longer supported" (`-J`) | `KNOWN` |
| Overlap-add | y(n) = Σ_l w(n − c_l) y_l(n − c_l) / Σ_l w²(n − c_l) (Röbel DAFx-10 eq. 3) | `KNOWN`; exact identity `MEASURED` |
| Zero-phase alignment | Window centred at FFT origin (circular shift) so phase refers to the frame centre; "Frame times are always assigned to the center of the signal segment" | `KNOWN` (Analyse help) |
| Startup | "processing starts with the analysis window centered over the first sample" (`-U`); first frame after `reset` is synthesised with the analysis phases | `KNOWN` (CLI), `MEASURED` (first click exact) |

### 4.3 Per-bin amplitude and instantaneous frequency **[v0.3]**

For stream s ∈ {L, R}, bin k, frame u, with X_s(k,u) = A_s e^{jφ_s}:

- Amplitude: A_s(k,u) = |X_s(k,u)|.
- Instantaneous frequency by phase difference (Röbel DAFx-10 eqs. 4–6; Dolson 1986):

  Δφ = φ_s(k,u) − φ_s(k,u−1) − Ra·ω_k, wrapped to (−π, π]
  ω̂_s(k,u) = ω_k + Δφ / Ra, where ω_k = 2πk / N_fft

  `MEASURED`: this estimator, and only this one, reproduces the exact identity and the single-source cases
  (candidate "reassign" rejected: −30 dB on the identity, −4 dB on 003).
- **Per-peak propagation** (`INFERRED`, strong): every bin takes the frequency estimated at the *peak bin* of the
  spectral peak it belongs to, ω_s(k,u) = ω̂_s(kp(k), u). Evidence: with Y = 0.75, y = 0.25 (case 054) the output
  sits at 495.0 Hz = 0.75·440 + 0.25·660 exactly; a per-bin estimate of the 660 Hz sine's leakage inside the 440 Hz
  peak is aliased to 660 − sr/hop = 487.7 Hz (phase differences cannot resolve deviations beyond ±sr/(2·hop)) and
  would give 451.9 Hz. Adding the rule reduces the candidate error on 052/054 from 14–16 dB to 0.9–2 dB.
  Peak regions: between the magnitude minima around each local maximum (Röbel DAFx-03 eq. 4 uses the same
  partition).
- **Silent bins** (`INFERRED`): a bin with zero amplitude has no peak and contributes frequency 0 to eq. F. Case
  063 (sine | silence, Y = y = 0.5) is a single component at 392.3 Hz = wrapped(220); a per-bin estimate on zero
  phases (≡ 0 mod 2π/hop, bin-dependent parity) would split it. Candidate fit: −30 dB with the rule, −5 dB without.
- **[v0.4]** `MEASURED`: the rule needs *exact* zeros. With a −80 dB white floor under the clicks (387_L_S12) the
  identity is exact (−83 dB) and every click lands at window + hop; with −60 dB floors under the sine pair
  (389_L_S13, preset 3) the fit is −28 dB / 0.01 dB, as good as the clean sines. Real material never triggers it.

### 4.4 Mixing (the core equations)

`KNOWN`. From SuperVP's own help (`-G`):

```
Amp(SO) = X·Amp(S1) + x·Amp(S2) + q·(Amp(S1)·Amp(S2))^CE        (eq. A)
Fre(SO) = Y·Fre(S1) + y·Fre(S2)                                  (eq. F)
Defaults: X = 1, x = 0, Y = 1, y = 0, q = 0, CE = 0.5
```

- S1 = left stream (main track; uppercase options), S2 = right stream (modulating track; lowercase options).
- CE is set by `-cross_exp` on the command line and by `qexp` in Max (default 0.5, the geometric mean;
  "`-cross_exp 1` … as it was the case in all historical version of SuperVP").
- Applied per bin and per frame, so A_out(k,u) and ω_out(k,u) are computed from A_L, A_R, ω_L, ω_R at the same (k,u).
- `MEASURED` **[v0.3]** (Q10): the product term holds exactly; the fitted exponent equals `qexp` on all 12 S10
  cases (064–075) for e ∈ {0.25, 0.5, 0.75, 1}.
- `MEASURED` **[v0.3]** (Q5): **Fre is the absolute instantaneous frequency**, not a deviation from the bin centre.
  Case 061 (Y = 0.5, y = 0): output at 392.3 Hz = wrapped(220); a deviation model predicts 440. Case 062
  (Y = y = 1): 410.9 = wrapped(1100). Cases 052–054: wrapped(Y·440 + y·660) to 0.1 Hz.
- `MEASURED` **[v0.3]** (Q11): **energy stays in the amplitude source's bins.** The mixed frequency only advances
  those bins' phases, so a component can move by at most ±sr/(2·hop) and wraps beyond that (preset 3 on
  440 | 660 gives 487.7 Hz, not 660 Hz; every S01 case matches the wrapped prediction to 0.1 Hz). The S09 right
  stream (chord) and S07 (saw | pink) behave the same way (candidate fits −46 dB on 027).
- Bins where one stream is near silent: see §4.3 (silent → frequency 0). A *near*-silent stream (numerical
  sidelobes) gives numerically-determined frequencies; case 011 (white noise | sine, preset 3) fits only to
  2.4 dB because the sine's far sidelobes are at the float noise floor. Round-2 group L uses −60 dB floors to make
  this deterministic. `UNKNOWN` whether the engine applies an amplitude floor.

### 4.5 Phase reconstruction and synchronisation **[v0.3]**

Horizontal (frame-to-frame), standard and `MEASURED` exact:

  φ_out(k,u) = φ_out(k,u−1) + Ra · ω_out(k,u)

Vertical (across bins), SuperVP's "phase synchronisation" (`-P`, `-ps_fac`, `-cross_ps`; quotes in
`docs/research-notes.md` §3):

- `KNOWN`: on by default in cross mode ("When treatments like … -Gcross modules are selected, then phase
  synchronization is by default switched on"); transient preservation is "-P1", a superset of it.
- `KNOWN` (mechanism, from `-ps_fac`): synchronisation is **peak-centred**. Each spectral peak has a central
  (master) bin; neighbouring bins are "connected" to it when their own frequency estimate lies within
  `ps_fac × (mainlobe half-width)` of the master's (default 0.5 × 2 bins = ±1 bin for Hann). Connected bins get
  their phase from the master: identity phase locking (Laroche & Dolson 1999), φ_out(k) = φ_out(kp) + φ_ref(k) −
  φ_ref(kp). `MEASURED`: locking is required to match the renders with one frequency source (003, 027, 043:
  −30…−46 dB with it, −4…−5 dB without).
- `KNOWN` (cross mode, from `-cross_ps`, default 0.3, range 0–0.5): let r = max(Y, y)/(Y + y).
  1. The phase-sync information (peaks, connections, master phases φ_ref) is taken from the track with the larger
     frequency weight.
  2. If r < 1 − cross_ps (default r < 0.7) synchronisation is disabled.
  3. Otherwise connected bins are "disconnected as a function of their frequency distance to the master bin"
     as r falls (function `UNKNOWN`).
  4. Transient-driven synchronisation is scaled the same way.
  `MEASURED`: rule 2 at the tie r = 0.5 (case 062, Y = y = 1): no-locking candidate −30 dB / 0.09 dB,
  locking −19 dB / 4.5 dB. Rule 3 is what keeps cases 052/053/054 (r = 0.75, 0.5, 0.75) at 0.9–3.9 dB error.
- **[v0.4]** `MEASURED` (round-2 group H, S01 × r ∈ {0.5 … 1} × phasesync ∈ {0, 0.25, 0.5, 1}, cases 201–224):
  - at r = 0.5 all four `phasesync` values give the same output (synchronisation off); at r = 0.6, 0.7, 0.8, 0.9
    `phasesync 0` differs from the others, so the disable threshold 1 − cross_ps lies in (0.5, 0.6]: the external's
    internal cross_ps is in [0.4, 0.5), most plausibly the range maximum 0.5, i.e. synchronisation is only switched
    off for exact ties (`INFERRED`);
  - `phasesync` 0.25, 0.5 and 1 are identical at r = 0.6, 0.7, 0.9 and differ only slightly at r = 0.8
    (sidebands −39 vs −52 dB), consistent with the ps_fac mapping;
  - with synchronisation on, the identity-locking candidate fits r = 0.9 to 0.07 dB / −17 dB, r = 0.8 to 2 dB,
    r = 0.7 to 11 dB and r = 0.6 to 6 dB: the disconnection grows as r falls towards the threshold. The main
    output peak is always at wrapped(Y·440 + y·660) with the *true* 660 Hz (peak-region frequency), and the
    residual mismatch is in frame-rate sidebands, i.e. in which bins stay locked. Phase 3 fits the disconnection
    function on these 24 cases plus the S07/S11 counterparts (225–272) and the mirrored cases 273–274.
- **`phasesync` attribute** = `-ps_fac` (`INFERRED`, strong): same default (0.5 vs cross_ps 0.3), accepts 1.0
  (cross_ps is bounded to 0.5), value 0 switches synchronisation off even at r = 1 (transient preservation then
  fails: 149 vs 153), and values 0.25–1 give identical outputs on clicks and noise (131–137, 151–157), which is
  the documented "rather uncritical" character of ps_fac. Under this mapping cross_ps is fixed inside the external
  (presumably 0.3, `UNKNOWN`). Round-2 group H separates the two mappings.
- Which analysis phase is φ_ref in cross mode: the stronger track's (`KNOWN`, rule 1). With equal weights the
  engine's choice is `UNKNOWN` but moot when rule 2 disables synchronisation.

### 4.6 Transient preservation **[v0.3]**

Full method, from Röbel DAFx-03 / ICMC-03 (`KNOWN`) with SuperVP's shipped defaults (`KNOWN`, `Trans` help):

1. **Per-peak centre of gravity** (DAFx-03 eq. 4): for each peak between its surrounding magnitude minima
   [w_l, w_h],

   t_cg = Σ_{k∈[wl,wh]} (−∂φ/∂ω)(k) · A(k)² / Σ A(k)²,  with −∂φ/∂ω = Re{ X_hT(k) · conj(X_h(k)) } / |X_h(k)|²

   where X_hT uses the window multiplied by a time ramp with its origin at the frame centre (time reassignment,
   Auger & Flandrin). t_cg > 0: energy to the right of the centre (an attack entering the window).
2. **Thresholds**: Ce = the COG of a linear ramp "just starting at the left side of the analysis window"
   (window-dependent; 4.4 % of the window in ICMC-03's setup). Cs = K·Ce with K = `-td_thresh` default **1.4**
   ("required to be above 1 … 1.2–2.5 is usually reasonable").
3. **Pre-attack frames** (COG > Ce): "reuse the frequency and amplitude values estimated in the same bin in the
   previous frame" for that peak's bins.
4. **Band statistics** (DAFx-03 eqs. 5–8): spectrum split into bands of equal width (`-td_nument` default 10
   stationary mainlobes, plus wider bands up to the full `-td_band`, default 0–sr/2); per band, a binomial model
   of the number of peaks with COG > Cs over a history of F_h frames (one window's worth: F_h = overlap) versus the
   last F_c frames (2 in the paper; `UNKNOWN` in SuperVP); N = band width / peak width × frames. An attack is
   detected when p_c > p_h with confidence G = `-td_G` default **2.5** (paper: G = 2 "reasonable").
5. **Transient set**: from detection until the attack ends, all peaks with COG > Cs are collected into a
   non-contracting set. The attack ends when the energy of the bins with COG > Ce in the current frame falls below
   half the energy of the set; then the phases of **all bins in the set are reinitialised** from the analysis in the
   same frame ("no attack disintegration"), and phase-vocoder processing restarts next frame.
6. **Amplitude compensation**: the reinitialised bins are boosted ("50 %" in the paper; since SuperVP 2.94.9 "the
   amplitude restart compensation is controlled automatically taking into account the oversampling or framestep",
   `-td_ampfac` default 1 multiplies it). Value vs overlap `UNKNOWN` (round-2 group I).
7. **Minimum interval / amplitude / energy filters** (`-td_minoff`, `-td_mina`, `-td_minren`): default **0** (off).
   `-td_int` default 5: a transient peak must have "signal duration below the duration of the analysis window".
8. **Look-ahead and delay** (`MEASURED`, **[v0.4]**): transients on adds window/8 + 1 samples of delay for
   power-of-two windows at every overlap (§3.4); every click then lands at the same delay (offsets 0/+1 on all
   clicks of 295–305) with amplitude ratios 0.6–1.1 that depend on where the click falls on the frame grid
   (the amplitude restart compensation). The round-1 ratios 0.34–0.45 on 133 were the same effect measured at
   the +1 position; Phase 3 fits the restart factor on these clicks.
9. **Which stream's transients count in cross mode** (**[v0.4]**, `MEASURED`): right-stream clicks are
   preserved exactly when the right stream is the frequency (sync) track: preset 2 gives attack share 1.00 with
   transients on versus 0.42 off (308 vs 307). With preset 4 (right amplitudes, left frequencies) they are not
   preserved (0.59 vs 0.53, 310 vs 309), yet the output still changes with the switch (−9.5 dB difference), and on
   S09 preset 3 (burst amplitudes from the left, chord frequencies from the right) the switch changes the output
   by −2.5 dB while on S07 preset 3 it changes nothing (−33 dB). `INFERRED`: detection runs on the amplitude
   path (or both tracks), and reinitialised phases come from the sync track, so an attack is only reproduced when
   the sync track carries it. Phase 3 tests this reading on 307–316.
10. **Default off** (`KNOWN`: "Transient preservation is never switched on by default!"; `MEASURED`: `transients
    off` at load, Q9).

### 4.7 Synthesis and gain

- Y(k,u) = A_out e^{jφ_out}. Inverse FFT, window, overlap-add with Σw² normalisation (§4.2).
- `MEASURED` **[v0.3]** (Q4): identity gain is **0.00 dB** at 1024/0/4 on sines, noise and sawtooth, and the first
  click after reset has amplitude ratio 1.00 at every configuration (088–126), so the gain is unity for all window
  settings. No normalisation (`-norm` default 0; `-nn` "no normalization is the default behavior").
- No output limiter (`DECISION`). The q term can boost level, as in the original.

### 4.8 Parameter smoothing

AudioSculpt cross-synthesis accepts time-varying parameter files (`time X x Y y q` per line; `-cross_exp` also
accepts a break-point function), so per-frame parameter changes are part of the original design. The plugin
updates X, x, Y, y, q, e once per hop, linearly interpolated from the host's automation (`DECISION`).

### 4.9 Silence and the frozen synthesis phase **[v0.3]** (`MEASURED`)

Identity renders of isolated clicks (017, 128–136) reproduce the first click after `reset` exactly (two samples,
amplitude ratio 1.00, at window + hop), but each later click lands displaced by up to ±520 samples with an
amplitude reduced by the window's self-correlation at that displacement. The displacements obey
Δ_k ≡ Δ_{k−1} + (p_{k−1} mod hop) (mod hop), p = click position, fitted to within ±2 samples on all 12 clicks.
This is what happens if, while a bin's output amplitude is zero, its **synthesis phase is not advanced** while its
stored analysis phase becomes the zero bin's phase (0): the next non-silent frame inherits a stale linear phase,
i.e. a time shift. The same rule scrambles the decaying noise bursts of S09 (identity null −2.7 dB, 168) while
stationary material is exact.

- Phase 3 reproduces the rule (`DECISION`), because the harness acceptance tests contain digital silence; it is
  inaudible on real material.
- **[v0.4]** `MEASURED`: exact zero. A −80 dB floor restores the exact identity (387_L_S12, −83 dB).
- **[v0.12] Re-assessed: a real robustness gap, but not the blocker v0.11 claimed, because the original shares
  the pathology.** `KNOWN` (Paul, 2026-11-19): his Max for Live device using supervp.cross~ requires a
  `noise~ → *~ 0.000001` (−120 dBFS) floor summed into all four inlets to avoid "various strange artefacts",
  i.e. **the external also misbehaves on exact digital silence**. The project's own Phase 2/3 data already
  showed this and the connection was missed: the identical click stimulus scores −0.2 dB engine-vs-external
  over exact silence (`017_A_S06`) and **−83.1 dB over a −80 dB noise floor** (`387_L_S12`), with the spectral
  error going 29.48 → 0.00 dB. `MEASURED` 2026-11-19: any noise floor at all removes the engine's failure —
  at 1e-8 (−160 dBFS) the identity is already back to −251 dB, and at Paul's 1e-6 it is −258 dB. The trigger
  is strictly *exactly-zero* samples. So the exact-zero regime is one that neither implementation handles, is
  trivially avoidable, and is already avoided in production. Fixing the engine properly is still worthwhile (a
  plugin should not depend on its input being dithered) but it ranks below Q12, and a fix that made the engine
  robust where the external is not would be a deliberate *departure* from the original rather than a closer
  match. The original v0.11 measurements follow.
- **[v0.11] On real material the rule destroys the identity.**
  `MEASURED` on 49 s of Paul's own A/B material (`AB Tests` run 1, 2026-11-18): the identity preset is exact
  to −242 dB up to the first exact-zero run (sample 2662) and never recovers after it — whole-file null
  −0.3 dB, with a 2–4 dB level deficit. The external does not do this; it tracked the input within 0.3 dB.
  Turning **both** `silent_freeze` and `silent_freq_zero` off restores an exact identity (−247 dB); either one
  alone still breaks it. A full corpus sweep with both off *improves* the medians (single frequency source
  median td −34.4 → −37.3 dB; transients on −12.1 → −15.8 dB) while making the worst synthetic
  digital-silence cases worse (worst mr60 51 → 84 dB). So the rules as fitted are overfitted to the synthetic
  click/silence cases (017_A_S06, 063_C_S02) at the cost of any real material containing silence — which is
  most real material. A proper fix probably reinitialises the synthesis phase from the analysis after a silent
  frame rather than freezing a stale phase, but that is Phase 3 modelling work and is left for a Fable review
  (CLAUDE.md's Phase 7 row). Nothing was changed in the engine for this.

## 5. Audio Unit spec (Logic Pro) **[v0.7]**

| Item | Spec |
| --- | --- |
| Framework | JUCE 8 (free Starter tier; personal use), CMake build (`FetchContent`, pinned to 8.0.17-security), Xcode toolchain |
| Format | AU v2 `.component`, type `aufx` (effect). Standalone app for debugging |
| Product identity | **[v1.0]** Product name **"Spectral Morph"**; company/developer "Paul Jebanasam"; bundle ID `com.pauljebanasam.spectralmorph`; manufacturer code `Pjeb`, plugin code `Spmo`; version **1.0.0**, set once in `plugin/CMakeLists.txt` (`project(... VERSION)`, passed to `juce_add_plugin`) and shown in the UI next to the title via `JucePlugin_VersionString`. Renamed from "Crosswave" (code `Xwav`) at 1.0; the AU is a new identity, so a Logic project saved with the old plugin will not find it (no IRCAM or SuperVP names, section 2 rule 4). **[v1.1]** Version **1.1.0** (2026-12-05); manufacturer and plugin codes unchanged (`Pjeb`/`Spmo`), so Logic sessions saved with 1.0 find 1.1 |
| Buses | **[v0.7]** Main: stereo in → stereo out, fixed (not mono — see below). Sidechain: stereo input bus named "Sidechain" (JUCE `withInput("Sidechain", stereo, true)`), may be disabled |
| Logic sidechain quirks | Older Logic versions passed the main input as the sidechain when the menu was "None". Treat a bit-identical main/sidechain buffer as "no sidechain": feed silence to the engine's right stream for that block (`MEASURED` correct behaviour via `processor_test`, section 5a) |
| Latency | `setLatencySamples(window + hop [+ window/8 + 1 with transients])` (spec 3.4), updated whenever the window/fftover/overlap/transients parameters change, via the background-thread reinit below |
| Non-automatable parameter changes | **[v0.7]** `processBlock` never allocates, locks or does file I/O. A background `juce::Thread` builds a whole new engine pair off the audio thread when window size, FFT oversampling, overlap or transients change; the audio thread crossfades into it over ~50 ms via an atomic pointer handoff (no lock on the audio thread). **[v1.1] Superseded in part:** the crossfade now starts only after a warm-up (next row); and 1.0 in fact rebuilt the engine *twice* per change, now once (notes below) |
| Engine transition **[v1.1]** | Warm up, then fade (`docs/features/dry-wet-envelope.md` §6). When a new set is picked up, the old set stays audible while the new one runs for W = L_new + window_new samples (its L_new samples of silence, then one window so every faded-in frame lies after the handoff); then g ramps 0 → 1 over 50 ms. The dry taps cross over with the same g, sample for sample. Two sets run for W + 50 ms, at most ≈ 0.5 s at 44.1 kHz. `MEASURED` (T5): 1.0 instead faded into 159 ms of exact silence at 1024 → 8192 / overlap 8 and then started abruptly |
| Bypass **[v1.1]** | Latency-compensated. `processBlockBypassed` outputs the dry main signal delayed by exactly L (unshaped, unity gain; two-tap blended during a transition), ramping over 20 ms on each switch; engines, dry ring and envelope follower keep running, so un-bypassing is seamless. No bypass parameter is declared: `KNOWN` from the JUCE 8.0.17 AU wrapper source, which calls `processBlockBypassed` for the host's `kAudioUnitProperty_BypassEffect` only when `getBypassParameter()` is `nullptr` (`PROVENANCE.md`). Whether Logic's bypass button uses that route was listening check L4: **confirmed** (`KNOWN`, Paul, 2026-12-06: a bypassed instance cancels against a polarity-inverted copy at window 8192, section 5b.2) |
| DSP thread | No allocation, locks or file I/O in `processBlock`. FFT via Apple Accelerate (vDSP), inherited from `engine/` |
| State | All parameters saved with the Logic project (`AudioProcessorValueTreeState`, XML-serialised) |
| Install | `~/Library/Audio/Plug-Ins/Components/` (automatic via `COPY_PLUGIN_AFTER_BUILD`); ad-hoc code signing is enough for personal use |
| Validation | `auval -v aufx Spmo Pjeb` passes (`MEASURED`, 2026-11-19 at 1.0.0 under the new identity; previously `Xwav`, 2026-11-16, zero warnings). Paul has loaded and listened to the plugin in Logic. **[v1.1]** Passes at 1.1.0 (`MEASURED`, 2026-12-05): 21 global parameters, all PASS, no warnings. Paul's listening checks L1–L6 in Logic all passed (2026-12-06, section 5b.2) |

Notes:

- **[v0.7]** `MEASURED`: allowing a mono main bus alongside the sidechain bus made `auval` **fail** ("mismatch
  between reported channel layouts and reported numChannels") — JUCE's AU wrapper could not emit one consistent
  `AUChannelInfo`/channel-layout-tag list for a main bus whose channel count varies while an aux/sidechain bus is
  also declared. The plugin therefore requires a stereo main bus; spec 3.2's parenthetical mono support is
  dropped until this is resolved (`DECISION`, `PROVENANCE.md`). Mono tracks in Logic are handled by Logic's own
  channel conversion on the main bus, as for any stereo-only plugin.
- **[v0.8]** `DECISION` (supersedes the v0.7 deferral): Amp Balance and Freq Balance are real automatable
  parameters (`ampBalanceId`/`freqBalanceId`, range 0-1, default 0), implemented as a one-way push-through —
  moving Amp Balance sets Amp Left = 1-b and Amp Right = b (and similarly Freq Balance → Freq Left/Right) via
  an `AudioProcessorValueTreeState::Listener` callback. They do **not** read back from the four underlying
  parameters, so direct automation of Amp/Freq Left/Right does not fight with the balance knobs, matching how
  the original help patch's "balance" message is itself a one-shot macro rather than persistent state.
- **[v0.8]** `MEASURED`: a parameter that changes other parameters' values as a side effect must be flagged
  `AudioParameterFloatAttributes().withMeta(true)` or `auval` fails ("Parameter values are different since
  last set"). Found while implementing the balance macros above; fixed by flagging both as meta parameters.
- **[v1.1]** *Latency reporting during a transition* (`docs/features/dry-wet-envelope.md` §6.4, left as is): the
  new latency is still posted to the host at handoff, up to about 0.5 s before the audio actually switches to
  it. Logic only applies latency changes at transport start, so this has no practical effect there.
- **[v1.1]** `MEASURED` 1.0 defects found while testing the transition, fixed in 1.1 (`DECISION`, Paul,
  2026-12-05; `PROVENANCE.md`): (a) `processBlock` re-posted the reinit request on every block until the fade
  ended, so every change built and handed over a second identical engine set; requests are now posted only
  when the config differs from the last one requested. (b) The latency update was posted with
  `MessageManager::callAsync([this, …])`, which could run after the processor was destroyed; it now goes
  through `juce::AsyncUpdater`, which is cancelled on destruction. Also: a retired engine set is never deleted on
  the audio thread (parked and retried if the background thread's slots are full), and the per-block input-copy
  allocation is gone.
- **[v1.1]** State loading: a parameter missing from the loaded state is set to its default.
  `AudioProcessorValueTreeState::replaceState` alone leaves it at its current value (`KNOWN`, JUCE source), so
  recalling a 1.0 setting into an instance with a dry fader up would have left it up.

## 5a. Phase 5 verification **[v0.7]**

`plugin/tests/processor_test.cpp` drives `CrossSynthAudioProcessor::processBlock` directly (no CoreAudio), at
44.1 kHz / 512-sample blocks:

| Check | Result |
| --- | --- |
| Bus channel counts | 4 input channels (2 main + 2 sidechain), 2 output, as expected |
| Latency | 1280 samples at the default 1024/0/4 configuration, matching `crossvp::Engine::latency()` |
| Identity preset through the full bus-to-engine path | residual ≈ −285 dB |
| Sidechain-duplicate quirk (Amp Right = 1, sidechain bit-identical to main) | residual ≈ −285 dB (does not self-modulate) |
| Parameter state save/restore | exact round trip |
| Live window-size change (1024 → 2048) | no non-finite samples; latency updates to 2560 after the crossfade |
| Amp/Freq Balance push-through | Amp Balance 0.3 → Amp Left 0.7, Amp Right 0.3; Freq Balance 0.6 → Freq Left 0.4, Freq Right 0.6 |
| All 8 presets (section 3.3) | each sets exactly the table's X/Y/x/y/q/e/phasesync; none touches window size |

`auval -v aufx Xwav Pjeb` reports `AU VALIDATION SUCCEEDED` with no warnings.

**[v1.1]** Tests of the output mixer, bypass and engine transition (`docs/features/dry-wet-envelope.md` §10), all
`MEASURED` 2026-12-05 at 44.1 kHz; `processor_test` unless stated:

| Check | Result |
| --- | --- |
| T1 Defaults bit-identical | `memcmp`-equal to `crossvp::Engine` run directly (one per channel) on stereo noise with different sidechain noise, presets 1 and 3, 60 000 samples. Also: the default `offline_render` output (preset 3, 2048/0/8) is byte-identical to the 1.0 binary's |
| T2 Alignment matrix (`mix_alignment_test`, 126 s) | 476 configurations (17 windows × 7 overlaps × transients off/on × preset 1 vs dry main / preset 2 vs dry sidechain, fftover 0). Transients off: all 238 null to ≤ −245.4 dB. Transients on: 114 null to ≤ −245.6 dB; in 124 transient preservation makes the identity inexact (−44.4 to −7.9 dB) and the cross-correlation peak is at **lag 0 in every one** (peak r ≥ 0.910). No non-zero lag anywhere |
| T3 Envelope follower (`envelope_test`, no JUCE) | Step responses after round(τ·fs) samples at 44.1/48/96 kHz: attack 0.6313–0.6330 (1–100 ms), release 0.6321 (10–2000 ms), all within 0.632 ± 0.002; discrete form exact to 2.2 × 10⁻¹⁶ incl. 0.1 ms; amplitude 4.0 → G = 1 exactly; Link 0 % keeps an undriven channel at exactly 0; Link 100 % gives identical gains = min(max(e_L, e_R), 1); Link 50 % the midpoint. Processor level, shape off: output `memcmp`-equal to the input delayed by L |
| T4 Per-channel shaping | Link 0 %: R output exactly 0 from 9.98 ms after Shape is switched on (10 ms ramp) to the end; L output −30.3 dB RMS, every sample non-zero. Link 100 %: L and R `memcmp`-equal (−30.5 dB RMS) |
| T5 Engine transition (1024 → 8192, overlap 8, noise) | **1.0 logic, run (a):** 7011 samples (159.0 ms) of exact silence from handoff+2205 (= L_new − 50 ms), worst 10 ms window −300 dB re steady state. **1.1:** worst 10 ms window −3.2 dB in both (a) wet identity and (b) dry main, at the crossfade midpoint; (a) vs (b) residual −236.6 dB through the whole transition; exactly one handoff per change; with transients on (informational) −3.6 dB |
| T6 Bypass | Steady bypass `memcmp`-equal to the input delayed by L (2048/4.5/transients on, preset 5, every mixer setting moved); switching ramp 19.98 ms each way; toggling at window 1024 and 8192: worst 10 ms window −0.67 / −0.68 dB, output after un-bypass vs delayed input −218.9 / −233.5 dB |
| T7 1.0 session load | State containing only the 1.0 parameters, loaded into an instance whose new parameters had all been moved: all eight back at their defaults, output `memcmp`-equal to T1's |
| Editor | 720 × 600; no control outside the window or overlapping another; the 1.0 controls unmoved; all eight new controls attached in both directions; the faders read `-inf dB` at the bottom |
| Oversized host block | A 20 000-sample block (processed in chunks of `maxBlockSize_`) gives output bit-identical to 512-sample blocks |

## 5b. Version 1.1.0: implementation record **[v1.1]**

Spectral Morph 1.1.0 was built on 2026-12-05 on the branch `feature/dry-wet-envelope`, from the approved
feature spec `docs/features/dry-wet-envelope.md`. Paul accepted it on 2026-12-06 after listening checks L1–L6
in Logic. This section records what shipped, how it was accepted, and where the result differs from the plan.
The feature spec is left as it was approved, so read it together with this section.

### 5b.1 What 1.1.0 adds

- **Output mixer.** Wet, Dry Main and Dry Sidechain level faders, −∞ to +6 dB. Both dry signals are read from
  one shared delay line at exactly the active engine set's latency, so they stay sample-aligned with the wet
  signal at every setting. No latency is added. The dry sidechain is the filtered sidechain that the engine
  receives (section 5, "Logic sidechain quirks").
- **Envelope shaping.** A Shape switch per dry signal multiplies it by an envelope that follows the wet
  signal, measured before the Wet fader. The envelope is per channel, with Attack, Release and Link controls
  (section 3.5).
- **Latency-compensated bypass.** The host's bypass outputs the input delayed by exactly L, with a 20 ms ramp.
  The engines keep running, so un-bypassing is seamless.
- **Warm-up-then-fade engine transition.** A window-settings change no longer fades into silence (section 5,
  "Engine transition").
- **Real-time and robustness fixes to 1.0 code:**
  - one engine rebuild per change instead of two;
  - no use-after-free from the latency post;
  - no allocation or `delete` on the audio thread;
  - host blocks of any size are processed in chunks;
  - a parameter missing from a loaded state is set to its default.
- **Unchanged:** `engine/`, `model/` and `model/golden/`. The default output is bit-identical to 1.0, as is
  the reported latency, and the 1.0 parameters keep their AU indices.

### 5b.2 Acceptance

- **Automated tests T1–T9:** all pass. The numbers are in section 5a and `PROVENANCE.md`.
- **Final check from a clean build:**
  - `golden_test` output is byte-identical to the pre-change baseline;
  - `cpu_bench`'s worst case is 41.53 % against 41.45 % before;
  - `auval` passes with 21 parameters.
- **Listening checks (`KNOWN`, Paul, 2026-12-06): all six passed in Logic.**

| # | Check (feature spec §13) | What it settled |
| --- | --- | --- |
| L1 | Drum loop on main, pad on the sidechain, Dry Sidechain shaped, Wet −∞ | Per-channel shaping and Link behave as designed on real material |
| L2 | Attack and Release swept, including Release near 10 ms on bass-heavy material | The 10 ms release floor (feature spec §4.3, previously `INFERRED`) is acceptable by ear |
| L3 | Dry Main at 0 dB with Wet brought in, at windows 1024 and 8192 | No flamming or comb filtering: the alignment measured in T2 holds in the host |
| L4 | Bypass at window 8192 against a polarity-inverted copy | The copies cancel, so **Logic's bypass button uses the `processBlockBypassed` route**. This settles the second half of feature spec §7's `UNKNOWN` |
| L5 | Window size changed during playback with the dry signals up | A smooth change, with no dropout or click |
| L6 | A session saved with 1.0 | Sounds as before |

### 5b.3 Differences between the feature spec and the implementation

Everything not listed here was built as the feature spec says. That includes:

- the parameter table, its ranges, defaults and smoothing;
- the follower equations and the τ convention;
- the alignment rule;
- the ring size, and writing each chunk before any tap is read;
- the warm-up formula;
- the bypass behaviour;
- the editor layout (720 × 600, with the 1.0 controls unmoved);
- the `offline_render` flags;
- the documentation updates in §11.

Each difference below has a `PROVENANCE.md` row dated 2026-12-05.

**Corrections to the plan:**

| Feature spec said | What was found or built | Tag |
| --- | --- | --- |
| §7: read `modules/juce_audio_plugin_client/AU/juce_AU_Wrapper.mm` | That file does not exist in JUCE 8.0.17. The AU wrapper is `juce_audio_plugin_client_AU_1.mm`. It also calls `Reset`, and so `AudioProcessor::reset()`, when bypass is switched **on**, although its own comment says "off". The plugin does not override `reset()`, so engine state survives bypass | `KNOWN` (JUCE source) |
| §5.1: it is `UNKNOWN` whether the reported latency is the true delay at fractional overlaps, non-power-of-two windows and with transients on | It is, at every setting: lag 0 in all 476 T2 configurations. No offset was needed, and none was added | `MEASURED` (T2) |
| §6.1: the transition gap was `INFERRED` | Confirmed on the unmodified 1.0 logic: 159.0 ms of exact silence, then an abrupt start | `MEASURED` (T5(a)) |
| §6.4: the latency is posted at handoff "(`run()`, `callAsync`)" | Same timing, but now posted through `juce::AsyncUpdater`. The 1.0 `callAsync([this, …])` could run on a destroyed processor (fix B below) | `DECISION` (Paul) |
| §6.2: "no new handoff is picked up until [the fade] ends, as now" | It also waits while a retired engine set is parked (next table) | `DECISION` (Paul) |
| §3: Attack and Release "log-skewed" | A true logarithmic mapping (equal ratios per unit of travel), not JUCE's power-law skew | `DECISION` |

**Additions beyond the plan:**

| Addition | Why | Tag |
| --- | --- | --- |
| **Fix A:** a reinit request is posted only when the parameters differ from the last config requested | 1.0 compared against `current_`, which changes only when the fade ends, so it re-posted on every block, and every change built and handed over a second identical engine set. With warm-up this would have caused a second transition | `MEASURED` defect; `DECISION` (Paul) |
| **Fix B:** latency posted via `juce::AsyncUpdater`, cancelled in the destructor | 1.0's queued `callAsync` from a destroyed processor reached the next processor at the same address. In a host, removing the plugin within about 0.5 s of a window change was a use-after-free | `MEASURED` defect; `DECISION` (Paul) |
| A retired engine set is never deleted on the audio thread. When every garbage slot is full, it is parked and retried on the next chunk | 1.0 deleted it directly in that case, which breaks the real-time rules | `DECISION` (Paul) |
| `setStateInformation` sets any parameter missing from the incoming state to its default before `replaceState` | `replaceState` alone keeps the current value. A 1.0 preset recalled into an instance with a dry fader up would have left it up. T7 only asked for a fresh instance | `KNOWN` (JUCE source); `DECISION` (Paul) |
| Exact-gain modes: a steady gain of exactly 0 skips its term, and exactly 1 skips its multiply, everywhere rather than only on the defaults fast path. Steady bypass has its own bit-exact path | Needed for T3's shape-off case and T6's steady bypass to be `memcmp`-equal, not only T1 | `DECISION` (accepted by Paul) |
| The follower, and the Shape and Link ramps, keep running on the fast path and in steady bypass | Raising a dry fader, or un-bypassing, then starts from the current envelope and does not jump | `DECISION` (accepted by Paul) |
| The first callback after `prepareToPlay` takes its bypass state without a ramp | The bypass state is unknown in `prepareToPlay`, because it depends on which callback the host makes. This keeps "nothing ramps at start-up" | `DECISION` |
| `getNumEngineHandoffs()`, a diagnostic counter read only by the tests | Lets the tests check that a change causes exactly one re-initialisation | `DECISION` |
| `offline_render` exits with code 2 on an out-of-range mixer value | Fails loudly on a mistyped flag | `DECISION` |
| More tests: an oversized host block, the parameter conventions, the editor layout, a stale latency update, handoff counts, transients-on T5, and the T5 (a) vs (b) residual | They cover the fixes above and the new UI | — |

**Interpretations of the test plan:**

- **Goal 2 (bit-identity) is read as steady state.** By design of §6, the output across a window change now
  differs from 1.0, which faded into silence there.
- **T3 at τ = 0.1 ms:** τ·fs is only 4–10 whole samples there, so the ±0.002 step check is not meaningful.
  The exact discrete form is checked instead. The ±0.002 check runs where τ·fs ≥ 40.
- **T4 uses different noise for main and sidechain.** If they were the same, the duplicate-sidechain check
  (section 5) would silence the sidechain.
- **T2 runs as its own executable, `mix_alignment_test`,** because it takes about 127 s. §10 allows this. With
  transients on, 124 of the 238 cells are not an exact identity (−44 to −8 dB). This is 1.0 engine behaviour on
  white noise and not a misalignment.

### 5b.4 Left open at 1.1.0

From the feature spec's §12 (deferred):

- an impose mode;
- envelope look-ahead;
- a shape-depth control;
- reporting the latency when the fade completes;
- separate envelopes per dry signal.

Pre-existing in 1.0, found during this work and not fixed:

- `run()` reads `numChannels_` and `maxBlockSize_` without synchronisation. A build in flight across a
  `prepareToPlay` that raises the block size above 8192 could hand over engines sized for the old block.
- The balance macros can call `setValueNotifyingHost` on the audio thread when the host automates them.

### 5b.5 Notes for further development

The 1.1 design depends on these rules. Keep them, or change them knowingly:

- **Bit-identity at defaults.** Any change to the mixer must keep T1 `memcmp`-equal. Never multiply by 1 or
  add 0 on a path that has to be exact. Use the `GainMode` shortcuts in `mixChunk`.
- **Never compensate a lag.** The dry taps read the ring at the engine set's own `latency()`. If an engine
  change moves the latency, `mix_alignment_test` has to show lag 0 again. A non-zero lag means the engine is
  wrong (feature spec §5.2, item 6).
- **New parameters take the next `ParameterID` version hint** (3 for whatever comes after 1.1). This keeps
  existing AU indices, and so Logic's automation, stable. `setStateInformation` already defaults any parameter
  that an older state lacks.
- **The audio path never allocates, frees, locks or touches the message thread.** Engine sets are retired
  through the garbage slots, and host notifications go through `juce::AsyncUpdater`.
- **Where things are:**
  - `plugin/source/PluginProcessor.cpp`: `processInternal` → `processChunk` (transition, ring write, engines)
    → `mixChunk` (follower, shaping, faders, bypass);
  - `plugin/source/EnvelopeFollower.h`: the follower, with no JUCE dependency;
  - `plugin/source/Params.h`: parameters;
  - `plugin/source/PluginEditor.cpp`: the Mix section, at the bottom of the window;
  - tests in `plugin/tests/` (`processor_test`, `mix_alignment_test`, `envelope_test`, shared `test_helpers.h`).

## 6. Verification and acceptance **[v0.3, v0.9]**

Thresholds set from what the original itself achieves in round 1. Status column added in Phase 7 (`VERIFIED`:
measured and meets the threshold; `PARTIAL`: measured, falls short in a specific documented way; `OPEN`: known
not to meet the threshold, tracked elsewhere; `PENDING PAUL`: cannot be measured from this session).

| # | Criterion | Status **[v0.9]** |
| --- | --- | --- |
| 1 | **Identity:** preset 1 output, aligned by window + hop, nulls against the input to −80 dB on stationary material (original: −80 dB white noise, −113 dB saw, −118 dB sine). | `VERIFIED`. Through the full AU bus path (`plugin/tests/processor_test.cpp`): −285 dB. |
| 2 | **Model fit (single frequency source, Y·y = 0):** nulls against the render to −30 dB time-domain residual and ≤ 0.1 dB multi-resolution spectral error. | `VERIFIED`. `model/fit_report.md`: median −34.4 dB / 0.02 dB (mr40) over 207 cases. |
| 3 | **Model fit (mixed sources, Y·y > 0):** ≤ 0.5 dB multi-resolution spectral error on 052–054, 062 and the round-2 group H cases. | `OPEN`, tracked as Q12. `model/fit_report.md`: median 3.21 dB (mr40) over 73 cases — main lines land correctly but secondary lines (the `-cross_ps` disconnection function) do not. Does not block Phase 4/5/6: it only affects the locking mask, already isolated in `model/crossvp.py` / `engine/src/Vocoder.cpp`. |
| 4 | **Frequency mixing:** sine-pair cases put output peaks within 0.5 Hz of the original's. | `VERIFIED` (Phase 2b): every S01 case in both rounds matches the wrapped prediction to 0.1 Hz. |
| 5 | **Transients:** S06 clicks land at one delay with amplitude ratio within 0.1 of the original's; attack-sharpness on S09 within 20 % of the original's. | `VERIFIED` with noted exceptions. `model/fit_report.md`, "transients on": median 0.12 dB (mr40) over 63 cases; the worst cases (31–31 dB) are the two round-2 pink-noise identity renders at window 512, where the detector false-triggers on noise (`model/README.md`, "Open items"). |
| 6 | **Silence rule:** click displacement sequence on S06 (preset 1, transients off) within ±4 samples of the original. | **[v0.12] `FAILING` on exact-zero input, `VERIFIED` with any dither.** With a −80 dB noise floor the same stimulus agrees to −83.1 dB (`387_L_S12`), and supervp.cross~ itself needs such a floor in production (section 4.9), so this criterion only fails in a regime neither implementation supports. **[v0.11] `FAILING` — reopened.** The A/B run on real 49 s material showed this is not a narrow synthetic edge case after all: any exact-zero run long enough to fill an analysis window permanently corrupts the phase afterwards, so even the identity preset stops nulling (−0.3 dB instead of −242 dB) on ordinary material with silent passages. See section 4.9 for the measurements and the corpus trade-off. The v0.9 decision to accept it was taken on the belief that it only affected isolated clicks after digital silence; that belief was wrong. Earlier v0.9 note follows. `PARTIAL`, accepted **[v0.9]**. Measured directly against `harness/renders/017_A_S06.aif` (12 clicks, 4 Hz, pink-noise sidechain): clicks 1–2 match within 1 sample, clicks 3–4 within 4 samples (meets the target), clicks 5–7 within 6–9 samples (slightly over), clicks 8–12 diverge by 239–245 samples — a different regime the frozen-phase recurrence does not explain. The C++ engine reproduces the Python model's behaviour here to −239.5 dB, so this is a Phase 3 modelling gap, not a Phase 4 porting bug. Inaudible on material without true digital silence between transients; Paul decided (2026-11-17) to leave this documented rather than have Fable root-cause it now, since his own listening test on real material already passed. Revisit only if a future render or listening session surfaces an audible symptom. |
| 7 | **Listening:** Paul cannot reliably pick the original in a blind ABX on 10 musical pairs (cello, voice, drums, synth). | `PENDING PAUL`. Paul's own informal listen on familiar material ("sounds great", 2026-11-17) is a positive sign but is not a structured comparison. **[v0.10]** Paul chose a sighted A/B over a blind ABX for this phase, to judge whether the initial development phase is complete and to inform a development roadmap. `AB Tests/` implements it: one Max patch records supervp.cross~ for all 8 presets, `ab_render.py` renders the engine side and puts both on one timeline, and `ab_report.md` gives per-preset offset/residual/level. Validated end-to-end against the real external's own Phase 2 renders (`AB Tests/reference_report.md`). Paul supplies the input pairs and does the listening. **[v0.13] First full run on real material
(49 s, window 8192 / fftover 3 / overlap 8, 9-row parameter matrix, no dither):** the result splits cleanly in
two, and the split is along exactly the line the earlier phases predicted.

| Rows | What they are | Residual | Spectral error | Verdict |
| --- | --- | --- | --- | --- |
| 1, 7 | one frequency source (Y = 1, y = 0), amplitudes mixed | **−79.6 dB**, offset 0 | **0.00 dB** | the engine reproduces the original |
| 6 | the same, transients on | −12.3 dB after a +960 shift | 0.58 dB | close, but the delay differs (Q20) |
| 2, 3, 4, 5 | both streams supply frequencies (y > 0) | ~0 dB (decorrelated) | **5.3–5.7 dB** | Q12: genuinely different |
| 8, 9 | phase sync, frequencies 0.8 / 0.2 | ~0 dB (decorrelated) | **7.4 dB** | worst case; see below |

- Rows 1 and 7 are the headline: at a window never previously tested, with real musical material rather than
  synthetic stimuli, the engine and the original agree to −79.6 dB with identical magnitude spectra. The whole
  single-frequency-source path — analysis, amplitude mixing (eq. A), frequency propagation, peak-region phase
  synchronisation, overlap-add, latency — is right.
- Rows 2–5 quantify Q12 on real material for the first time: a 5.3–5.7 dB median spectral error, and waveforms
  with no correlation at all. The previous estimate came from synthetic tones (−38 dB residual, median 3.2 dB
  mr40). This confirms Q12 as the top open modelling item and sizes it.
- Rows 8 and 9 isolate the Phase Sync gap and show it is bigger than a phase detail. The engine's output is
  **bit-identical** between the two rows (it uses `phasesync` only as a transient gate), while the original's
  differs by **10.0 dB in level**: it produces −35.7 dB RMS at phasesync 0 and −25.6 dB at 0.5, where the
  engine sits at −24.1 dB in both. So at phasesync 0 the original is 11.6 dB quieter than the engine. Phase
  synchronisation evidently changes how much energy survives the overlap-add, not just where the phases sit.
  **[v1.0] Cause identified (`MEASURED`, model experiment 2026-11-19):** the fitted `lock_at_ps0=True` keeps the
  radius-1 peak set phase-locked even at phasesync 0, so no cancellation occurs. With `lock_at_ps0=False` the
  model reproduces the original's behaviour closely — a 10.6 dB drop from phasesync 0.5 to 0 against the
  original's 10.1 dB, with phasesync 0.5 unchanged. The flag was fitted on Q17 (phasesync 0 ≡ 0.5 for a
  **single** frequency source, which identity locking from that source explains just as well) and generalised
  wrongly to the mixed case. The fix is a one-flag change plus a corpus re-score; see `PROVENANCE.md`.
- Not a confound: the run used no `--dither` and the only exact-zero run in the material is the 1 s tail added
  after the audio, so the section 4.9 silence defect cannot explain these numbers — and rows 1/7 nulling at
  −79.6 dB proves the engine's phase was never corrupted.

**[v0.14] Paul's listening verdict (2026-11-19), which closes this criterion:** he listened to all 18 files and
his hearing analysis matched the report independently — rows 8 and 9 are where the engine differs from the
original the most, and rows 1 and 7 are indistinguishable (they also pass a null test). He is satisfied with the
result and has decided this is version 1.0. `SATISFIED` by the sighted A/B he chose in place of a blind ABX;
a formal blind ABX was never run and is not planned. |
| 8 | **Real-time:** C++ output matches the Python golden files to −90 dB residual; Logic's CPU meter stays reasonable at window 8192 / overlap 8. | `VERIFIED`. Residual: `engine/build/golden_test` gives −125 to −340 dB on all 28 golden cases, independent of block size (1–512); both implementations treat a numerical tie as "not a peak" (tolerance 1e-9), which is what makes case 6 agree between them. CPU: **[v0.9, new]** `engine/tests/cpu_bench.cpp`, one mono engine, block 512 @ 44.1 kHz — worst case (window 8192, fftover 1, overlap 8, transients on) is 3.5 % of one core; every other configuration is under 2 %. A stereo track runs two engines, so roughly double that, still far from saturating a core. |


## 7. Phases and model allocation

Fable (Claude Fable 5.1, Claude Code alias `fable`) is reserved for the phases where the hardest reasoning and the
most consequential code happen. The other phases use the default model.

| Phase | Work | Model | Status **[v0.3]** |
| --- | --- | --- | --- |
| 0 Set-up | Tools, repo, harness check | Default | done |
| 1 Research + spec | Read the full papers and the SuperVP HTML help; resolve `INFERRED` items; update this spec | **Fable** | done (`docs/research-notes.md`) |
| 2 Measurement | Run the harness; run `analyse.py` | Default | round 1 done; round 2 generated |
| 2b Interpretation | Fit the model to measurements; decide window, estimator, gain and latency; answer §8's questions | **Fable** | done for round 1 (this version) |
| 3 Python reference model | Phase sync, transient preservation, cross-mode phase reference; iterate to the gate | **Fable** | done (`model/`, §8.3) |
| 4 C++ real-time engine | Port the model; ring buffers, hop scheduling, vDSP; golden-file tests | **Fable** | **[v0.6]** done: `engine/`, 28/28 golden cases at −125 to −340 dB with pseudo-random block sizes |
| 5 AU wrapper | JUCE project, buses, parameters, latency, auval | Default | **[v0.7]** done: `plugin/`, product name "Crosswave", `auval -v aufx Xwav Pjeb` passes, `processor_test` passes (identity and sidechain-quirk residuals ~-285 dB) |
| 6 UI and presets | Controls, eight presets | Default | **[v0.8]** done: `plugin/source/PluginEditor.*`, `Presets.h`; `auval` and `processor_test` still pass |
| 7 Verify | ABX, CPU profiling | Default; **Fable** to review failures | **[v0.9]** CPU profiling done (section 6, criterion 8). Criterion 6's click-displacement drift was found, measured and, by Paul's decision (2026-11-17), accepted as a documented limitation rather than escalated to Fable (inaudible on real material). ABX needs Paul |

How to run a phase on Fable in Claude Code (see the official
[model configuration docs](https://code.claude.com/docs/en/model-config)):

- Whole session: `claude --model fable`, or type `/model fable` inside a session.
- Delegated work: `.claude/agents/dsp-engineer.md` sets `model: fable` in its frontmatter. Ask Claude Code to "use
  the dsp-engineer agent" for Phase 1, 2b, 3 and 4 tasks.

## 8. Open questions **[v0.3]**

### 8.1 Status after round 1

| # | Question | Status | Answer | Evidence |
| --- | --- | --- | --- | --- |
| Q1 | Window type? | **MEASURED** | **Hann** (CLI default `-W hanning`; AudioSculpt's Blackman is not what the external uses) | Model in the loop: Hann 0.00–0.07 dB / −30…−86 dB vs Blackman 0.5–6 dB / −15…−43 dB on 003, 027, 043, 061, 066, 089, 115, 190; `report.md` "Model in the loop" |
| Q2 | FFT size for non-power-of-two windows? | **KNOWN** (FFT) / **UNKNOWN** (hop, delay) | FFT = next power of two ≥ window × 2^fftover. The integer hop for 1250/4 (312.5) and the delay rule (1920/1600 measured, = reported) are open | `-N`, `-Np` help; first clicks 104–110; candidate fits −17/−28 dB only at 1920/1600 |
| Q3 | Latency vs window, fftover, overlap? | **MEASURED** | True delay = window + hop (fftover irrelevant); reported = window + 2·hop + 64; transients on: 1473 at 1024/0/4; 1250: 1920/1600 | §3.4; `report.md` delay table |
| Q4 | Identity gain constant? | **MEASURED** | Unity (0.00 dB) at every configuration | 001/009/025 nulls; first-click amplitude ratio 1.00 on 088–126 |
| Q5 | Fre absolute or deviation? | **MEASURED** | Absolute | 061: 392.3 = wrapped(220); 062: 410.9 = wrapped(1100) |
| Q6 | Behaviour where one stream is silent? | **MEASURED** / **INFERRED** | Silent bins contribute frequency 0 (equivalently ≡ 0 mod sr/hop with even parity); synthesis phase frozen while output amplitude is 0 (§4.9) | 063 single peak at 392.3; click displacement recurrence 017/128 |
| Q7 | Meaning of `phasesync`? | **INFERRED** | `-ps_fac`: intra-peak synchronisation width in mainlobe units; 0 = off; cross_ps fixed internally | 149 vs 153; 131–137 identical; `-ps_fac` help; round-2 H confirms |
| Q8 | Which stream's transients drive preservation? | **UNKNOWN** | Left-stream clicks with preset 1 are preserved; preset 3 cannot test the right stream | 133, 163; round-2 I |
| Q9 | Transient preservation default? | **MEASURED** | Off | `harness_log.txt` startup; `-P` help |
| Q10 | Does q·(A_L·A_R)^e hold exactly? | **MEASURED** | Yes, exponent = qexp for e ∈ {0.25, 0.5, 0.75, 1} | 064–075 |
| Q11 | Wrapped within the amplitude's bins, or relocated? | **MEASURED** | Wrapped (energy stays in the amplitude's bins) | every S01 case to 0.1 Hz |

### 8.2 New questions **[v0.4: round-2 status]**

| # | Question | Status | Answer | Evidence |
| --- | --- | --- | --- | --- |
| Q12 | cross_ps-style disconnection | **MEASURED** (threshold) / **UNKNOWN** (function) | Sync off only at r = 0.5; on for r ≥ 0.6; internal cross_ps ≈ 0.5. `phasesync` 0 = off; 0.25–1 nearly identical. Disconnection grows as r → 0.6 | 201–274 (§4.5) |
| Q13 | Hop and delay for non-power-of-two windows and overlaps 3/5/6 | **MEASURED** (values) / no formula | Average hop = window/overlap exactly (fractional grid); delays tabulated in §3.4 | 317–386; sideband spacings |
| Q14 | Delay with transients on; restart factor | **MEASURED** | window/8 + 1 extra for power-of-two windows; 1250: 2218/1934. Click amplitude ratios 0.6–1.1, grid-dependent | 275–306 |
| Q15 | Which stream's transients count | **MEASURED** / `INFERRED` | Preserved when the sync (frequency) track carries the attack; detection appears to see the amplitude path too | 307–316 (§4.6) |
| Q16 | Silence rule | **MEASURED** | Exact digital zero only | 387–389 |
| Q17 | `phasesync` 0 vs 0.5 on tonal material, one frequency source | **MEASURED** | Identical outputs (394 = 396, 395 = 397): with one frequency source, identity locking from that source equals per-bin propagation | 394–397 |
| Q18 | Max's vector sizes | **KNOWN** | Signal vector 64 (the "+64"), I/O vector 1024 | Paul, Audio Status, 2026-11-16 |
| Q20 **[v0.13]** | Transient look-ahead and reported latency at large windows | **MEASURED** (window 8192) / **UNKNOWN** (rule) | At 8192/overlap 8 the external reports 13248 with transients on, where `reported(off) + hop` predicts 11328, and its true delay is ~960 samples longer than `window + hop + window/8 + 1`. The rule fitted on windows 512–4096 does not extrapolate. **Settles it:** re-run the `AB Tests` matrix with a transients-on row at window 2048 and 4096 (overlap 8, fftover 0) and read the `Offset` column — 0 would confirm the existing rule up to 4096 and localise the break to 8192; a nonzero offset there would mean the rule is wrong more generally and the round-1/2 delay fits need revisiting. Cheap: both rows already work, only `ab_presets.txt` changes | `AB Tests/raw/ab_log.txt` and `outputs/ab_report.md`, 2026-11-19 |
| Q19 **[v0.13]** | What exactly limits FFT oversampling in the original? | **MEASURED** (one point) / **UNKNOWN** (rule) | Window 8192 + fftover 4 is refused and clamped to 3. Consistent with either an absolute 65536-point FFT cap or a hard fftover ≤ 3. **Settles it:** in Max, send supervp.cross~ `windowsize 1024` then `fftover 4` and watch the console. No message means the limit is on FFT size (1024 × 2⁴ = 16384, under 65536); the same "too big" message means fftover itself is capped at 3. Then repeat at `windowsize 4096` (65536 exactly, should pass) and `windowsize 8192, fftover 3` (65536, known to pass) | Paul's Max console, 2026-11-19; `AB Tests/raw/ab_log.txt` |

### 8.3 Phase 3 gate ("model fits data")

**[v0.4] Go.** Over 240 model-eligible cases of both rounds the Hann candidate has median error 0.06 dB /
−34 dB and is best or tied on 226 of them (`report.md`); the single-source cases null to −30…−118 dB.

**[v0.5] Phase 3 result** (`model/fit_report.md`, 387 cases):

| Category | Cases | Median td | Median mr40 | Acceptance (§6) |
| --- | --- | --- | --- | --- |
| Single frequency source | 207 | −34 dB | 0.03 dB | criterion 2 met (clicks after digital silence: displacement pattern within a few samples, mr60 10–13 dB) |
| Product term | 44 | −59 dB | 0.00 dB | met |
| Mixed frequency sources | 73 | — | 3.2 dB | criterion 3 **not met**: main lines within 0.1 Hz and strongest sidebands within ~2 dB, lines ≥ 30 dB down not reproduced (Q12 disconnection function stays open) |
| Transients on | 63 | −16 dB | 0.12 dB | criterion 5 met on clicks (all at the measured delay, amplitude pattern within ~0.05); `phasesync 0` with transients not modelled |

Phase 4 may start: the engine ports `model/crossvp.py` as is. The mixed-source refinement (Q12) can continue in
the Python model without blocking the port, because it only changes the locking mask.

## 9. Phase 3 design **[v0.3, v0.5]**

**[v0.5]** `model/crossvp.py` implements this section; where the model's fitted choices differ from or refine the
pseudocode below, the model (and its `Tuning` docstrings) is authoritative:

- transient events for the band statistic are counted per peak-wide *slot* (a click has a flat spectrum with no
  interior maximum, yet the external detects it); the pre-attack rule applies only inside a detected attack;
  detection and reinitialisation use the frequency (sync) track; restart gain = 1.18 + 0.56/overlap (fitted on
  the round-2 clicks: 1.32 at overlap 4, 1.25 at overlap 8, versus the paper's 1.5 at step = window/8);
- bins outside every synchronised set use their own per-bin estimates for both streams (needed for equal
  weights, 062, and for the −17 dB line at `phasesync` 0.25, 210); with the set = magnitude region and every set
  bin locked, the mixed-weight renders match in their main lines but not in lines ≥ 30 dB down;
- Ce for the periodic Hann window computed from the ramp model is 0.074 of the window (ICMC-03's 4.4 % was for
  another window); Cs = 1.4·Ce;
- the external's frame grid with transients on sits 24–190 samples later than the stream start depending on the
  configuration (fitted from click amplitude patterns); the model leaves this at 0 because it is an
  implementation artefact, which costs the click amplitude pattern a one-click shift at 2048/4;
- **[v0.6]** the region of an edge maximum (DC or Nyquist) is not a synchronised set: its bins propagate per bin
  (a click after digital silence is then displaced as in the external, 017, and pink noise's low bins stay exact,
  027); synchronisation off (equal weights) means per-bin estimates for both streams; a numerical tie is not a
  peak (relative tolerance 1e-9 in the peak test, shared with the engine).

Frame-level pseudocode for cross mode. Tags: `[K]` known from documentation/papers, `[M]` measured, `[I]` inferred,
`[D]` decision. Sources as in `PROVENANCE.md`.

```
Setup
  N      = windowsize                                        [K maxref]
  Nfft   = next_pow2(N * 2^fftover)                          [K -N/-Np]
  R      = N / overlap  (integer; non-integer case: Q13)     [K maxref; M sidebands 061]
  w      = hann(N)   (periodic form; symmetric vs periodic: Phase 3 fit)   [M Q1]
  wT     = w * ramp(n), ramp = n - N/2 (time ramp centred on the frame)   [K DAFx03 eq. 9]
  delay  = N + R  (+ d_tr if transients on)                  [M §3.4]
  Ce     = COG of a linear ramp starting at the window's left edge, for w   [K DAFx03 §2.2]
  Cs     = 1.4 * Ce                                           [K -td_thresh default]
  state per stream s: prevPhase_s[k] = 0, prevFreq_s[k] = ω_k, prevAmp_s[k] = 0
  state: synthPhase[k] = 0, first = true
  transient state per stream: band history (F_h = overlap frames), transient set T = {}, inAttack = false

Per hop (frame u, centre c_u = u*R from the stream start)     [M grid offset 0]
  for s in (L, R):
    frame_s   = x_s[c_u - N/2 .. c_u + N/2 - 1] * w, circularly shifted so the centre is at index 0   [K]
    X_s       = FFT(frame_s, Nfft)
    A_s[k]    = |X_s[k]|
    φ_s[k]    = arg X_s[k]                                   (arg 0 = 0 for silent bins)   [I §4.9]
    ω̂_s[k]    = ω_k + princarg(φ_s[k] - prevPhase_s[k] - R*ω_k) / R      [K DAFx10 eq. 5; M exact identity]
    peaks_s   = local maxima of A_s; region(kp) = bins between the magnitude minima around kp   [K DAFx03 eq. 4]
    ω_s[k]    = ω̂_s[kp(k)] for k in region(kp); 0 for bins of a silent spectrum   [I 052/054; I 063]
    if transients on:                                         [K DAFx03 §2–3, Trans defaults]
      XT_s    = FFT(x_s_frame * wT)
      gd[k]   = Re{ XT_s[k] * conj(X_s[k]) } / A_s[k]^2       (group delay per bin)
      cog(kp) = Σ_{region} gd[k] A_s[k]^2 / Σ_{region} A_s[k]^2 / N      (fraction of the window)
      per band b: n_c = #peaks with cog > Cs in the last F_c frames, n_h = same over the history
                  p_c, p_h from DAFx03 eqs. 7–8 with G = 2.5, N_x = (band width / peak width) * frames
      if any band has p_c > p_h: inAttack = true
      if inAttack: T ∪= {bins of peaks with cog > Cs}
                   if energy(bins with cog > Ce, this frame) < 0.5 * energy(T): reinit this frame, inAttack = false
      for peaks with cog > Ce (pre-attack): A_s[k], ω_s[k] := prevAmp_s[k], prevFreq_s[k]   [K DAFx03 §2.1]
    prevPhase_s = φ_s; prevFreq_s = ω_s; prevAmp_s = A_s

  Mixing                                                      [K -G; M Q10, Q5]
    A_out[k] = X*A_L[k] + x*A_R[k] + q*(A_L[k]*A_R[k])^e
    ω_out[k] = Y*ω_L[k] + y*ω_R[k]

  Phase propagation                                           [K DAFx10 eq. 6; M exact identity]
    if first: synthPhase[k] = φ_ref[k] (ref = stream with the larger frequency weight); first = false
    else for each k:
      if A_out[k] > 0 (or > floor, Q16): synthPhase[k] += R * ω_out[k]
      else: leave synthPhase[k] unchanged                     [M §4.9]

  Phase synchronisation (cross_ps rule)                       [K -P, -ps_fac, -cross_ps; M 062, 003/027/043]
    r   = max(Y, y) / (Y + y)   (Y + y = 0: skip)
    ref = L if Y >= y else R   (tie: UNKNOWN, moot when disabled)
    if phasesync > 0 and r >= 1 - cross_ps (cross_ps = 0.3, Q12):
      for each peak kp of ref (ω_ref, φ_ref from the ref stream):
        for k in region(kp) with |ω̂_ref[k] - ω̂_ref[kp]| <= phasesync * halfMainlobe(w):   [K -ps_fac]
          if not disconnected(k, kp, r):                      [UNKNOWN function of |k - kp| and r, Q12]
            synthPhase[k] = synthPhase[kp] + (φ_ref[k] - φ_ref[kp])      [K identity locking]
    (transient reinitialisation below overrides this for bins in T, scaled by the same rule)   [K -cross_ps]

  Transient reinitialisation (if a reinit was decided this frame)   [K DAFx03 §2.1, §3; Trans -td_ampfac]
    for k in T: synthPhase[k] = φ_src[k];  A_out[k] *= ampRestart(overlap)   (src stream: Q15; factor: Q14)
    T = {}

  Synthesis                                                   [K DAFx10 eq. 3; M unity gain]
    Y[k]    = A_out[k] * e^{j synthPhase[k]}
    y_u     = IFFT(Y) circularly shifted back, times w
    overlap-add y_u at c_u; divide by Σ_u w^2 (precomputed, constant for COLA-type windows after the first N)
    output sample n is complete once every frame overlapping it has been added: emit with total delay N + R   [M]
```

Phase 3 fitting order (each step checked against the renders with `harness/candidates.py` metrics):
1. analysis + estimator + synthesis on the identity and single-source cases (target −30 dB; expect −118 on identity);
2. per-peak frequency and the silence rule (061, 063, click recurrence on 017);
3. locking width (`phasesync` → ps_fac) and the cross_ps threshold/disconnection on 052–054, 062 and round-2 H;
4. transients on round-2 I and the round-1 F cases (delay 1473, click amplitude 0.34–0.45);
5. non-power-of-two windows from round-2 J/K.

## 10. References

- IRCAM forum, "Supervp - Gcross command": SuperVP help text for cross mode (eqs. A, F, defaults), track
  conventions, synthesis window = analysis window. https://discussion.forum.ircam.fr/t/supervp-gcross-command/23124
- IRCAM forum, "AudioSculpt cross-synthesis parameter file": a full generated command (Blackman windows,
  `-oversamp 8`, `-cross_exp 0.5`) and the parameter-file format. https://discussion.forum.ircam.fr/t/audiosculpt-cross-synthesis-parameter-file/1040
- IRCAM forum, "Source filter synthesis in SuperVP": cross mode uses amp/freq encoding, no envelopes.
  https://discussion.forum.ircam.fr/t/source-filter-synthesis-in-supervp/23208/13
- IRCAM forum, "Documentation for SuperVP command line" (source of `docs/supervp/`, v2.103.8).
  https://discussion.forum.ircam.fr/t/documentation-for-supervp-command-line/40621
- SuperVP command-line help v2.103.8: `docs/supervp/*.html` (Processing, Transients, Input, Analysis, Output,
  Shape-invariant, Envelope, VUF, Randomisation, Filter).
- Röbel, *A new approach to transient processing in the phase vocoder*, DAFx-03: `docs/papers/Röbel DAFx-03.pdf`.
- Röbel, *Transient detection and preservation in the phase vocoder*, ICMC-03: `docs/papers/Röbel ICMC-03.pdf`.
- Röbel, *A shape-invariant phase vocoder for speech transformation*, DAFx-10: `docs/papers/Röbel DAFx-10.pdf`.
- AudioSculpt 3.0 manual: Synthesis Settings (Phase Synchronous Processing). https://support.ircam.fr/docs/AudioSculpt/3.0/co/Synthesis_Parameters.html
- AudioSculpt 3.0 manual: Transients Preservation; Transients Method; Transients Preservation Settings.
  https://support.ircam.fr/docs/AudioSculpt/3.0/co/Transient_Preservation.html ·
  https://support.ircam.fr/docs/AudioSculpt/3.0/co/Transients%20Method.html ·
  https://support.ircam.fr/docs/AudioSculpt/3.0/co/Transients_Preservation_Settings.html
- Laroche & Dolson, *Improved phase vocoder time-scale modification of audio*, IEEE TSAP 7(3), 1999 (identity
  phase locking; cited by DAFx-10 as "the intra sinusoidal phase synchronization method").
- Auger & Flandrin, *Improving the readability of time-frequency and time-scale representations by the reassignment
  method*, IEEE TSP 43(5), 1995 (group delay / COG operator).
- Liuni & Röbel, "Phase vocoder and beyond", Musica/Tecnologia 7 (2013). https://doi.org/10.13128/Music_Tec-13209
- Flux:: TRAX Cross Synthesis manual (Product, Power default 0.5). https://doc.flux.audio/ircam-trax/Cross_Synthesis.html
- Claude Code model configuration. https://code.claude.com/docs/en/model-config
- Max package files (public reference): `supervp.cross~.maxref.xml`, `supervp.cross~.maxhelp` (SuperVPMaxMSP v2.15.4).
- Harness: `harness/renders/report.md`, `results.csv`, `harness_log.txt` (round 1, 44.1 kHz); `harness/candidates.py`.
