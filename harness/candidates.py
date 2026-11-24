#!/usr/bin/env python3
"""Candidate cross-synthesis renderers for model-in-the-loop comparison (Phase 2b measurement tool).

This is a measurement instrument, not the Phase 3 reference model. It renders a case through a small, explicit
phase-vocoder cross-synthesis with switchable ingredients (window type, frequency estimator, phase locking,
silent-bin rule, transient handling) so that analyse.py can ask: "which combination of ingredients reproduces
the supervp.cross~ render best?"  The answer settles spec.md Q1 (window type) and narrows the Phase 3 design.

Every ingredient is tagged with its source in spec.md / PROVENANCE.md. Nothing here is derived from IRCAM binaries.

Usage (standalone):
  python3 candidates.py 061_C_S01                      # score all candidates on one case
  python3 candidates.py 061_C_S01 --write              # also write renders_candidates/<case>__<cand>.wav
"""
import argparse
import csv
import itertools
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.signal import get_window

HERE = Path(__file__).resolve().parent

WINDOWS = {  # SuperVP's analysis window types (svphelpProcessing.html, -W). rect/triangle are not plausible here.
    "hann": "hann", "hamming": "hamming", "blackman": "blackman",
    "exactblackman": ("general_cosine", [7938 / 18608, 9240 / 18608, 1430 / 18608]),
}


def princarg(p):
    return (p + np.pi) % (2 * np.pi) - np.pi


def make_window(name, n):
    spec = WINDOWS[name]
    if isinstance(spec, tuple):
        return get_window((spec[0], spec[1]), n, fftbins=True)
    return get_window(spec, n, fftbins=True)


def nfft_for(win, fftover):
    """FFT size: smallest power of two >= window * 2^fftover (svphelpProcessing.html, -N / -Np)."""
    n = win * (2 ** fftover)
    return 1 << (n - 1).bit_length()


def hop_for(win, overlap):
    """Hop = window / overlap. Non-integer hops (window 1250) are UNKNOWN; floor is used here (spec Q2)."""
    return max(1, int(win // overlap))


def find_peaks(a):
    """Indices of local maxima of a magnitude spectrum, and the region of influence of each (midpoint rule,
    Laroche & Dolson 1999, identity phase locking)."""
    k = np.arange(1, len(a) - 1)
    pk = k[(a[1:-1] > a[:-2]) & (a[1:-1] >= a[2:])]
    if len(pk) == 0:
        return pk, None
    bounds = np.concatenate([[0], (pk[:-1] + pk[1:]) // 2 + 1, [len(a)]])
    return pk, bounds


def region_freq(a, om):
    pk, bounds = find_peaks(a)
    if bounds is None or a.max() <= 0:
        return np.zeros_like(om)
    out = np.zeros_like(om)
    for i, kp in enumerate(pk):
        out[bounds[i]:bounds[i + 1]] = om[kp]
    return out


def render(L, R, sr, win, fftover, overlap, X, Y, x, y, q, e,
           window="blackman", estimator="phasediff", locking="none", silent="freeze",
           lock_source="stronger", delay=None):
    """Render one case. Returns the output aligned so that output[n] corresponds to input[n] delayed by
    `delay` samples (default win + hop, the measured supervp.cross~ delay with transients off).

    Ingredients:
      window    : analysis = synthesis window (spec 4.2, KNOWN: -J same as analysis)
      estimator : 'phasediff' (Dolson 1986 / DAFx-10 eq. 5) or 'reassign' (Auger & Flandrin, current-frame only)
      locking   : 'none' or 'identity' (Laroche & Dolson 1999 identity phase locking, peaks from lock_source)
      silent    : what happens to the synthesis phase of a bin whose output amplitude is exactly 0:
                  'freeze' (phase not advanced; fitted to the S06 click renders) or 'advance' (plain PV)
      lock_source: 'stronger' = the stream with the larger frequency coefficient (svphelpProcessing, -cross_ps)
    """
    hop = hop_for(win, overlap)
    nfft = nfft_for(win, fftover)
    w = make_window(window, win)
    n = len(L)
    pad = np.zeros(nfft)
    Lp, Rp = np.concatenate([pad, L, pad]), np.concatenate([pad, R, pad])
    nfr = 1 + (len(Lp) - win) // hop
    nb = nfft // 2 + 1
    wk = 2 * np.pi * np.arange(nb) / nfft
    out = np.zeros(len(Lp) + nfft)
    wsum = np.zeros(len(Lp) + nfft)
    half = win // 2
    # derivative window for reassignment (time ramp centred on the frame centre is for COG; frequency
    # reassignment uses the window derivative)
    if estimator == "reassign":
        dw = np.gradient(w)
    prevL = prevR = None
    phi = np.zeros(nb)
    omL = wk.copy()
    omR = wk.copy()
    for u in range(nfr):
        s = u * hop
        specs = []
        dspecs = []
        for sig in (Lp, Rp):
            fr = np.zeros(nfft)
            fr[:win] = sig[s:s + win] * w
            specs.append(np.fft.rfft(np.roll(fr, -half)))
            if estimator == "reassign":
                fr[:win] = sig[s:s + win] * dw
                dspecs.append(np.fft.rfft(np.roll(fr, -half)))
        SL, SR = specs
        aL, aR = np.abs(SL), np.abs(SR)
        pL, pR = np.angle(SL), np.angle(SR)
        if estimator in ("phasediff", "region"):
            if prevL is not None:
                omL = wk + princarg(pL - prevL - hop * wk) / hop
                omR = wk + princarg(pR - prevR - hop * wk) / hop
            prevL, prevR = pL, pR
            if estimator == "region":
                # every bin takes the frequency estimated at the peak bin of the region it belongs to; bins
                # of a silent spectrum (no peak) take frequency 0 (fitted to 052/054/063 renders, spec Q5/Q6)
                omL, omR = region_freq(aL, omL), region_freq(aR, omR)
        else:  # frequency reassignment: omega = wk - Im{X_dw * conj(X)} / |X|^2
            DL, DR = dspecs
            omL = wk - np.imag(DL * np.conj(SL)) / np.maximum(aL ** 2, 1e-30)
            omR = wk - np.imag(DR * np.conj(SR)) / np.maximum(aR ** 2, 1e-30)
            omL = np.where(aL > 0, omL, wk)
            omR = np.where(aR > 0, omR, wk)
        aO = X * aL + x * aR + q * (aL * aR) ** e
        omO = Y * omL + y * omR
        if u == 0:
            phi = pL.copy() if Y >= y else pR.copy()
        else:
            adv = phi + hop * omO
            phi = np.where(aO > 0, adv, phi) if silent == "freeze" else adv
        if locking == "identity":
            ref_a, ref_p = (aL, pL) if (Y >= y) else (aR, pR)
            pk, bounds = find_peaks(ref_a)
            if bounds is not None:
                locked = phi.copy()
                for i, kp in enumerate(pk):
                    lo, hi = bounds[i], bounds[i + 1]
                    locked[lo:hi] = phi[kp] + (ref_p[lo:hi] - ref_p[kp])
                phi = locked
        fr = np.roll(np.fft.irfft(aO * np.exp(1j * phi), nfft), half)[:win] * w
        out[s:s + win] += fr
        wsum[s:s + win] += w ** 2
    out = out / np.maximum(wsum, 1e-9)
    y_out = out[nfft:nfft + n]
    d = (win + hop) if delay is None else delay
    return np.concatenate([np.zeros(d), y_out])[:n]


# ---------------------------------------------------------------------------- scoring

def mr_spectral_error(a, b, sr, wins=(256, 1024, 4096), range_db=60):
    """Multi-resolution log-magnitude error (median |dB| over bins within `range_db` of the maximum), after a
    global gain fit. Lower is better; 0 = identical magnitudes at all three resolutions."""
    errs = []
    for n in wins:
        hop = n // 4
        w = get_window("hann", n)
        nfr = 1 + (len(a) - n) // hop
        idx = np.arange(n)[None, :] + hop * np.arange(nfr)[:, None]
        A = np.abs(np.fft.rfft(a[idx] * w, axis=1))
        B = np.abs(np.fft.rfft(b[idx] * w, axis=1))
        floor = 10 ** (-range_db / 20) * max(A.max(), B.max())
        m = (A > floor) | (B > floor)
        if m.sum() < 10:
            continue
        r = 20 * np.log10(np.maximum(A[m], 1e-12)) - 20 * np.log10(np.maximum(B[m], 1e-12))
        errs.append(np.median(np.abs(r - np.median(r))))
    return float(np.mean(errs)) if errs else np.nan


def time_domain_nrmse_db(a, b, search=4):
    """Residual of (a - g*b) relative to a, in dB, after the best integer shift within +-search samples."""
    best = 0.0
    for sft in range(-search, search + 1):
        if sft >= 0:
            aa, bb = a[sft:], b[:len(b) - sft]
        else:
            aa, bb = a[:sft], b[-sft:]
        g = np.dot(aa, bb) / (np.dot(bb, bb) + 1e-20)
        r = np.sqrt(np.mean((aa - g * bb) ** 2)) / (np.sqrt(np.mean(aa ** 2)) + 1e-20)
        best = r if best == 0.0 or r < best else best
    return float(20 * np.log10(best + 1e-12))


CANDIDATES = [  # name: ingredient overrides. The first entry is the current best guess.
    ("hann/region/identity", dict(window="hann", estimator="region", locking="identity")),
    ("hann/region/none", dict(window="hann", estimator="region", locking="none")),
    ("blackman/region/identity", dict(window="blackman", estimator="region", locking="identity")),
    ("blackman/phasediff/identity", dict(window="blackman", estimator="phasediff", locking="identity")),
    ("blackman/phasediff/none", dict(window="blackman", estimator="phasediff", locking="none")),
    ("hann/phasediff/identity", dict(window="hann", estimator="phasediff", locking="identity")),
    ("hann/phasediff/none", dict(window="hann", estimator="phasediff", locking="none")),
    ("hamming/phasediff/none", dict(window="hamming", estimator="phasediff", locking="none")),
    ("exactblackman/phasediff/none", dict(window="exactblackman", estimator="phasediff", locking="none")),
    ("blackman/reassign/none", dict(window="blackman", estimator="reassign", locking="none")),
]


def load_case(cid):
    for r in csv.DictReader(open(HERE / "cases.csv")):
        if r["id"] == cid:
            return r
    raise SystemExit(f"unknown case {cid}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cases", nargs="+")
    ap.add_argument("--renders", default="renders")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()
    for cid in args.cases:
        c = load_case(cid)
        d, sr = sf.read(HERE / args.renders / f"{cid}.aif", always_2d=True)
        out, L, R = d[:, 0], d[:, 2], d[:, 3]
        a, b = int(0.45 * sr), int(3.2 * sr)
        print(f"== {cid}  {c['stim']}  win {c['win']}/{c['fftover']}/{c['overlap']}  "
              f"X Y x y q e = {c['X']} {c['Y']} {c['x']} {c['y']} {c['q']} {c['e']}")
        for name, kw in CANDIDATES:
            yhat = render(L, R, sr, int(c["win"]), int(c["fftover"]), int(c["overlap"]),
                          *(float(c[k]) for k in ("X", "Y", "x", "y", "q", "e")), **kw)
            td = time_domain_nrmse_db(out[a:b], yhat[a:b])
            mr = mr_spectral_error(out[a:b], yhat[a:b], sr)
            print(f"   {name:34s} time-domain residual {td:7.1f} dB   MR spectral error {mr:5.2f} dB")
            if args.write:
                (HERE / "renders_candidates").mkdir(exist_ok=True)
                sf.write(HERE / "renders_candidates" / f"{cid}__{name.replace('/', '-')}.wav",
                         yhat.astype(np.float32), sr, subtype="FLOAT")


if __name__ == "__main__":
    main()
