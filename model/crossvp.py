"""Reference model of the cross-synthesis phase vocoder (Phase 3).

A frame-level, float64, deliberately plain implementation of what `spec.md` §9 describes. Every rule carries the
tag of its source ([K] documentation/paper, [M] measured in harness/renders, [I] inferred, [D] project decision);
`PROVENANCE.md` has the full citations. Nothing here is derived from IRCAM binaries.

The model is written so that it maps one-to-one onto the real-time C++ engine (Phase 4): a `CrossVocoder`
object holds the per-bin state and is fed one analysis frame per hop; the driver `render()` walks the hop grid
over whole signals and overlap-adds the synthesis frames.

Parameters (`Params`) are the plugin's: X, Y, x, y, q, e, phasesync, transients, window, fftover, overlap.
Model-fitting knobs that are not user parameters live in `Tuning` with their fitted/default values.
"""
from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np


# ----------------------------------------------------------------------------- parameters

@dataclass
class Params:
    X: float = 1.0          # amp left        [K -G]
    Y: float = 1.0          # freq left
    x: float = 0.0          # amp right
    y: float = 0.0          # freq right
    q: float = 0.0          # product factor
    e: float = 0.5          # product exponent CE [K -cross_exp]
    phasesync: float = 0.5  # = -ps_fac, 0 = synchronisation off [I spec 4.5]
    transients: bool = False  # = -P1 [K -P]
    window: int = 1024
    fftover: int = 0
    overlap: float = 4.0


@dataclass
class Tuning:
    """Non-user constants. Values marked 'fit' were fitted to renders in Phase 3; others come from the sources."""
    window_type: str = "hann"          # [M Q1]
    periodic_window: bool = True       # fit: periodic (DFT-even) Hann vs symmetric
    grid: str = "round"                # frame centre = round(u * hop) for fractional hops (fit; [M sidebands])
    cross_ps: float = 0.5              # [I] synchronisation off only for equal frequency weights (R:201-224)
    disconnect: str = "none"           # fit: how locked bins are released as r falls towards 1 - cross_ps
    setrule: str = "region"            # fit: which bins form a peak's synchronised set (see _peak_sets)
    set_min_radius: int = 1            # fit: master's neighbours always belong to the set
    unset_perbin: bool = True          # fit: bins outside every set use per-bin estimates [I R:217]
    radius_k: float = 2.5              # fit: set radius = min_radius + radius_k * phasesync * halflobe * frac(r)
    lock_at_ps0: bool = True           # fit: with phasesync 0 the radius-1 set is still phase-locked
    silent_freeze: bool = True         # [M spec 4.9] synthesis phase not advanced while output amplitude == 0
    silent_freq_zero: bool = True      # [I spec 4.3] silent spectrum contributes frequency 0
    region_freq: bool = True           # [I spec 4.3] every bin takes the frequency estimated at its peak bin
    td_thresh: float = 1.4             # [K -td_thresh] Cs = td_thresh * Ce
    td_G: float = 2.5                  # [K -td_G]
    td_nument: int = 10                # [K -td_nument] band width in stationary mainlobes
    td_Fc: int = 2                     # [K DAFx03 §4] frames in the "current" statistic
    td_count: str = "slots"            # fit: count peak-wide slots with COG > Cs in the band statistic
    td_int_width: float = 0.0          # [K -td_int 5] region width requirement (×peak width); 0 = off (hurt R:276/279)
    amp_restart: float = 0.0           # 0 = overlap-dependent fit 1.18 + 0.56/overlap (1.32 at 4, 1.25 at 8;
                                       # paper: +50 % at step = window/8) [K DAFx03 §2.1; Trans -td_ampfac; M R:295-305]
    grid_offset: int = 0               # fit: frame-grid offset (samples) relative to the stream start
    grid_offset_tr: int = 0            # with transients on the external's grid phase differs per configuration
                                       # (fitted 24-190 samples on R:295-305); an implementation artefact, left at 0


# ----------------------------------------------------------------------------- helpers

PEAK_TOL = 1e-9   # relative tolerance of the peak test (see peaks_and_regions)


def princarg(p):
    return (p + np.pi) % (2 * np.pi) - np.pi


def make_window(name: str, n: int, periodic: bool) -> np.ndarray:
    """Analysis = synthesis window [K -J]. Hann [M Q1]; others kept for experiments."""
    m = n if periodic else n - 1
    k = np.arange(n)
    if name == "hann":
        return 0.5 - 0.5 * np.cos(2 * np.pi * k / m)
    if name == "hamming":
        return 0.54 - 0.46 * np.cos(2 * np.pi * k / m)
    if name == "blackman":
        return 0.42 - 0.5 * np.cos(2 * np.pi * k / m) + 0.08 * np.cos(4 * np.pi * k / m)
    raise ValueError(name)


def mainlobe_halfwidth_bins(name: str) -> float:
    """Half-width of the window's main lobe in bins of an unpadded FFT (Hann: 2) [K -ps_fac]."""
    return {"hann": 2.0, "hamming": 2.0, "blackman": 3.0}[name]


def nfft_for(window: int, fftover: int) -> int:
    """Smallest power of two >= window * 2^fftover [K -N, -Np]."""
    n = window * (2 ** fftover)
    return 1 << (n - 1).bit_length()


def peaks_and_regions(a: np.ndarray):
    """Local maxima of a magnitude spectrum and the region of each: the bins between the magnitude minima
    surrounding the maximum [K DAFx03 eq. 4]. Returns (peak_index, region_of_bin) with region_of_bin[k] = peak
    index owning bin k (-1 if the spectrum has no peak)."""
    nb = len(a)
    owner = np.full(nb, -1, dtype=int)
    # a numerical tie is not a peak: rounding bumps on a monotonic spectrum (a click) must not create masters,
    # and the C++ engine's FFT rounds differently [D: tolerance 1e-9 relative]
    tol = PEAK_TOL * a[1:-1]
    inner = (a[1:-1] - a[:-2] > tol) & (a[1:-1] - a[2:] >= -tol)
    pk = np.nonzero(inner)[0] + 1
    if nb > 1 and a[0] - a[1] > PEAK_TOL * a[0]:
        pk = np.concatenate([[0], pk])          # a maximum at DC counts (a click's spectrum has only that one)
    if nb > 1 and a[-1] - a[-2] > PEAK_TOL * a[-1]:
        pk = np.concatenate([pk, [nb - 1]])
    if len(pk) == 0:
        return pk, owner
    # minima between consecutive peaks
    bounds = np.empty(len(pk) + 1, dtype=int)
    bounds[0] = 0
    bounds[-1] = nb
    for i in range(len(pk) - 1):
        lo, hi = pk[i], pk[i + 1]
        bounds[i + 1] = lo + int(np.argmin(a[lo:hi + 1]))
    for i, p in enumerate(pk):
        owner[bounds[i]:bounds[i + 1]] = i
    return pk, owner


# ----------------------------------------------------------------------------- the vocoder

class CrossVocoder:
    """One channel of cross synthesis. Feed `analyse(frameL, frameR)` once per hop (frames already cut at the
    frame centre, un-windowed), then `synthesise()` returns the windowed synthesis frame to overlap-add."""

    def __init__(self, p: Params, t: Tuning = Tuning()):
        self.p, self.t = p, t
        self.N = p.window
        self.nfft = nfft_for(p.window, p.fftover)
        self.hop = p.window / p.overlap                 # may be fractional [M sidebands]
        self.w = make_window(t.window_type, self.N, t.periodic_window)
        self.half = self.N // 2
        self.nb = self.nfft // 2 + 1
        self.wk = 2 * np.pi * np.arange(self.nb) / self.nfft
        self.halflobe = mainlobe_halfwidth_bins(t.window_type) * (self.nfft / self.N)  # in FFT bins
        # transient detection [K DAFx03 eqs. 4, 9]: time-ramp window for the group delay, Ce from a linear ramp
        self.ramp = np.arange(self.N) - self.half                 # time origin at the frame centre
        self.Ce = self._ramp_cog()                                # fraction of the window
        self.Cs = t.td_thresh * self.Ce                           # [K -td_thresh]
        self.peak_width = mainlobe_halfwidth_bins(t.window_type) * 2 * (self.nfft / self.N)   # bins per peak
        band = t.td_nument * self.peak_width                      # [K -td_nument]
        self.bands = []
        while band <= self.nb:                                    # ladder of band widths up to the full band
            edges = np.arange(0, self.nb + 1, int(band))
            if edges[-1] != self.nb:
                edges = np.append(edges, self.nb)
            self.bands.append(edges)
            band *= 2
        self.bands.append(np.array([0, self.nb]))
        self.reset()

    def _ramp_cog(self) -> float:
        """COG (fraction of the window) of a linear ramp starting at the window's left edge, the threshold Ce
        at which the attack sits close enough to the centre to reinitialise [K DAFx03 §2.2]."""
        s = self.w * (np.arange(self.N) / self.N)
        e = s ** 2
        return float(np.sum(self.ramp * e) / np.sum(e) / self.N)

    def reset(self):
        nb = self.nb
        self.prev_phase = [np.zeros(nb), np.zeros(nb)]
        self.prev_freq = [self.wk.copy(), self.wk.copy()]
        self.synth_phase = np.zeros(nb)
        self.first = True
        self.last_hop = self.hop
        # transient detector state (per stream index 0/1)
        self.td_hist = []                 # per frame: list of (band index arrays of transient peak counts)
        self.td_set = np.zeros(nb, bool)  # bins collected into the current attack [K DAFx03 §3]
        self.td_inattack = False
        self.td_prev_amp = [np.zeros(nb), np.zeros(nb)]
        self.td_detections = 0
        self.td_reinits = 0
        self.td_frames = 0

    # --- analysis -----------------------------------------------------------------------------------------
    def _spectrum(self, frame: np.ndarray):
        """Zero-phase windowed FFT: window centred at the FFT origin so phases refer to the frame centre [K]."""
        buf = np.zeros(self.nfft)
        buf[:self.N] = frame * self.w
        return np.fft.rfft(np.roll(buf, -self.half))

    def _estimate(self, X: np.ndarray, s: int, hop_used: float):
        """Amplitude, phase and instantaneous frequency of stream s.
        Frequency: phase difference against the previous frame [K DAFx10 eq. 5; M exact identity], then
        propagated from each peak bin to its whole region [I spec 4.3]; a silent spectrum contributes 0 [I]."""
        a = np.abs(X)
        ph = np.where(a > 0, np.angle(X), 0.0)             # silent-bin phase is 0 by definition [I spec 4.9]
        if self.first:
            om = self.wk.copy()
        else:
            om = self.wk + princarg(ph - self.prev_phase[s] - hop_used * self.wk) / hop_used
        self.prev_phase[s] = ph
        if self.t.silent_freq_zero:
            om = np.where(a > 0, om, 0.0)                  # silent bin -> frequency 0 [I spec 4.3, R:063]
        pk, owner = peaks_and_regions(a)
        if self.t.region_freq:
            if len(pk) == 0:
                om_r = np.zeros_like(om) if self.t.silent_freq_zero else om
            else:
                om_r = om[pk[owner]]
                om_r[owner < 0] = 0.0
        else:
            om_r = om
        return a, ph, om, om_r, pk, owner

    def analyse(self, frameL: np.ndarray, frameR: np.ndarray, hop_used: float | None = None):
        """One hop. Three bin states exist in the renders (spec 4.5, R:201-224):
          - bins in a peak's *set* and phase-locked to the master (identity locking);
          - bins in the set but released by the cross_ps rule: same mixed frequency, own phase propagation;
          - bins outside every set: per-bin estimates for both streams, own phase propagation."""
        p, t = self.p, self.t
        hop_used = self.hop if hop_used is None else hop_used
        XL, XR = self._spectrum(frameL), self._spectrum(frameR)
        aL, phL, omL_bin, omL, pkL, ownL = self._estimate(XL, 0, hop_used)
        aR, phR, omR_bin, omR, pkR, ownR = self._estimate(XR, 1, hop_used)
        ref = 0 if p.Y >= p.y else 1
        reinit = np.zeros(self.nb, bool)
        if p.transients and p.phasesync > 0:
            # detection and preservation run on the synchronisation (frequency) track [I spec 4.6, R:307-316]
            if ref == 0:
                aL, omL, reinit = self._transients(frameL, XL, aL, phL, omL, pkL, ownL, 0)
            else:
                aR, omR, reinit = self._transients(frameR, XR, aR, phR, omR, pkR, ownR, 1)

        # mixing [K -G]: region frequencies by default [I spec 4.3]
        a_out = p.X * aL + p.x * aR + p.q * (aL * aR) ** p.e
        om_out = p.Y * omL + p.y * omR

        sync_on = (p.Y + p.y) > 0
        r = max(p.Y, p.y) / (p.Y + p.y) if (p.Y + p.y) > 0 else 1.0
        if r < 1 - t.cross_ps + 1e-12:
            sync_on = False
        inset = np.zeros(self.nb, bool)
        kp = np.zeros(self.nb, int)
        if sync_on:
            a_ref, ph_ref, om_ref_bin, pk_ref, own_ref = (aL, phL, omL_bin, pkL, ownL) if ref == 0 else (aR, phR, omR_bin, pkR, ownR)
            if len(pk_ref):
                kp = pk_ref[np.clip(own_ref, 0, None)]
                inset = self._peak_sets(om_ref_bin, kp, own_ref, hop_used)
                # the region of an edge maximum (DC, Nyquist) is not a sinusoidal peak's set: its bins propagate
                # per bin (fit: clicks after digital silence are displaced, not re-anchored, R:017; pink noise 027)
                inset &= (kp > 0) & (kp < self.nb - 1)
            if t.unset_perbin:
                # bins outside every set use their own per-bin estimates for both streams [I R:217]
                om_out = np.where(inset, om_out, p.Y * omL_bin + p.y * omR_bin)
        else:
            # synchronisation off (equal weights): per-bin estimates, no locking [M R:062]
            om_out = p.Y * omL_bin + p.y * omR_bin

        # horizontal phase propagation [K DAFx10 eq. 6], frozen for silent output bins [M spec 4.9]
        if self.first:
            self.synth_phase = (phL if ref == 0 else phR).copy()
            self.first = False
        else:
            adv = self.synth_phase + hop_used * om_out
            self.synth_phase = np.where(a_out > 0, adv, self.synth_phase) if t.silent_freeze else adv

        # vertical synchronisation: identity locking of set bins to their master [K -P, -ps_fac, Laroche-Dolson]
        if sync_on and (p.phasesync > 0 or t.lock_at_ps0) and inset.any():
            locked_mask = inset.copy()
            locked_mask[pk_ref] = False
            if t.disconnect != "none":
                locked_mask &= self._disconnect_mask(kp, r)
            locked = self.synth_phase[kp] + (ph_ref - ph_ref[kp])
            self.synth_phase = np.where(locked_mask, locked, self.synth_phase)

        if reinit.any():
            # phases of the transient set restart from the analysis, amplitude compensated [K DAFx03 §2.1, §3]
            ph_src = phL if ref == 0 else phR
            self.synth_phase[reinit] = ph_src[reinit]
            a_out = a_out.copy()
            a_out[reinit] *= (t.amp_restart if t.amp_restart > 0 else 1.18 + 0.56 / p.overlap)
        self.a_out = a_out
        return a_out

    def _peak_sets(self, om_bin, kp, owner, hop_used):
        """Which bins belong to a peak's synchronised set [K -ps_fac]. Rules under test (Tuning.setrule):
          'region'      : every bin of the magnitude region (candidates.py behaviour)
          'dev'         : |omega(k) - omega(kp)| <= phasesync * half-mainlobe, plus the two neighbours of the master
          'devmod'      : same, deviation taken modulo the frame rate 2*pi/hop (phase-increment comparison)"""
        t, p = self.t, self.p
        rule = t.setrule
        inregion = owner >= 0
        if rule in ("region", "region_always"):
            return inregion
        if rule == "radius":
            # bins within a distance of the master that shrinks with the relative weight r and grows with
            # phasesync [K -ps_fac, -cross_ps; fit on R:201-224, 052/054]
            r = max(p.Y, p.y) / (p.Y + p.y)
            frac = max(0.0, (r - (1 - t.cross_ps)) / t.cross_ps)
            radius = t.set_min_radius + t.radius_k * p.phasesync * mainlobe_halfwidth_bins(t.window_type) * frac
            dist = np.abs(np.arange(self.nb) - kp) / (self.nfft / self.N)
            return inregion & (dist <= radius + 1e-9)
        limit = p.phasesync * self.halflobe * (2 * np.pi / self.nfft)
        dev = om_bin - om_bin[kp]
        if rule == "devmod":
            dev = princarg(dev * hop_used) / hop_used
        near = np.abs(np.arange(self.nb) - kp) <= t.set_min_radius * (self.nfft / self.N)
        return inregion & ((np.abs(dev) <= limit) | near)

    def _transients(self, frame, X, a, ph, om_r, pk, owner, s):
        """Röbel's transient detection and preservation on stream s [K DAFx03 §2-3, ICMC03 §2-3; Trans defaults].
        Returns (a_mod, om_mod, reinit_mask): amplitude/frequency with the pre-attack rule applied, and the
        bins whose phase must be reinitialised from the analysis in this frame."""
        t = self.t
        nb = self.nb
        reinit = np.zeros(nb, bool)
        if len(pk) == 0:
            self.td_hist.append(np.zeros(nb, bool))
            return a, om_r, reinit
        # group delay per bin (time reassignment) and per-peak COG as a fraction of the window
        buf = np.zeros(self.nfft)
        buf[:self.N] = frame * self.w * self.ramp
        XT = np.fft.rfft(np.roll(buf, -self.half))
        e = a ** 2
        gd = np.real(XT * np.conj(X)) / np.maximum(e, 1e-30)
        cog_num = np.bincount(owner[owner >= 0], weights=(gd * e)[owner >= 0], minlength=len(pk))
        cog_den = np.bincount(owner[owner >= 0], weights=e[owner >= 0], minlength=len(pk))
        cog = cog_num / np.maximum(cog_den, 1e-30) / self.N
        cog_bin = cog[np.clip(owner, 0, None)]
        cog_bin[owner < 0] = 0.0
        above_cs = cog_bin > self.Cs
        above_ce = cog_bin > self.Ce
        if t.td_int_width > 0:
            # -td_int 5: a transient peak must be shorter than the window, i.e. broader than a stationary
            # sinusoid's peak; narrow regions cannot be transient events [K Trans -td_int; fit on R:275]
            width = np.bincount(owner[owner >= 0], minlength=len(pk))
            broad = (width[np.clip(owner, 0, None)] >= t.td_int_width * self.peak_width) & (owner >= 0)
            above_cs &= broad
        is_peak = np.zeros(nb, bool)
        is_peak[pk] = True
        # transient events of this frame: peaks (paper) or every bin of a transient peak's region (fit: a click
        # has a flat spectrum without peaks, yet the external detects it, R:297)
        if t.td_count == "slots":
            # the band is partitioned into slots one peak wide; a slot is a transient event when the COG of its
            # own bins exceeds Cs [K DAFx03 §3: "bandwidth divided by peak bandwidth"; fit: detects clicks]
            nslot = int(np.ceil(nb / self.peak_width))
            slot = np.minimum((np.arange(nb) / self.peak_width).astype(int), nslot - 1)
            snum = np.bincount(slot, weights=gd * e, minlength=nslot)
            sden = np.bincount(slot, weights=e, minlength=nslot)
            scog = snum / np.maximum(sden, 1e-30) / self.N
            hit = np.zeros(nb, bool)
            centres = np.minimum((np.arange(nslot) * self.peak_width + self.peak_width / 2).astype(int), nb - 1)
            hit[centres] = scog > self.Cs
        else:
            hit = (is_peak & above_cs) if t.td_count == "peaks" else above_cs
        # binomial band statistics [K DAFx03 eqs. 5-8]: current F_c frames against the history of one window
        self.td_hist.append(hit)
        Fh = int(round(self.p.overlap))
        hist = self.td_hist[-(Fh + t.td_Fc):-t.td_Fc] if len(self.td_hist) > t.td_Fc else []
        cur = self.td_hist[-t.td_Fc:]
        detected = False
        if len(hist) >= 1:
            G = t.td_G
            for edges in self.bands:
                nc = np.add.reduceat(np.sum(cur, axis=0), edges[:-1])
                nh = np.add.reduceat(np.sum(hist, axis=0), edges[:-1])
                width = np.diff(edges)
                per = self.peak_width if t.td_count in ("peaks", "slots") else 1.0
                Nc = width / per * len(cur)
                Nh = width / per * len(hist)
                pc = (G * G * Nc + 2 * nc * Nc - G * np.sqrt(np.maximum(Nc * (G * G * Nc + 4 * nc * Nc - 4 * nc * nc), 0))) / (2 * Nc * (G * G + Nc))
                ph_ = (G * G * Nh + 2 * nh * Nh + G * np.sqrt(np.maximum(Nh * (G * G * Nh + 4 * nh * Nh - 4 * nh * nh), 0))) / (2 * Nh * (G * G + Nh))
                if np.any(pc > ph_):
                    detected = True
                    break
        if detected and not self.td_inattack:
            self.td_inattack = True
            self.td_frames = 0
        if self.td_inattack:
            self.td_frames += 1
            self.td_set |= above_cs                   # non-contracting set [K DAFx03 §3]
            e_above = np.sum(e[above_ce])
            e_set = np.sum(e[self.td_set])
            if e_above < 0.5 * e_set:                 # attack finished: reinitialise the whole set
                reinit = self.td_set.copy()
                self.td_set[:] = False
                self.td_inattack = False
            elif self.td_frames > int(round(self.p.overlap)):
                # an "attack" lasting longer than the window is not a transient [K Trans -td_int 5]: drop it
                # (fit: without this a false detection on noise stalls and the stale-value rule runs away, R:275)
                self.td_set[:] = False
                self.td_inattack = False
        # pre-attack rule, inside a detected attack only: peaks still to the right of the centre reuse the
        # previous frame's amplitude and frequency [K DAFx03 §2.1; the statistics of §3 exist to keep noise out]
        a_mod, om_mod = a.copy(), om_r.copy()
        pre = self.td_inattack & self.td_set & above_ce & ~reinit
        self.td_detections += int(detected)
        self.td_reinits += int(reinit.any())
        a_mod[pre] = self.td_prev_amp[s][pre]
        om_mod[pre] = self.prev_freq[s][pre]
        self.td_prev_amp[s] = a.copy()
        self.prev_freq[s] = om_r.copy()
        return a_mod, om_mod, reinit

    def _disconnect_mask(self, kp, r):
        """Release locked bins far from their master as r falls towards 1 - cross_ps [K -cross_ps; function: fit]."""
        t = self.t
        dist = np.abs(np.arange(self.nb) - kp) / (self.nfft / self.N)   # distance in unpadded bins
        if t.disconnect == "linear":
            frac = (r - (1 - t.cross_ps)) / t.cross_ps
            return dist <= frac * self.halflobe * 2
        if t.disconnect == "radius1":
            return dist <= (1.0 if r < 0.8 else 99.0)
        if t.disconnect == "radius":
            # lock radius = min_radius + radius_k * phasesync * halflobe * frac(r), frac = 0 at the threshold, 1 at r = 1
            frac = max(0.0, min(1.0, (r - (1 - t.cross_ps)) / t.cross_ps))
            radius = t.set_min_radius + t.radius_k * self.p.phasesync * mainlobe_halfwidth_bins(t.window_type) * frac
            return dist <= radius + 1e-9
        raise ValueError(t.disconnect)

    # --- synthesis ----------------------------------------------------------------------------------------
    def synthesise(self) -> np.ndarray:
        Y = self.a_out * np.exp(1j * self.synth_phase)
        frame = np.roll(np.fft.irfft(Y, self.nfft), self.half)[:self.N]
        return frame * self.w                                    # synthesis window = analysis window [K -J]


# ----------------------------------------------------------------------------- offline driver

def model_delay(p: Params) -> int:
    """Delay the plugin reports: window + hop (+ window/8 + 1 with transients) [M spec 3.4]."""
    d = p.window + int(np.ceil(p.window / p.overlap))
    if p.transients:
        d += p.window // 8 + 1
    return d


def render(L: np.ndarray, R: np.ndarray, p: Params, t: Tuning = Tuning(), delay: int | None = None) -> np.ndarray:
    """Process whole signals. Frame u is centred at c_u = grid(u * hop) on the input timeline, anchored at
    sample 0 [M grid offset 0]. Output is aligned so that output[n] corresponds to input[n - delay]."""
    n = len(L)
    v = CrossVocoder(p, t)
    N, nfft, hop = v.N, v.nfft, v.hop
    pad = nfft + 2 * N
    Lp, Rp = np.concatenate([np.zeros(pad), L, np.zeros(pad)]), np.concatenate([np.zeros(pad), R, np.zeros(pad)])
    out = np.zeros(len(Lp) + N)
    wsum = np.zeros(len(Lp) + N)
    w2 = v.w ** 2
    u = 0
    prev_c = None
    while True:
        c_exact = u * hop + t.grid_offset + (t.grid_offset_tr if p.transients else 0)
        c = int(np.round(c_exact)) if t.grid == "round" else int(np.floor(c_exact))
        start = c + pad - v.half            # first sample of the frame on the padded timeline
        if start < 0:
            u += 1
            continue
        if start + N > len(Lp):
            break
        hop_used = hop if prev_c is None else (c - prev_c)
        v.analyse(Lp[start:start + N], Rp[start:start + N], hop_used=hop_used if prev_c is not None else None)
        fr = v.synthesise()
        out[start:start + N] += fr
        wsum[start:start + N] += w2
        prev_c = c
        u += 1
    y = out / np.maximum(wsum, 1e-12)
    y = y[pad:pad + n]
    d = model_delay(p) if delay is None else delay
    return np.concatenate([np.zeros(d), y])[:n]
