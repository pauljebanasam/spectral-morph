# Research notes: what the sources say, and what it implies (Phase 1)

Written 2026-11-16 for spec v0.3. Sources are limited to the files in `docs/` (SuperVP command-line help
v2.103.8 and three Röbel papers), the IRCAM forum posts cited in `spec.md` §9, the Max package's public
reference (`supervp.cross~.maxref.xml`, `supervp.cross~.maxhelp`) and the black-box renders in `harness/renders/`.
No IRCAM binary was inspected.

Citation keys used below:

- `Proc` = `docs/supervp/svphelpProcessing.html` (flag name in parentheses)
- `Trans` = `docs/supervp/svphelpTransients.html`
- `Input` = `docs/supervp/svphelpInput.html`, `Analyse` = `svphelpAnalyse.html`, `Output` = `svphelpOutput.html`,
  `Shape` = `svphelpShapeInv.html`, `Rand` = `svphelpRand.html`, `VUF` = `svphelpVUF.html`, `Env` = `svphelpEnv.html`,
  `Filter` = `svphelpFilter.html`, `Intro` = `svphelpHIntro.html`. `svphelpAll.html` is the concatenation of these
  (checked paragraph by paragraph: it contains nothing the sub-pages lack).
- `DAFx03` = Röbel, *A new approach to transient processing in the phase vocoder*, DAFx-03 (section/eq. numbers)
- `ICMC03` = Röbel, *Transient detection and preservation in the phase vocoder*, ICMC-03
- `DAFx10` = Röbel, *A shape-invariant phase vocoder for speech transformation*, DAFx-10
- `maxref` = `supervp.cross~.maxref.xml`; `maxhelp` = `supervp.cross~.maxhelp` (SuperVPMaxMSP package, v2.15.4)
- `R:<case>` = render `harness/renders/<case>.aif`; `log` = `harness/renders/harness_log.txt`

Quotes are verbatim, including the documentation's own typos.

---

## 1. Cross mode: the mixing equations and track conventions

**Source.** `Proc (-G)`:

> cross type cross: S1 and S2 are calculated in amplitude/freq representation and the output is
> `Amp(SO) = Xval*Amp(S1) + xval*Amp(S2) +qval*(Amp(S1)*Amp(S2))^CE`
> `Fre(SO) = Yval*Fre(S1) + yval*Fre(S2)`,
> the exponent CE is by default 0.5. It can be modified by means of the flag -cross-exp.
> … (Def.: X=1,x=0,Y=1,y=0,q=0)

`Proc (-cross_exp)`: "(Def: 0.5) … Exponent values have to be positive or 0. The default value is 0.5 which will
result in using the sqrt of the amplitude product … `-cross_exp 1` … amplitude product used directly as it was the
case in all historical version of SuperVP."

`Intro`: "the options determining the main track are in upper case, the options applied to the mixer track are
specified in lower case." `Proc (-G)`: "The processing is stopped in cross and add mode if the sound file in the
first track is finished". "Note that the increment step of the second track is adapted to match the duration of
both sources if you do not specify the step size for the second channel with -i explicitly."

`maxref`: `scaling` = "<list: amp left, freq left, amp right, freq right>", defaults `[1 1 0 0]` (`maxhelp`);
`qfactor` default 0, `qexp` default 0.5, `phasesync` default 0.5 ("Phase Syncronisation Threshold").

**Implication.** Eq. A and eq. F are confirmed as the official definition (KNOWN). Track 1 = left stream =
uppercase X/Y, track 2 = right stream = lowercase x/y. The Max external exposes exactly these five numbers plus
the exponent. The "increment step of the second track adapted to match durations" is a file-mode detail with no
real-time equivalent: both streams share one analysis grid in the plugin.

**Measured confirmation.** Eq. A's product term holds exactly: on S10 the fitted exponent equals `qexp` for all
12 group-D cases (`R:064`–`R:075`, `results.csv` column `e_fitted`). Eq. F holds with *absolute* frequencies
(§6 below).

## 2. Representation: amplitude and frequency, no envelopes

`Proc (-G)` distinguishes "cross" (amplitude/freq) from "mul/amul/pmul" (amplitude/phase, source-filter). IRCAM
staff on the forum ("Source filter synthesis in SuperVP", spec §9): cross mode "works with amplitude frequency
encoding of spectra. There are no spectral envelopes there." `Env (-envp)` adds, for completeness, that envelope
phase handling defaults "the same as the first track for 'add' and 'cross'", which only matters when an envelope
module is also selected; the Max external exposes none.

**Implication.** Per bin: amplitude |X(k)| and an instantaneous frequency ω(k); phases are rebuilt, not mixed
(KNOWN).

## 3. Phase synchronisation: `-P`, `-ps_fac`, `-cross_ps`, and what `phasesync` is

### 3.1 `-P` (on/off and transient mode)

`Proc (-P)`:

> -Pp[n/0/1] : controlles phase synchronization and possibly transient preservation mode for time dilation (see -D),
> transposition or the newfreeze and -Gcross modules. With argument "n" phase synchronization and transient
> preservation is switched off. With argument "0" phase synchronization is switched on. The argument "1" enables
> transient detection and preservation. -P applies to the first track and -p to the second track.
> Default Values : When treatments like time dilation (see -D), any transposition or the newfreeze and -Gcross
> modules are selected, then phase synchronization is by default switched on. In all other cases the default i s
> phase synchronization switched off. Transient preservation is never switched on by default!
> Phase synchronization generally improves amplitude reproduction for all sinusoidal components of the sound and
> decreases the phasiness when processing non stationary sounds. … Transient preservation localizes transients
> peaks in time/frequency domain and re-initializes phases for the related bins after the transient has passed in
> order to keep the wave form of the transient.

`Trans` (intro): "For transient preservation or transient remixing you have to add a 1 to the phase synchronization
flag to enable transient preservation during processing."

**Implication.** In cross mode phase synchronisation is on by default (KNOWN); transient preservation is a
superset of it ("add a 1"), so transients cannot be preserved with synchronisation off. The Max external's
`transients` attribute is this bit; the log confirms it is `off` at load (`log` line 3, Q9), matching "never
switched on by default". Measured: with `phasesync 0` and `transients on` the identity on pink noise collapses
(`R:149_F_S06R`, null −3 dB) whereas `phasesync ≥ 0.25` gives a clean delayed copy (`R:153`, null −36.5 dB). So
`phasesync 0` really is "synchronisation off", and transient preservation needs it, as the help says.

### 3.2 `-ps_fac` (intra-peak synchronisation width)

`Proc (-ps_fac)`:

> -ps_fac <value>[::<value>] : (Def: 0.5)
> Controls the inter peak phase synchronization by means of setting the frequency deviation limit up to which the
> different bins of a spectral peak will be synchronized with the central bin of the same peak. value specifies the
> frequency deviation in terms of the bandwidth of the mainlobe of the analysis window. The default value
> synchronizes all bins that have a frequency estimate of less than a quarter of the bandwith of the mainlobe.
> Increasing ps_fac will achieve better synchronization for spectral peaks related to sinusoids with time varying
> frequency. At the same time the probability that a synchronization between unrelated bins is performed increases.
> The exact value of this parameter is rather uncritical. The value after "::" is used for the sound in the second track.

**Implication.** Synchronisation is *peak-centred*: each spectral peak has a central (master) bin, and
neighbouring bins are "connected" to it when their own frequency estimate lies within `ps_fac × (mainlobe
half-width)` of the master's (0.5 × half-width = a quarter of the full mainlobe width, as the text says). With a
Hann window the mainlobe is ±2 bins wide, so the default connects bins whose estimate is within ±1 bin of the
peak's. Connected bins get their phase from the master bin: this is Laroche & Dolson's identity phase locking
with a frequency-coherence test instead of a magnitude-minimum test for the region. Bins outside any region are
left unsynchronised.

### 3.3 `-cross_ps` (how synchronisation degrades with frequency mixing)

`Proc (-cross_ps)`:

> -cross_ps <value> : (Def: 0.3)
> Controls the phase synchronization scale for the generalized cross synthesis mode (see -G). When doing cross
> synthesis in -Gcross mode the phase synchronized bins that have been connected to the central bin (see: -P and
> -ps_fac) will be disconnected from the center bin according to the relative frequency mixing coefficient Y/(Y+y)
> and y/(Y+y). If phase synchronization is enabled the phase synchronization information will always be taken
> from the track that has the stronger frequency mixing coefficient. Phase synchronization will be disabled when
> the track with stronger frequency mixing coefficient has relative mixing coefficient below 1-<value>. If the
> relative frequency contribution is above this threshold the synchronized bins will be disconnected as a function
> of their frequency distance to the master (=center) bin. If transient synchronization is enabled a similar
> treatment is applied to the phase synchronization due to transient events. The effect is that the more the mixing
> coefficient decreases the less the phase synchronization will take place. Increasing <value> increases the effect
> of phase synchronization for smaller relative mixing factors.
> <values> range is in [0, 0.5].

`Proc (-ps_cross)`: "old name for svp_float -cross_ps."

**Implication (the rules, as stated).**

1. Let r = max(Y, y) / (Y + y) be the stronger track's relative frequency coefficient.
2. Phase-sync *information* (which bins are peaks, which bins connect to which master, and the master's analysis
   phase) comes from the stronger track. With equal weights (Y = y) the text does not say which track wins.
3. If r < 1 − cross_ps (default: r < 0.7), synchronisation is disabled entirely. Equal weights (r = 0.5) therefore
   disable it at the default.
4. If r ≥ 1 − cross_ps, connected bins are "disconnected as a function of their frequency distance to the master
   bin": the farther a bin is from the master, the more likely it is released as r falls. The exact function is
   not given (UNKNOWN).
5. Transient-driven synchronisation is scaled the same way.

**Measured.** Rule 3 is visible: with Y = y = 1 on the sine pair (`R:062_C_S01`), a candidate model *without*
locking matches the render to −30 dB (multi-resolution spectral error 0.09 dB), while identity locking gives
−19 dB / 4.5 dB (`harness/candidates.py`). With a clear stronger track (Y = 1, y = 0 or Y = 0, y = 1) locking is
required to match (`R:003`, `R:027`, `R:043`: −30 to −46 dB with locking, −4 to −5 dB without). The fractional
cases 052/053/054 (r = 0.75, 0.5, 0.75) are not yet matched by any candidate (best 0.9–3.9 dB spectral error);
rule 4 is what round 2 must pin down.

### 3.4 Which of these is the Max attribute `phasesync`?

Evidence:

- `maxref`: `phasesync` "Phase Syncronisation Threshold", default 0.5. `-ps_fac` defaults to 0.5 and is described
  as a deviation *limit* (a threshold). `-cross_ps` defaults to 0.3 and is bounded to [0, 0.5]; the Max external
  accepts 1.0 without complaint (`log`, cases 136/137 etc.).
- `phasesync 0` disables synchronisation outright even when Y = 1, y = 0 (§3.1 measurement). Under a `-cross_ps`
  mapping, value 0 would only disable sync for r < 1, so r = 1 would still be synchronised and transient
  preservation would still work. It does not. Under a `-ps_fac` mapping, value 0 connects no bins to any master,
  which is synchronisation off in practice.
- `phasesync` ∈ {0.25, 0.5, 0.75, 1} give byte-for-byte equivalent click behaviour (`R:131/133/135/137`, output
  click at +1473 in all four) and identical pink-noise identity (`R:151`–`157`), i.e. the value only matters
  through a width that these stimuli cannot resolve. That is the documented character of `-ps_fac` ("rather
  uncritical").

**Conclusion.** `phasesync` maps to `-ps_fac` (INFERRED, strong). `-cross_ps` is then fixed inside the external,
presumably at its default 0.3 (UNKNOWN; round-2 group H tests r ∈ {0.5 … 1.0} at several `phasesync` values: under
this mapping the r-threshold is independent of `phasesync`, under the alternative it moves with it).

## 4. Windows, FFT size, hops, placement

`Proc (-W)`: "(Def: hanning) … rectangular, triangular, hamming, hanning, blackman, exactblackman".
`Proc (-J)`: "(Def:same as analysis window) Note: Choosing a synthesis window different from the analysis is no
longer supported."
`Proc (-N)`: "FFT size has to be a power of 2. If the FFT size is smaller than the window size, the power of 2 that
is equal to or larger as the window size will be automatically selected. The FFT size is used for both tracks."
`Proc (-Np)`: "(Def: 0) … The FFT size is always a power of 2 and it has to be larger or equal to the window size.
… `-Np2` use an fftsize equal to or larger than 4 times the window size." `maxref` (fftover): "STFT size =
windowsize * 2 ^ fftover".
`Proc (-oversamp)`: "(Def: 8) specifies the minimum overlap of analysis and synthesis windows. The maximum increment
between successive windows is specified in terms of parts of the window size. … Minimum value is 2." `maxref`
(oversamp): "STFT hop size = windowsize / oversamp (default: 4)", type float64.
`Proc (-I)`: "auto (default mode) moves analysis window according to -oversamp flag, such that a sufficient overlap
of analysis and synthesis windows is always guarranteed. num fixed increment of size "step" samples".
`Proc (-M)`: "The offset between 2 subsequent frames is either automatically determined according to a target
overlap (see -oversamp flag) or equal to a user selected fixed stepsize".
`Proc (-U)`: "If the -U/-u flag is not given the processing starts with the analysis window centered over the first
sample." `Analyse`: "Frame times are always assigned to the center of the signal segemnt tat has been used for the
analysis."
`DAFx10` eq. 1–3: analysis window "centered around the origin", DFT size N ≥ M, resynthesis
y(n) = Σ_l w(n − C'(l)) y_l(n − C'(l)) / Σ_l w²(n − C'(l)) ("optimal signal reconstruction in a mean squared
error sense").
`maxhelp`: window menu 512, 750, 1024, 1250, 1500, 1750, 2048, 2250, 2500, 2750, 3000, 3500, 4096, 5000, 6000,
7000, 8192; overlap menu 3, 3.5, 4, 4.5, 5, 6; fftover 0–4; "keep i/o vector size close to hop size"; the help
patch's own object box is `supervp.cross~ 2 1250 0 4 @phasesync 0.5`.

**Implications and measurements.**

- *Window type.* The command line defaults to Hann; AudioSculpt's generated command uses Blackman. For the Max
  external the renders decide: on every single-frequency-source case the Hann candidate matches the render to
  0.00–0.07 dB (multi-resolution spectral error) and −30 to −86 dB time-domain residual, Blackman to 0.5–6 dB and
  −15 to −43 dB (`R:003`, `027`, `043`, `061`, `066`, `089`, `115`, `190`). **Window = Hann (MEASURED).**
- *FFT size.* Next power of two ≥ window × 2^fftover (KNOWN for the CLI; consistent with the 1250 renders).
- *Synthesis.* Same window, Σw² normalisation (DAFx10 eq. 3). Measured identity gain is 0.00 dB with a null of
  −118 dB (`R:001`), so the implementation is an exact identity when X = Y = 1.
- *Hop.* window / overlap. For power-of-two windows this is an integer and the sideband spacing of the Y = 0.5
  render is sr/hop (172.27 Hz at 44.1 kHz / 256, `R:061`). For 1250/4 (312.5) the integer actually used is
  UNKNOWN; round-2 group K measures it from the sideband spacing. The CLI "auto" rule only promises step ≤
  window/oversamp.
- *Grid.* Frame centres on the hop grid anchored at the stream start after `reset` (candidate fit on `R:061`:
  offset 0 best, 128/192 close, every non-multiple of 64 far worse).
- *Non-power-of-two windows and delay.* See §9.

## 5. Frequency estimation

Neither the help nor the papers state the estimator used in cross mode. `DAFx10` eq. 4–6 give the phase-vocoder
rule used in SuperVP's own description of itself:

> I = C_l − C_{l−1}, Θ_l(k) = [arg(X_l(k)) − arg(X_{l−1}(k)) − I·2πk/N]_{2π} / I,
> Φ̃_l(k) = Φ̃_{l−1}(k) + (Θ_l(k) + 2πk/N)(C'_l − C'_{l−1}).

`Analyse (-Areasfft)` says reassignment is "for analysis only". `DAFx03` §2 notes the group delay "is equal to the
time reassignment operator which is calculated efficiently by means of a Fourier transform … using a modified
analysis window" (used for the transient COG, §8 below, not for frequency).

**Measured.**

- Phase difference between consecutive frames reproduces the exact identity (−118 dB) and all single-source
  cases. A current-frame reassignment candidate does not (identity −30 dB, `R:003` −4 dB).
- The estimate is *not* purely per-bin. In `R:054` (Y = 0.75, y = 0.25, 440 Hz | 660 Hz) the output peak is at
  495.0 Hz = 0.75·440 + 0.25·660 exactly. A per-bin phase-difference estimate of the 660 Hz sine's leakage in the
  440 Hz bins is aliased to 660 − sr/hop = 487.7 Hz (the hop limits unambiguous deviation to ±sr/(2·hop)), which
  would give 451.9 Hz. So each bin carries the frequency of the peak it belongs to, estimated at the peak's own bin
  where no aliasing occurs. Adding this "peak-region frequency" rule moves the 052/054 candidate error from
  14–16 dB to 0.9–2 dB. (INFERRED.)
- Silent bins. A bin with zero amplitude has phase 0, so a plain phase-difference estimate is ω_k wrapped to the
  nearest multiple of 2π/hop. The sine | silence case `R:063_C_S02` (Y = y = 0.5) renders a single component at
  392.3 Hz = wrapped(0.5·440 + 0.5·0): consistent with the silent stream contributing frequency 0 (or any even
  multiple of 2π/hop) uniformly across bins; a per-bin wrapped estimate would split the peak (candidate without
  the guard: −4.9 dB; with the silent stream at frequency 0: −30 dB). (INFERRED: silent bins → ω = 0.)

## 6. Absolute vs deviation frequencies; where the energy goes (Q5, Q11)

`Proc (-G)` writes `Fre(SO)`, a frequency, with no mention of bin centres.

**Measured.** `R:061_C_S01` (Y = 0.5, y = 0): output at 392.3 Hz, i.e. 220 Hz wrapped into the 440 Hz bins' range
(±sr/(2·hop)); a deviation model predicts 440 Hz. `R:062` (Y = y = 1): 410.9 Hz = wrapped(1100). `R:052`–`054`:
wrapped(Y·440 + y·660) to 0.1 Hz. **Absolute frequencies (MEASURED).** Energy stays in the amplitude source's
bins; the mixed frequency only drives those bins' phase advance per hop, which is why it wraps modulo sr/hop
(**Q11: wrapped, MEASURED**). This is a plain consequence of DAFx10 eq. 6 with Rs = Ra.

## 7. Transient preservation: Röbel's method in full

### 7.1 The per-peak centre of gravity (DAFx03 eqs. 1–4, ICMC03 eqs. 1–3)

> S_h(w, t_m) = A(w, t_m) e^{jφ(w, t_m)} (1)
> t_cg = ∫ t s_h(t, t_m)² dt / ∫ s_h(t, t_m)² dt (2) = ∫ −∂φ(w, t_m)/∂w · A(w, t_m)² dw / ∫ A(w, t_m)² dw (3)
> t_cg = ∫_{w_l}^{w_h} −∂φ/∂w · A² dw / ∫_{w_l}^{w_h} A² dw (4), "where w_l and w_h are the positions of the
> amplitude minima below and above the current maximum respectively."

"the differentiation of the phase with respect to frequency, the group delay, is equal to the time reassignment
operator which is calculated efficiently by means of a Fourier transform (or DFT) of the signal using a modified
analysis window [7]" and, in §5, eq. (9):
−∂φ/∂w = −Re{ S_h(w) · S_hT(w) } / |S_h(w)|², "where … S_hT … the Fourier transforms of the signal s using the
windows h and hT … The window hT is obtained from the analysis window h by multiplication with a time ramp having
its origin in t_m." Eq. (10) notes the energy derivative uses h_d (the window derivative) instead and is
"qualitatively similar".

*(Note: eq. 9 as typeset lacks the conjugate; the standard reassignment formula is Re{S_hT · conj(S_h)}/|S_h|²,
which is what spec §4.6 already uses.)*

"We denote … the time origin is moving and is always in the center of the analysis window." For a stationary
partial "the phase will be constant and, therefore, the COG is 0. For a partial that is starting inside the
analysis window the COG is located to the right of the window center" (ICMC03 §2).

### 7.2 Thresholds Ce and Cs

DAFx03 §2.2: "the COG that is related to a linear ramp just starting at the left side of the analysis window has
been selected as threshold Ce … we analyzed triangular, hamming, and blackman windows … the center of the attack
transient is properly positioned close to the window center if the COG is close to the COG of a linear ramp
starting exactly on the left side of the analysis window (window position equals 100%)." Figure 1 marks Ce for
rectangular and Hann windows. ICMC03 §2 gives the number: "As threshold Ce we use a displacement of the COG of
4.4% of the signal window for which we conclude from fig. 1 that all types of transients would at least cover 60%
of the window."

DAFx03 §3: "probability of a spectral peak to have COG > Cs = K·Ce with K ≥ 1. … an increase in K decreases the
sensitivity of the algorithm and is the major means to control the robustness". §4: "for the noise free case the
maximum COG normalized by the analysis window is 0.5 and for maximum robustness Cs should be close to this value"
; K was varied "from 1 up to 4.3"; the castanet example (fig. 3) used K = 1.5. ICMC03 §3 swept "Cs ranging from
5% up to 27% of the window size", saturating "with nearly 99% correct detections for Cs = 0.08".

`Trans (-td_thresh)`: "(Def: 1.4) adjust threshold of peak mean time (center of gravity of the energy of the
signal related to the peak) to detect a transient peak . The mean time to end a transient is related to the mean
time of a simple ramp covered by the analysis window. The amount of access mean time to detect a start of a
transient is determined by td_thresh. … The parameter is required to be above 1 … a range between 1.2 2.5 is
usually reasonable."

**Implication.** `-td_thresh` is K; Ce ("mean time of a simple ramp covered by the analysis window") is
window-dependent and should be computed for the Hann window from the ramp model rather than taken as 4.4 % (the
4.4 % figure is for the window of ICMC03's fig. 1). Defaults: K = 1.4, Cs = 1.4·Ce. The Max external exposes none
of the `-td_*` flags, so the CLI defaults are the only candidate values (INFERRED).

### 7.3 Band statistics (DAFx03 §3 eqs. 5–8, ICMC03 §3)

> σ² = p(1 − p)N (5); n = pN ± Gσ (6);
> p_c = [G²N_c + 2n_cN_c − G√(N_c(G²N_c + 4n_cN_c − 4n_c²))] / [2N_c(G² + N_c)] (7)
> p_h = [G²N_h + 2n_hN_h + G√(N_h(G²N_h + 4n_hN_h − 4n_h²))] / [2N_h(G² + N_h)] (8)
> "An attack transient is detected if in any of the frequency bands the transient probability in the current
> frames p_c is larger than the transient probability in the frame history p_h."

"we divide the spectrum into frequency bands with equal bandwidth and for each band estimate a statistical model
that describes the probability of a transient peak using a short history of F_h frames. … compare this
probability with the number of transient peaks in the last F_c frames." "The number of independent events N …
is simply the bandwidth of the frequency bands divided by peak bandwidth according to the length of the analysis
window and multiplied by the number of frames, F_c or F_h respectively." Experiments: F_h = 8 ("all frames that
are covered by the analysis window … the window step is the eights part of the window"), F_c = 2, bandwidth
1500 Hz (tried 1100–4400 Hz; ICMC03 used 3000 Hz), G ∈ [1.5, 3.5] with "G = 2 is a reasonable setting" (ICMC03:
G = 3).

`Trans`: `-td_G` "(Def: 2.5) confidence factor … The value denotes the access of the transient peak frequency
estimated in previous frames in terms of the standard deviation." `-td_nument` "(Def: 10) smallest bandwidth used
for the statistical monitoring … specified in terms of the mainlobe width of a stationary sinusoidal peak …
a set of bandwidths covering the bandwidth specified via -td_nument up to the width of the complete frequency band
used for transient detection (-td_band) will be used." `-td_band` "(Def: 0,sample rate/2)". `-td_int` "(Def: 5)
… 5 | require a transient peak to have signal duration below the duration of the analysis window" (modes 1–4 widen
the COG calculation to at least a stationary peak's width). `-td_minoff` (Def 0), `-td_mina` (Def 0),
`-td_minren` (Def 0), `-td_evstre` (Def 1): all off by default. `-td_nosync` default: channels synchronised.

**Implication.** The shipped detector is the paper's with these defaults: G = 2.5; band width = 10 stationary
mainlobes (Hann: 10 × 4 bins = 40 bins ≈ 1.7 kHz at 1024/44.1 kHz, close to the paper's 1500 Hz) *plus* a ladder
of wider bands up to the full band; F_h = frames spanning one window (= overlap), F_c presumably 2; peaks must be
shorter than the window (`-td_int 5`). F_c is not documented (UNKNOWN; take 2 from the paper).

### 7.4 Transient-set collection, reinitialisation, amplitude compensation

DAFx03 §2.1: "If the COG is above the threshold we assume … reinitialization of the phase is still not
appropriate. Because we are in front of an attack we may, however, without perceivable consequences reuse the
frequency and amplitude values estimated in the same bin in the previous frame for phase vocoder processing. If the
COG falls below Ce … we reinitialize the phase for the related bins and restart with phase vocoder processing in
the next frame. … Due to the fact that the previous frames did not contribute to the transient its amplitude will
be slightly to low which can be compensated by increasing the amplitude of the reinitialized bins by 50%."

DAFx03 §3: "Until the end of the attack event is detected all peaks that have a COG above Cs are collected into a
set of transient bins. This set is non contracting and bins stay in the set even if their COG falls below the
threshold. The attack is finished when the spectral energy of the bins having a COG above Ce in the current frame
is smaller than half the spectral energy contained in the set of bins marked as transient. In this case the phases
of all bins in the transient set are reinitialized. The transient collection ensures that all parts of the same
attack are reinitialized in the same frame".

`Trans (-td_ampfac)`: "(Def: 1.) … since 2.94.9 the amplitude restart compensatin is controlled automatically
taking into account the oversampling or framestep. Now, td_ampfac is will mutliply to the automatically derived
value". `-td_relax` (Def −1: no relaxation), `-td_relaxto` (Def 1).

**Implication.** The +50 % of the paper has become an overlap-dependent automatic factor (UNKNOWN value; the
paper's +50 % was measured at overlap 8). Round 2 measures the output click amplitude vs overlap with transients
on. `R:133_F_S06` (1024/0/4, transients on): the output clicks are exact 2-sample copies at a fixed delay of 1473
samples with amplitude 0.34–0.45 of the input 0.5.

### 7.5 Transients in cross mode

`Proc (-cross_ps)`: "If transient synchronization is enabled a similar treatment is applied to the phase
synchronization due to transient events." `Proc (-P)`: "-P applies to the first track and -p to the second track."
Nothing says which track's detector drives reinitialisation in cross mode (UNKNOWN). Round-1 grid F: clicks in the
left stream with transients on are reproduced sharply (`R:133`); clicks in the right stream with preset 3
(amplitude left, frequency right) are not (`R:163`, attack share unchanged), but preset 3 gives the clicks no
amplitude path, so this does not settle the question. Round-2 group I repeats it with preset 2/4 and `x = 1`.

## 8. Shape-invariant mode and phase randomisation (for completeness)

`Shape (-shape)` is off by default and "can only be applied to sounds containing only one sound source"; it
requires the VUF (`VUF`) and phase randomisation (`Rand`). `Rand`: randomisation is applied "either … in shape
invariant processing (-shape) … [or] as an effect" (`-rnd_force`, default off). `DAFx10` describes the SOLA-like
phase update (eq. 7) for speech. None of this is exposed by `supervp.cross~` and nothing in the renders suggests
randomised phases (identity nulls at −80 to −118 dB). **Out of scope** for the plugin (DECISION).

## 9. Latency, vector size and the `windowsize 2048` at startup

**Sources.** `maxref (getlatency)`: "Output i/o latency in ms (latency <float: latency>)". `maxhelp`: "keep i/o
vector size close to hop size", next to an `adstatus iovs` menu. `log`: at startup `windowsize 2048`, `latency
3136`; after the first case `latency 1600` for 1024/0/4, 1856 with transients on; `reinitialized` is logged on
every window change and on every `transients` toggle. DAFx10 §1: "The latency of the algorithm is related to the
fact that at least one analysis window needs to be present for analysis before the algorithm can start working".

**Measured.** Despite the "ms" in the reference, the values are samples: 1600 = 1024 + 2·256 + 64. For every
power-of-two configuration reported = window + 2·hop + 64 (`log`: 832/704, 1600/1344, 3136/2624, 6208/5184).
The actual input-to-output delay in the renders is window + hop (1280 at 1024/0/4, with a −118 dB null;
first click of every S06 identity render at exactly window + hop, `R:088`, `096`, `098`, `112`, `120`, …).
With transients on the delay is 1473 at 1024/0/4 (`R:133` clicks; `R:153` pink-noise null −36.5 dB; `R:173`),
reported 1856.
For window 1250 the delay is 1920 (overlap 4) and 1600 (overlap 8), equal to the reported values; these are
64·30 and 64·25.

**Interpretation.** The 64 is most plausibly Max's signal vector size (default 64); the "+1 hop" is a scheduling
margin, and the reported figure is a safe upper bound rather than the true delay. Paul should read the I/O and
signal vector sizes from Options → Audio Status to confirm (see the closing summary). The startup `windowsize
2048` contradicts the object box (`supervp.cross~ 2 1024 0 4`): the external appears not to apply its creation
arguments until a `windowsize` message arrives, or reports a stale internal value. The harness always sends
`windowsize/fftover/oversamp` before the first case, so the renders are unaffected. For the plugin it is only a
note: never trust creation-argument defaults; set the window explicitly at start.

## 10. Silence and the frozen synthesis phase (new, MEASURED)

In the identity renders of clicks (`R:017`, `R:128`, …) the first click after `reset` is reproduced exactly
(2 samples, 0.501 vs 0.5, at delay 1280) but every later click lands displaced by up to ±520 samples with an
amplitude reduced by the window's self-correlation at that displacement. The displacements follow
Δ_k ≡ Δ_{k−1} + (p_{k−1} mod hop) (mod hop), where p is the click position; a recurrence fitted to within ±2 samples
on all 12 clicks (see §2b analysis in the closing summary). This is what a phase vocoder does if, while a bin's
output amplitude is zero, its synthesis phase is *not advanced* but its stored analysis phase is overwritten with
the zero bin's phase (0): the next non-silent frame then inherits a stale linear phase, i.e. a time shift. The
same mechanism scrambles the decaying-noise bursts of S09 (identity null −2.7 dB, `R:168`) while stationary
material is exact. With transients on the clicks are re-anchored by reinitialisation and all land at the same
delay (`R:133`). Phase 3 must reproduce this rule for the harness tests to null; it is inaudible on real material
that never reaches digital silence. Round-2 group L (clicks over a −80 dB floor) tests whether the rule is "exactly
zero" or a threshold.

## 11. Open items after round 2 (2026-11-16, 197 further renders)

| Item | Status | Result |
| --- | --- | --- |
| cross_ps threshold | MEASURED | Sync off only at r = 0.5, on from r = 0.6 (`R:201–224`); the external's cross_ps is effectively 0.5 |
| cross_ps disconnection function | UNKNOWN | Locking candidate fits r = 0.9 (0.07 dB), degrades to 11 dB at r = 0.7; fitted in Phase 3 |
| `phasesync` = ps_fac | INFERRED (strong) | 0 = off at every r; 0.25/0.5/1 identical except small sideband differences at r = 0.8 |
| Hop for non-integer window/overlap | MEASURED | Average hop = window/overlap exactly (sideband spacing: 312.5, 341.3, 187.5, 437.5 …); frames on a fractional grid |
| Delay rule for non-power-of-two windows | MEASURED (table), no formula | spec §3.4; brute force over window/hop/FFT/64 combinations finds no closed form |
| Delay with transients on | MEASURED | + window/8 + 1 for power-of-two windows, all overlaps (`R:275–306`) |
| Which stream's transients count | MEASURED/INFERRED | Preserved when the sync (frequency) track carries them (`R:308` vs `R:310`); detection seems to see the amplitude path (`R:313/314`) |
| Amplitude restart factor | MEASURED (data) | Click ratios 0.6–1.1 depending on grid position; fitted in Phase 3 |
| Silence rule | MEASURED | Exact zeros only (`R:387`: −80 dB floor restores the exact identity) |
| Phase-sync audibility, one source | MEASURED | None: `phasesync` 0 and 0.5 give identical output (`R:394–397`) |
| Max vector sizes | open | Paul to read Audio Status |
