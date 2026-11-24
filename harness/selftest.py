#!/usr/bin/env python3
"""Self-test for analyse.py, with no Max needed.

Renders every case in cases.csv through a simple toy cross-synthesis model with a known latency, then runs
analyse.py on the results. If analyse.py recovers the known latency, the exponent and the frequency mixing,
the analysis code is working before you spend time rendering in Max.

The toy model is deliberately basic: eq. A and eq. F with phase-difference frequency estimation, no
vertical phase locking and no transient handling. It is NOT the reference model (that is Phase 3), and
nothing here claims to match supervp.cross~.

Usage:
  python3 generate_stimuli.py --quick && python3 selftest.py
"""
import csv
import subprocess
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.signal import get_window

HERE = Path(__file__).resolve().parent
TOY_LATENCY = 1000  # samples; analyse.py should report exactly this


def princarg(p):
    return (p + np.pi) % (2 * np.pi) - np.pi


def toy_cross(L, R, win, nfft, hop, X, Y, x, y, q, e):
    w = get_window("blackman", win)
    norm = np.sum(w) / 2
    n = len(L)
    pad = np.zeros(win)
    Lp, Rp = np.concatenate([pad, L, pad]), np.concatenate([pad, R, pad])
    nfr = 1 + (len(Lp) - win) // hop
    wk = 2 * np.pi * np.arange(nfft // 2 + 1) / nfft
    out = np.zeros(len(Lp) + nfft)
    wsum = np.zeros(len(Lp) + nfft)
    prevL = prevR = phi = None
    for u in range(nfr):
        s = u * hop
        spec = []
        for sig in (Lp, Rp):
            fr = np.zeros(nfft)
            fr[:win] = sig[s:s + win] * w
            spec.append(np.fft.rfft(np.roll(fr, -(win // 2))))
        SL, SR = spec
        aL, aR = np.abs(SL) / norm, np.abs(SR) / norm
        pL, pR = np.angle(SL), np.angle(SR)
        if prevL is None:
            omL, omR, phi = wk.copy(), wk.copy(), pL.copy()
        else:
            omL = wk + princarg(pL - prevL - hop * wk) / hop
            omR = wk + princarg(pR - prevR - hop * wk) / hop
        prevL, prevR = pL, pR
        aO = X * aL + x * aR + q * (aL * aR) ** e
        omO = Y * omL + y * omR
        if u > 0:
            phi = phi + hop * omO
        fr = np.roll(np.fft.irfft(aO * norm * np.exp(1j * phi), nfft), win // 2)[:win] * w
        out[s:s + win] += fr
        wsum[s:s + win] += w ** 2
    out = out / np.maximum(wsum, 1e-9)
    return out[win:win + n]


def main():
    with open(HERE / "cases.csv") as f:
        cases = list(csv.DictReader(f))
    rdir = HERE / "renders_selftest"
    rdir.mkdir(exist_ok=True)
    for c in cases:
        d, sr = sf.read(HERE / "stimuli" / f"{c['stim']}.wav", always_2d=True)
        L, R = d[:, 0], d[:, 1]
        win, fo, ov = int(c["win"]), int(c["fftover"]), int(c["overlap"])
        nfft = 1 << (win * 2 ** fo - 1).bit_length()
        o = toy_cross(L, R, win, nfft, max(1, win // ov),
                      *(float(c[k]) for k in ("X", "Y", "x", "y", "q", "e")))
        o = np.concatenate([np.zeros(TOY_LATENCY), o])[:len(L)]
        sf.write(rdir / f"{c['id']}.aif", np.stack([o, o, L, R], axis=1).astype(np.float32), sr,
                 format="AIFF", subtype="FLOAT")
    print(f"Toy-rendered {len(cases)} cases with a known latency of {TOY_LATENCY} samples.")
    subprocess.run([sys.executable, str(HERE / "analyse.py"), "--renders", "renders_selftest"], check=True)


if __name__ == "__main__":
    main()
