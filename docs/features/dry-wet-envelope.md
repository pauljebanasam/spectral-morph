# Feature spec: dry/wet mix with envelope shaping

Spectral Morph 1.1 · Drafted 2026-12-05 · Owner: Paul · Status: **approved for implementation**

> **Implemented in Spectral Morph 1.1.0** and accepted by Paul on 2026-12-06 after listening checks L1–L6.
> This file is kept as approved. What was built, the test and listening results, and every difference from
> this plan are in `spec.md` §5b.

Lives in the repository at `docs/features/dry-wet-envelope.md`. `spec.md` stays the source of truth for the
plugin as a whole; it gains a short section (see §11) that points here.

This is **capability work, not fidelity work** (research brief §6). The original has no dry/wet control, so
nothing here can be checked against `harness/renders/` or the `AB Tests` rig. What *can* be checked, and is
required, is that the new feature leaves the 1.0 behaviour untouched at its default settings (§10, T1), so
every existing fidelity measurement stays valid.

Confidence tags follow the project convention: `KNOWN` (stated in the code or docs, cited), `MEASURED` (a test
result), `INFERRED` (reasoned, not yet tested), `DECISION` (a project choice, with the reason), `UNKNOWN` (with
the test that settles it).

---

## 1. What the feature does

Three faders set the output level of three signals:

- the **wet** signal (the cross-synthesis output, as in 1.0),
- the **dry main** signal (the track's own input),
- the **dry sidechain** signal (the sidechain input).

Both dry signals are delayed by exactly the engine's latency so they stay sample-aligned with the wet signal.
Next to each dry fader is a **Shape** switch. When it's on, that dry signal is multiplied by an envelope
follower that tracks the wet signal, so the dry signal takes on the cross-synthesis output's dynamics. The
envelope is computed **per channel**, so the dry signal also takes on the wet signal's left/right shape. A
**Link** control blends the per-channel envelopes towards one shared envelope. **Attack** and **Release** set
how the follower responds.

Two related items ship in the same change, because they share the dry delay line and the engine-transition
code:

- a **latency-compensated bypass** (roadmap, "Things 1.0 should probably have had"), and
- a **warm-up-then-fade fix** for engine re-initialisation (§6), which the dry path would otherwise expose.

Plus one housekeeping fix in the same function: the per-block allocation in `processBlock` (§8).

### Goals

1. Sample-exact alignment between each dry signal and the wet signal at every window, overlap and transient
   setting.
2. At default settings, output **bit-identical** to Spectral Morph 1.0.
3. No added latency: the reported latency stays exactly what 1.0 reports.
4. No change to `engine/`, `model/` or `model/golden/`.
5. The real-time rules of `spec.md` §5 hold: no allocation, locks or I/O in the audio callback.

### Non-goals

- An "impose" mode (dry × wet envelope ÷ dry envelope). Considered and deferred; see §12.
- Look-ahead for the envelope follower. Up to `ceil(hop)` samples of look-ahead exist inside the engine's
  output ring, but using them would mean an engine API change. Deferred; see §12.
- Changing when the host is told about a latency change (§6.4).
- Metering.

---

## 2. Signal flow

```
                       ┌────────────────────────────── wet (per channel) ───────────────┐
main ──┬──────────────►│ engine set (latency L)                                         ├─► × Wet Level ─────────────┐
       │  sidechain* ─►│                                                                │                            │
       │               └────────────────────────────────────────────────────────────────┘                            │
       │                                                │                                                            │
       │                                                └─► |·| ─► follower (per channel) ─► Link blend ─► min(·,1) ─► G_c
       │                                                                                                    │        │
       └─► dry ring ─► tap at L ─► × shape(G_c, Dry Main Shape) ─────────────► × Dry Main Level ───────────(+)─► mix ─┤
sidechain* ─► dry ring ─► tap at L ─► × shape(G_c, Dry Sidechain Shape) ─────► × Dry Sidechain Level ──────┘        │
                                                                                                                     ▼
                                                                         bypass ramp: (1−b)·mix + b·(dry main tap) ─► out
```

`sidechain*` is the **filtered** sidechain the engine already receives: the real sidechain, or silence when
the sidechain bus is disabled or Logic passes a bit-identical copy of the main input (`spec.md` §5, "Logic
sidechain quirks"; `PluginProcessor.cpp`, the `rightIn` pointers). The dry sidechain must use exactly this
signal (`DECISION`: then a missing sidechain is silent in the dry path as well as the wet, and anything the host
does to the sidechain affects both paths identically).

---

## 3. Parameters

All new parameters are automatable and are saved with the session. Each gets a `ParameterID` version hint of
**2** (the 1.0 parameters use 1). Confirm against the JUCE 8 `ParameterID` documentation that this is the right
convention for parameters added after a release; if JUCE says otherwise, follow JUCE and record it.

| ID | Display name | Range | Default | Notes |
| --- | --- | --- | --- | --- |
| `wetLevel` | Wet Level | −∞ to +6 dB | **0 dB** | level of the cross-synthesis output |
| `dryMainLevel` | Dry Main Level | −∞ to +6 dB | **−∞** | level of the delayed main input |
| `drySidechainLevel` | Dry Sidechain Level | −∞ to +6 dB | **−∞** | level of the delayed sidechain input |
| `dryMainShape` | Dry Main Shape | off / on | **off** | envelope shaping of the dry main signal |
| `drySidechainShape` | Dry Sidechain Shape | off / on | **off** | envelope shaping of the dry sidechain signal |
| `envAttack` | Envelope Attack | 0.1 to 100 ms | **5 ms** | log-skewed |
| `envRelease` | Envelope Release | 10 to 2000 ms | **150 ms** | log-skewed; the 10 ms floor is deliberate (§4.3) |
| `envLink` | Envelope Link | 0 to 100 % | **0 %** | 0 = per-channel, 100 = one shared envelope |

**The three level faders** (`DECISION`, Paul, 2026-12-05: range −∞ to +6 dB):

- Store the value in dB. The bottom of the range means a gain of **exactly 0** and displays as `-inf dB`.
  Suggested underlying range −72 to +6 dB, with −72 treated as −∞. Text entry accepts `-inf`.
- Skew the range so 0 dB sits at roughly three-quarters of the fader travel.
- 0 dB must convert to a gain of exactly 1.0 (`Decibels::decibelsToGain(0.0f)` does).

**Defaults reproduce 1.0** (wet at unity, both dry signals silent, shaping off), so sessions and presets saved
with 1.0 sound identical when loaded (`DECISION`, required by goal 2).

**Factory presets** set only the mixing coefficients and Phase Sync, as now (`PluginProcessor.cpp`
`setCurrentProgram`). Recalling a preset never changes any parameter in this table (`DECISION`: like the
window settings, the mix is a property of the session, not of the cross-synthesis character).

**Smoothing** (`DECISION`):

| Parameter | Smoothing |
| --- | --- |
| The three levels | linear ramp of the *linear gain*, 20 ms |
| The two Shape switches | 0 → 1 ramp of the shape amount `s`, 10 ms (§4.4) |
| Link | linear ramp of `k`, 20 ms |
| Attack, Release | none; coefficients recomputed once per block when the value changes |

Every smoother is set straight to its target in `prepareToPlay`, so nothing ramps at start-up.

---

## 4. The envelope follower and shaping

### 4.1 Definition

For each output channel `c` (L, R) and sample `n`:

```
w_c[n]   wet signal: engine output after the engine-transition crossfade (§6), BEFORE the Wet Level fader
r_c[n] = |w_c[n]|

αA = exp(−1 / (τA · fs))        τA = envAttack in seconds
αR = exp(−1 / (τR · fs))        τR = envRelease in seconds

e_c[n] = r_c[n] > e_c[n−1]  ?  αA · e_c[n−1] + (1 − αA) · r_c[n]      // attack branch
                            :  αR · e_c[n−1] + (1 − αR) · r_c[n]      // release branch

e_lnk[n] = max(e_L[n], e_R[n])
ê_c[n]   = (1 − k[n]) · e_c[n] + k[n] · e_lnk[n]        k = envLink / 100, smoothed
G_c[n]   = min(ê_c[n], 1)
```

- Detector state `e_c` is `double`, starts at 0 in `prepareToPlay`, and is **not** reset when the engine is
  re-initialised (the envelope stays continuous through a window change).
- **Time constant convention** (`DECISION`): τ is the time a step input takes to reach 1 − 1/e ≈ 63.2 % of its
  final value. State this in the parameter tooltip text, and in `PROVENANCE.md`.

### 4.2 Why this design

| Choice | Reason (`DECISION` unless stated) |
| --- | --- |
| Reads the wet signal **before** its fader | With Wet Level at −∞ the dry signals are still shaped, so the cross-synthesis can be used purely as a modulation source |
| **Peak** detector (rectify, then smooth), not RMS | Shaping is about rhythm and attacks; RMS reacts more slowly and reads a full-scale sine at −3 dB, so unity would not line up |
| **Separate attack and release branches** | Each knob acts independently, which is what two knobs promise |
| Linear amplitude, not dB | The usual compressor practice of detecting in dB after a gain computer does not apply: there is no gain computer here, the envelope *is* the gain |
| **Per channel**, with Link | Paul, 2026-12-05: the dry signal should take on the wet signal's left/right shape rather than flatten it. Link (default 0 %) lets a dry element hold its stereo position when wanted |
| Link uses `max(e_L, e_R)` of the two followers, not a third follower on `max(|w_L|, |w_R|)` | Cheaper, and Link 0 % and 100 % then share the same state, so automating Link is continuous. The difference from a third follower is small |
| **Gain capped at 1** | The product term can make the wet signal very loud (Q Exponent 0, roadmap "Output level control"). Without the cap the dry signal would be boosted with it. Shaping only ever attenuates; the faders set the level |
| **Multiply**, not impose | Paul, 2026-12-05. Can't blow up, and is easy to predict |

**Known behaviour of the multiply mapping** (`INFERRED`, document it in the tooltip/manual text, not a bug):
with shaping on, the dry signal follows the wet signal's *absolute* level. A wet signal peaking at −20 dBFS
holds the shaped dry signal at least 20 dB down; a silent wet signal silences the shaped dry signal. Shaping dry
main when the wet signal takes its amplitudes from main exaggerates main's dynamics.

### 4.3 Ripple

A peak follower with a short release follows individual cycles of low-frequency content, which amplitude-
modulates (distorts) the dry signal. The 10 ms release floor keeps this to content below about 100 Hz at the
shortest setting (`INFERRED` from one period of 100 Hz = 10 ms). Do not lower the floor without a listening
check.

### 4.4 Shape switch and the per-channel dry gain

```
S_X,c[n] = (1 − s_X[n]) + s_X[n] · G_c[n]       X ∈ {main, sidechain};  s_X ramps 0 ↔ 1 over 10 ms
```

With the switch off (`s_X = 0`, not ramping) the dry signal must pass **bit-exactly**: skip the multiplication
rather than multiplying by 1.0 (§10, T3).

### 4.5 Rejected alternatives

| Alternative | Why not |
| --- | --- |
| Envelope from the engine's own frame energies | No ripple, and gives look-ahead, but each value averages a whole window (186 ms at window 8192), so Attack would do nothing at large windows. Needs an engine change |
| Hilbert (analytic signal) envelope | Needs an FIR filter with its own latency |
| `juce::dsp::BallisticsFilter` | Would work, but its time constant convention differs from §4.1, and a small JUCE-free class can be unit-tested directly. Write `EnvelopeFollower` as a header in `plugin/source/` with no JUCE dependency |

---

## 5. Latency and alignment

### 5.1 The rule

**Each dry signal is read from a delay line at exactly the active engine set's `latency()`, and nowhere else.**

- `KNOWN`: `crossvp::Engine` emits output sample `m` at `nOut − latency`, with `latency` a fixed whole number per
  `Config` (`engine/src/Engine.cpp`, `process()`), equal to `window + ceil(hop)`, plus `window/8 + 1` with
  transients on (`spec.md` §3.4).
- `MEASURED`: the identity preset nulls against the input aligned by that latency to −285 dB through the full
  plugin path at 1024/0/4 (`spec.md` §5a). That is only possible if the latency is the true delay.
- `UNKNOWN`: whether the same holds through the plugin at fractional overlaps (3.5, 4.5, with `ceil(hop)`),
  at non-power-of-two windows, and with transients on. Nothing has tested these. **T2 settles it.**

### 5.2 Requirements

1. **Store L with the engine set.** Add `int latency` to `EngineChannelSet`, set once in `buildEngineSet` from
   `engines[0]->latency()`. Assert every channel's engine reports the same value. Never recompute L from the
   formula in the plugin; the formula may change (Q20).
2. **One shared dry ring, owned by the processor**, not one per engine set. Four lanes (main L/R, sidechain
   L/R). A per-set ring would start empty at every re-initialisation and leave a gap in the dry signal.
3. **Ring size.** Capacity = next power of two ≥ `2 · 8192 + maxBlockSize_`, computed in `prepareToPlay`.
   `2 · window` bounds the largest latency (8192 + ceil(8192/3) + 8192/8 + 1 = 11 948 < 16 384). Add a `jassert`
   in `buildEngineSet` that `latency + maxBlockSize_ ≤ capacity`. At the current `maxBlockSize_` floor of 8192
   this is 32 768 samples per lane, 512 KB in total.
4. **Write before read.** Each chunk writes its input samples into the ring before any tap is read, so a tap at
   L ≥ 1 never reads unwritten data.
5. **No added latency.** `setLatencySamples` reports exactly what 1.0 reports.
6. **Do not compensate for anything.** If T2 finds a misalignment at any setting, do not add an offset to make
   it pass. Stop and report the setting, the measured lag and the residual. A misalignment means the engine's
   reported latency is wrong at that setting, which is an engine finding (`spec.md` §3.4) and needs Paul's
   decision.

### 5.3 What alignment does not mean

The phase vocoder spreads a transient's energy across the window, so at large windows the wet envelope can
start rising up to about half a window before the dry attack (≈ 93 ms at window 8192) and decay after it
(`INFERRED` from overlap-add over a window of N samples centred on each frame). That is part of the effect, not
a misalignment; transient preservation narrows it. T2 tests alignment with the identity preset, where there is
no such spread.

---

## 6. Engine re-initialisation: warm up, then fade

### 6.1 The existing defect

`INFERRED` from reading `PluginProcessor.cpp` (not yet tested):

- `buildEngineSet` returns engines that have just been `reset()`, so a new set outputs **silence for its first
  L samples** after it is picked up.
- The crossfade into the new set lasts `crossfadeLength_` = 50 ms (2205 samples at 44.1 kHz) and starts the
  moment the set is picked up.
- So whenever L > 2205, the output fades into silence and then the new set starts abruptly. At window 8192 with
  overlap 8, L = 9216: about 160 ms of silence, then a hard onset (the new engine treats the moment of handoff as
  the start of its input).
- `processor_test`'s window-change check only looks for non-finite samples and the new latency figure, so it
  could not catch this.

With a dry signal playing straight through, the gap would be obvious.

### 6.2 The fix (`DECISION`)

When a new set is picked up, keep outputting the old set while both run, and only start the gain ramp once the
new set has produced a full window of real output:

```
t        = samples since the new set was picked up
W        = L_new + window_new                  // warm-up: L_new samples of silence, then one window to settle
g(t)     = clamp((t − W) / crossfadeLength_, 0, 1)
wet      = (1 − g) · wet_old + g · wet_new
dry_X,c  = (1 − g) · ring_X,c[n − L_old] + g · ring_X,c[n − L_new]     // same g, sample for sample
```

- The extra window is there because frames that straddle the handoff moment see an artificial onset; waiting
  one window lets every frame contributing to the faded-in output lie entirely after the handoff.
- The dry taps cross over with the **same** `g` as the wet signal, so dry and wet stay aligned throughout.
- The existing state machine stays: `isFading_` now covers warm-up and fade together, and no new handoff is
  picked up until it ends, as now.
- Cost: two engine sets run for `W + crossfadeLength_`, at most about 22 300 samples ≈ 0.5 s at 44.1 kHz
  (window 8192, overlap 3, transients on). Acceptable for a non-automatable change.
- A linear crossfade between two delayed copies of the dry signal dips by up to 3 dB at the midpoint on
  uncorrelated material. Keep it linear so dry and wet behave the same; T5's tolerance allows for it.

### 6.3 Test first

Write T5 and run part (a) against the **unmodified 1.0 transition logic** (the housekeeping and mixer steps
must leave the crossfade code as it was) before making the fix, and record the result. If the
gap is not there, the inference in §6.1 is wrong: say so plainly, skip the fix, and record that in
`PROVENANCE.md`.

### 6.4 Out of scope

The latency is still posted to the host at handoff (`run()`, `callAsync`), up to about 0.5 s before the audio
actually switches to the new latency. Leave this as is. Logic only applies latency changes at transport start,
so it has no practical effect there. Note it in `spec.md` §5.

---

## 7. Latency-compensated bypass

- Override `processBlockBypassed`. Both it and `processBlock` call one internal function, with "bypassed" as
  the target state.
- **Bypassed output = the dry main tap** (unshaped, unity gain), so the bypassed signal sits exactly where the
  processed signal would. During an engine transition, use the same two-tap blend as §6.2.
- **Engines keep running while bypassed** (`DECISION`), and the dry ring and follower keep updating. Un-bypassing
  is then seamless. The CPU cost while bypassed is unchanged.
- **Switching ramps** the output between the mix and the bypassed signal over 20 ms
  (`out = (1 − b) · mix + b · dryMainTap`, with `b` ramping 0 ↔ 1). When bypass is steady, the output must equal
  the input delayed by L **bit-exactly**.
- `UNKNOWN`: how JUCE 8.0.17's AU wrapper maps the host's bypass (`kAudioUnitProperty_BypassEffect`) to
  `processBlockBypassed` when `getBypassParameter()` returns `nullptr`, and what changes if a bypass parameter is
  provided. **Settle it by reading `juce_AU_Wrapper.mm`** in the fetched JUCE source
  (`plugin/build/_deps/juce-src/modules/juce_audio_plugin_client/AU/`). Prefer **no** bypass parameter if the
  wrapper already routes host bypass to `processBlockBypassed`; record what the source shows in `PROVENANCE.md`.
  Whether Logic's bypass button uses that route is checked by Paul (§13, L4).

---

## 8. Real-time rules and structure of the audio callback

### 8.1 Housekeeping fix

`processBlock` currently constructs `juce::AudioBuffer<float> inputCopy(numCh, numSamples)` on every call
(`PluginProcessor.cpp`, line 211), which allocates on the audio thread and breaks `spec.md` §5's "no allocation"
rule. Replace it with a member buffer allocated in `prepareToPlay`.

### 8.2 Buffers allocated in `prepareToPlay`

Input copy, wet buffer, and the old/new wet buffers used during transitions, each `numChannels_ ×
maxBlockSize_`; the four-lane dry ring (§5.2). Process the host block in chunks of at most `maxBlockSize_`, so
these sizes always suffice whatever block size the host passes.

### 8.3 Order of work per chunk

1. Copy the main input into the input-copy buffer (before anything writes the aliased output buffer).
2. Work out the filtered sidechain pointers, as now.
3. Write main and filtered sidechain into the dry ring.
4. Run the engine set(s) into the wet buffer(s), and blend them with `g` during a transition (§6.2).
5. Per sample: follower and Link (§4.1), shape gains (§4.4), dry taps (§5, §6.2), smoothed levels, the sum, then
   the bypass ramp (§7).
6. Advance the ring position.

### 8.4 Bit-identity at defaults

At defaults, the output must equal what 1.0 produces, bit for bit (goal 2). Multiplying by 1.0 and adding 0.0
is *not* enough: `−0.0f + 0.0f` gives `+0.0f`. Take a fast path that writes the wet signal straight to the
output when both dry levels are at −∞ and not ramping, Wet Level is at 0 dB and not ramping, and bypass is
steady off.

### 8.5 Cost

The follower and mixer are a few operations per sample per channel, negligible next to the engine. The engines
run whatever the faders say, since the follower needs the wet signal even when Wet Level is at −∞.

---

## 9. User interface and tools

### 9.1 Editor

- Add a **Mix** section with three vertical faders: Wet, Dry Main, Dry Sidechain. Each has a dB readout and
  shows `-inf` at the bottom.
- Put a **Shape** toggle next to each of the two dry faders (Paul's layout).
- Add an **Envelope** group with three rotary knobs: Attack (ms), Release (ms) and Link (%).
- Enlarge the fixed window to fit (for example 720 × 600). Do not rearrange the existing controls beyond
  shifting them to make room.
- Tooltips on the new controls: the τ convention (§4.1), that shaping follows the wet signal's absolute level
  and only ever attenuates (§4.2), and that Link 0 % follows each channel separately.

### 9.2 `offline_render`

Add flags so the feature can be rendered without Logic:

```
--wet-db v   --dry-main-db v   --dry-sc-db v      (each accepts -inf)
--shape-main   --shape-sc   --attack-ms v   --release-ms v   --link v (0-100)
```

Update the usage text and `plugin/tools/README.md`.

---

## 10. Verification

All automated tests go in `plugin/tests/processor_test.cpp`, except the follower unit tests, which go in a new
`plugin/tests/envelope_test.cpp`. That test must not depend on JUCE, and is registered with CTest. If the
alignment matrix (T2) makes `processor_test` take more than about two minutes, move T2 into its own executable,
`mix_alignment_test`. Report every residual and lag as a number, not just pass/fail.

| # | Test | Pass condition |
| --- | --- | --- |
| T1 | **Defaults bit-identical.** Default parameters, stereo noise on main, different stereo noise on sidechain, identity and a cross preset (preset 3). Compare against `crossvp::Engine` run directly on the same input, one engine per channel | `memcmp`-equal output |
| T2 | **Alignment matrix.** Every window × every overlap × transients off/on, at fftover 0. Instance A: Wet 0 dB, both dry −∞. Instance B: Wet −∞, dry main 0 dB. Preset 1 (identity), stereo noise. Then repeat with preset 2 against dry sidechain. Compare A and B over the region after 2·L | residual ≤ −200 dB. Where transients on makes the identity inexact, the cross-correlation peak must be at lag 0 (search ±2·window); report the residual. **Any non-zero lag: stop and report** (§5.2, item 6) |
| T3 | **Follower unit tests** (`envelope_test`). Step 0 → 1: `e` after `τ·fs` samples = 0.632 ± 0.002, for attack and release at several τ and sample rates. Input amplitude 4.0 gives `G` = 1. Link 0 %: drive L only, `e_R` stays 0. Link 100 %: both channels equal `max`. Shape off at processor level: dry main 0 dB, Wet −∞, shape off; output vs input delayed by L | all as stated; the shape-off case `memcmp`-equal |
| T4 | **Per-channel shaping.** Main = noise in L only, exact silence in R, preset 1, so the wet signal is silent in R. Sidechain = the *same* steady noise in both channels. Dry Sidechain 0 dB with shape on, Wet −∞. Run at Link 0 % and at Link 100 % | Link 0 %: R output exactly zero after the shape ramp, L output non-zero. Link 100 %: L and R outputs identical (`memcmp`-equal) |
| T5 | **Engine transition.** Window 1024 → 8192 mid-stream at overlap 8, 44.1 kHz, noise input. Run (a) Wet 0 dB identity, dry −∞; (b) Wet −∞, dry main 0 dB. **Run (a) on unmodified 1.0 first** (§6.3) | after the fix, no 10 ms segment more than 4 dB below the steady-state RMS, in either run, and no non-finite samples. Report the 1.0 result for (a) |
| T6 | **Bypass.** Call `processBlockBypassed` directly. Steady bypass: output vs input delayed by L. Toggle on and off: the ramp lasts 20 ms, and after un-bypassing the wet signal resumes with no gap | steady bypass `memcmp`-equal; no 10 ms segment more than 4 dB below the steady RMS through the toggles |
| T7 | **1.0 session load.** `setStateInformation` with a state that contains only the 1.0 parameters (build the XML in the test) | new parameters at their defaults; output as in T1 |
| T8 | **Existing tests.** `processor_test` (existing checks), `golden_test`, `fft_test`, `cpu_bench`, and `auval -v aufx Spmo Pjeb` | all pass; `golden_test` and `cpu_bench` unchanged, since `engine/` is untouched |
| T9 | **Real-time review.** Read through every function called from `processBlock` and `processBlockBypassed` | no allocation, locks, I/O or `callAsync`; list what you checked in the report |

---

## 11. Documentation updates

- **`spec.md`**:
  - Add §3.5 "Output mixer and envelope shaping **[v1.1]**": a summary table of the parameters, the alignment
    rule (§5.1), and a pointer to this file, tagged `DECISION`.
  - In §5, add rows for bypass and for the warm-up transition, and note §6.4.
  - In §5a, add rows for T1–T7 with the measured numbers.
  - Bump the header version line.
- **`PROVENANCE.md`**: append rows (never rewrite existing ones) for each `DECISION` above, the τ convention, the
  JUCE bypass finding, and the T2 and T5 results.
- **`roadmap.md`**: move "Bypass that compensates latency" and "Dry/wet balance" out of "Things 1.0 should
  probably have had" into a new "Done in 1.1" section, with a line on the transition fix.
- **Version**: bump `plugin/CMakeLists.txt` to **1.1.0**. The plugin code stays `Spmo`, so Logic sessions saved
  with 1.0 still find the plugin.

---

## 12. Deferred, with the reason

| Idea | Why deferred |
| --- | --- |
| Impose mode (`dry × e_wet / e_dry`) | Needs a second set of followers and a gain ceiling; Paul chose multiply for now |
| Envelope look-ahead ≤ `ceil(hop)` | The engine's output ring already holds finished samples about one hop ahead, but exposing them is an engine API change |
| Shape depth / amount control | Not requested; the dry faders and Link cover the main needs |
| Reporting latency to the host when the fade completes | Logic only applies it at transport start (§6.4) |
| Separate envelopes per dry signal | Not requested; one follower per channel feeds both |

---

## 13. Listening checks for Paul (in Logic)

| # | Check | What to listen for |
| --- | --- | --- |
| L1 | Drum loop on main, wide pad on the sidechain, amplitudes from main and frequencies from the sidechain. Dry Sidechain up with Shape on, Wet −∞ | The pad pulses with the drums. Panned drum elements make the pad pulse on that side (Link 0 %); at Link 100 % both sides pulse together |
| L2 | Same, with Attack and Release swept, especially Release near 10 ms on bass-heavy material | How well the envelope tracks; whether ripple or distortion is audible at the shortest release (§4.3) |
| L3 | Dry Main up to 0 dB unshaped, Wet −∞, then bring Wet in | No flamming or comb filtering between dry and wet at window 1024 and at 8192 |
| L4 | Logic's bypass button at window 8192: duplicate the track, insert the plugin on one copy, bypass it, and polarity-invert the other copy | The two copies cancel, i.e. bypass keeps the timing. If they don't, Logic is not using the bypass route from §7; tell Claude |
| L5 | Change window size during playback with the dry signals up | A smooth change, with no dropout and no click |
| L6 | Open a session saved with 1.0 | Sounds exactly as before |
