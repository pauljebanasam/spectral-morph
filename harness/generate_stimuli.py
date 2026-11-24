#!/usr/bin/env python3
"""Generate test stimuli and the case list for the supervp.cross~ measurement harness.

Writes, next to this script:
  stimuli/<name>.wav   2-channel float32 WAV: channel 1 = left stream, channel 2 = right stream
  cases.txt            the cases Max should run now (one per line, read by harness_runner.js)
  cases.csv            every case of every round generated so far, with column names, read by analyse.py
  renders/             folder that Max records into

Usage:
  python3 generate_stimuli.py                  # round 1, 48 kHz (match Max's audio sample rate)
  python3 generate_stimuli.py --sr 44100
  python3 generate_stimuli.py --quick          # ~25 cases, to check the harness works first
  python3 generate_stimuli.py --sr 44100 --round 2   # round 2 only in cases.txt; cases.csv = rounds 1 + 2

Round-1 case IDs (001-190) never change. Round 2 uses IDs 201 and up. Stimuli S01-S10 are regenerated
bit-identically (fixed random seed, new stimuli are drawn after the old ones).
"""
import argparse
import csv
from pathlib import Path

import numpy as np
import soundfile as sf

HERE = Path(__file__).resolve().parent
PRE, SIG, POST = 0.25, 3.0, 0.75  # seconds of silence before, signal, silence after


def db(x):
    return 10.0 ** (x / 20.0)


def fade(sig, sr, ms=10.0):
    n = int(sr * ms / 1000)
    if n > 0:
        ramp = 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, n))
        sig[:n] *= ramp
        sig[-n:] *= ramp[::-1]
    return sig


def sine(sr, f, level_db=-12.0):
    t = np.arange(int(SIG * sr)) / sr
    return fade(db(level_db) * np.sin(2 * np.pi * f * t), sr)


def silence(sr):
    return np.zeros(int(SIG * sr))


def white(sr, rng, level_db=-18.0):
    x = rng.standard_normal(int(SIG * sr))
    return fade(db(level_db) * x / np.sqrt(np.mean(x ** 2)), sr)


def pink(sr, rng, level_db=-18.0):
    n = int(SIG * sr)
    spec = np.fft.rfft(rng.standard_normal(n))
    f = np.fft.rfftfreq(n, 1 / sr)
    f[0] = f[1]
    x = np.fft.irfft(spec / np.sqrt(f), n)
    return fade(db(level_db) * x / np.sqrt(np.mean(x ** 2)), sr)


def log_sweep(sr, f0=50.0, f1=15000.0, level_db=-12.0):
    t = np.arange(int(SIG * sr)) / sr
    k = np.log(f1 / f0)
    phase = 2 * np.pi * f0 * SIG / k * (np.exp(t / SIG * k) - 1)
    return fade(db(level_db) * np.sin(phase), sr)


def saw(sr, f0, level_db=-12.0, fmax=10000.0):
    t = np.arange(int(SIG * sr)) / sr
    x = np.zeros_like(t)
    for h in range(1, int(fmax // f0) + 1):
        x += np.sin(2 * np.pi * h * f0 * t) / h
    return fade(db(level_db) * x / np.max(np.abs(x)), sr)


def clicks(sr, rate_hz=4.0, level_db=-6.0):
    x = np.zeros(int(SIG * sr))
    for i in range(int(SIG * rate_hz)):
        n = int((i + 0.5) / rate_hz * sr)
        x[n:n + 2] = db(level_db)  # 2-sample click
    return x


def level_step(sr, f=440.0, lo=-24.0, hi=-6.0):
    x = sine(sr, f, 0.0)
    env = np.where(np.arange(len(x)) < len(x) // 2, db(lo), db(hi))
    return x * env


def stepped_sine(sr, f=440.0, levels=(-42.0, -30.0, -18.0, -6.0)):
    """Sine whose level steps through `levels` in equal segments (for the exponent test)."""
    x = sine(sr, f, 0.0)
    seg = len(x) // len(levels)
    env = np.repeat([db(l) for l in levels], seg)
    env = np.pad(env, (0, len(x) - len(env)), mode="edge")
    return x * env


def noise_bursts(sr, rng, rate_hz=2.0, decay_ms=80.0, level_db=-6.0):
    n = int(SIG * sr)
    x = np.zeros(n)
    tau = decay_ms / 1000 * sr
    for i in range(int(SIG * rate_hz)):
        start = int((i + 0.25) / rate_hz * sr)
        length = min(int(5 * tau), n - start)
        env = np.exp(-np.arange(length) / tau)
        x[start:start + length] += rng.standard_normal(length) * env
    return db(level_db) * x / np.max(np.abs(x))


def chord(sr):
    return fade(sum(saw(sr, f, 0.0, 6000.0) for f in (220.0, 277.18, 329.63)) / 3 * db(-12), sr)


def build_stimuli(sr):
    rng = np.random.default_rng(1234)  # fixed seed: identical files on every run
    s = {
        # name: (left stream, right stream, description). Round 1 (do not reorder: the rng sequence matters).
        "S01": (sine(sr, 440), sine(sr, 660), "sine 440 | sine 660"),
        "S02": (sine(sr, 440), silence(sr), "sine 440 | silence"),
        "S03": (white(sr, rng), sine(sr, 440), "white noise | sine 440"),
        "S04": (sine(sr, 440), white(sr, rng), "sine 440 | white noise"),
        "S05": (log_sweep(sr), sine(sr, 1000), "log sweep 50-15k | sine 1000"),
        "S06": (clicks(sr), pink(sr, rng), "clicks 4 Hz | pink noise"),
        "S06R": (pink(sr, rng), clicks(sr), "pink noise | clicks 4 Hz"),
        "S07": (saw(sr, 220), pink(sr, rng), "saw 220 | pink noise"),
        "S08": (level_step(sr), sine(sr, 660), "sine 440 -24 to -6 dB step | sine 660"),
        "S09": (noise_bursts(sr, rng), chord(sr), "decaying noise bursts | saw chord"),
        "S10": (sine(sr, 440), stepped_sine(sr), "sine 440 | sine 440 stepping -42/-30/-18/-6 dB"),
    }
    # Round 2 (appended after round 1 so S01-S10 stay bit-identical)
    s["S11"] = (chord(sr), saw(sr, 185), "saw chord 220/277/330 | saw 185")
    floor = white(sr, rng, -80.0)
    s["S12"] = (clicks(sr) + floor, pink(sr, rng), "clicks 4 Hz over a -80 dB white floor | pink noise")
    fl, fr = white(sr, rng, -60.0), white(sr, rng, -60.0)
    s["S13"] = (sine(sr, 440) + fl, sine(sr, 660) + fr, "sine 440 + -60 dB white | sine 660 + -60 dB white")
    s["S14"] = (saw(sr, 220), sine(sr, 660), "saw 220 | sine 660")
    return s


PRESETS = {  # X, Y, x, y, q, e  (from the supervp.cross~ help patch)
    "P1": (1, 1, 0, 0, 0, 0.5), "P2": (0, 0, 1, 1, 0, 0.5),
    "P3": (1, 0, 0, 1, 0, 0.5), "P4": (0, 1, 1, 0, 0, 0.5),
    "P5": (1, 1, 0, 0, 1, 0.75), "P6": (0, 0, 1, 1, 1, 0.75),
    "P7": (1, 0, 0, 1, 1, 0.75), "P8": (0, 1, 1, 0, 1, 0.75),
}
DEFAULT_WIN = (1024, 0, 4)
HALF_FREQ = (1, 0.5, 0, 0, 0, 0.5)     # X=1, Y=0.5: the frame rate shows as sidebands at sr/hop (Q2)


def _adder(cases, start, rnd):
    def add(group, stim, win, params, ps=0.5, tr=0):
        X, Y, x, y, q, e = params
        cid = f"{start + len(cases):03d}_{group}_{stim}"
        cases.append(dict(id=cid, round=rnd, group=group, stim=stim, win=win[0], fftover=win[1], overlap=win[2],
                          X=X, Y=Y, x=x, y=y, q=q, e=e, phasesync=ps, transients=tr))
    return add


def build_cases_round1(quick=False):
    cases = []
    add = _adder(cases, 1, 1)

    # A: the eight help presets on contrasting material
    stims_a = ["S01", "S07"] if quick else ["S01", "S03", "S06", "S07", "S09"]
    for s in stims_a:
        for p in PRESETS.values():
            add("A", s, DEFAULT_WIN, p)
    if quick:
        add("B", "S01", DEFAULT_WIN, (0.5, 1, 0.5, 0, 0, 0.5))
        add("C", "S01", DEFAULT_WIN, (1, 0.5, 0, 0.5, 0, 0.5))
        add("D", "S10", DEFAULT_WIN, (0, 1, 0, 0, 1, 0.5))
        add("E", "S06", (2048, 0, 4), PRESETS["P1"])
        add("F", "S06", DEFAULT_WIN, PRESETS["P1"], ps=0.5, tr=1)
        add("F", "S06R", DEFAULT_WIN, PRESETS["P3"], ps=0.5, tr=1)
        return sort_cases(cases)

    # B: amplitude crossfade, frequencies from left
    for s in ["S01", "S03"]:
        for X in (0, 0.25, 0.5, 0.75, 1):
            add("B", s, DEFAULT_WIN, (X, 1, 1 - X, 0, 0, 0.5))
    # C: frequency crossfade, amplitudes from left (plus Y + y != 1 to test absolute vs deviation, Q5)
    for s in ["S01", "S05"]:
        for Y in (0, 0.25, 0.5, 0.75, 1):
            add("C", s, DEFAULT_WIN, (1, Y, 0, 1 - Y, 0, 0.5))
    add("C", "S01", DEFAULT_WIN, (1, 0.5, 0, 0, 0, 0.5))
    add("C", "S01", DEFAULT_WIN, (1, 1, 0, 1, 0, 0.5))
    add("C", "S02", DEFAULT_WIN, (1, 0.5, 0, 0.5, 0, 0.5))  # Q6: one stream silent
    # D: product term only, exponent sweep (Q10)
    for s in ["S10", "S07"]:
        for q in (0.25, 0.5, 1):
            for e in (0.25, 0.5, 0.75, 1):
                add("D", s, DEFAULT_WIN, (0, 1, 0, 0, q, e))
    # E: window, FFT oversampling and overlap (Q1-Q4)
    for w in (512, 1024, 1250, 2048, 4096):
        for fo in (0, 1):
            for ov in (4, 8):
                add("E", "S06", (w, fo, ov), PRESETS["P1"])
                add("E", "S07", (w, fo, ov), PRESETS["P3"])
    # F: phase sync and transient preservation (Q7, Q8)
    for s in ["S06", "S06R", "S09"]:
        for p in ("P1", "P3"):
            for ps in (0, 0.25, 0.5, 0.75, 1):
                for tr in (0, 1):
                    add("F", s, DEFAULT_WIN, PRESETS[p], ps=ps, tr=tr)
    # G: level linearity
    add("G", "S08", DEFAULT_WIN, PRESETS["P1"])
    add("G", "S08", DEFAULT_WIN, PRESETS["P3"])
    add("G", "S04", DEFAULT_WIN, PRESETS["P3"])
    return sort_cases(cases)


ROUND1_WINDOWS = [(w, fo, ov) for w in (512, 1024, 1250, 2048, 4096) for fo in (0, 1) for ov in (4, 8)]


def build_cases_round2():
    """Round 2: what round 1 left open (spec.md v0.3 section 8). IDs start at 201."""
    cases = []
    add = _adder(cases, 201, 2)

    # H: phasesync against the relative frequency weight r = Y/(Y+y), amplitudes from the left (Q7, cross_ps rule).
    #    Under the ps_fac mapping the r threshold does not move with phasesync; under the cross_ps mapping it does.
    for s in ("S01", "S07", "S11"):
        for r in (0.5, 0.6, 0.7, 0.8, 0.9, 1.0):
            for ps in (0, 0.25, 0.5, 1.0):
                add("H", s, DEFAULT_WIN, (1, r, 0, round(1 - r, 2), 0, 0.5), ps=ps)
    # also the mirror: amplitudes from the right, frequency weight on the right (r for track 2)
    for r in (0.6, 0.8):
        add("H", "S01", DEFAULT_WIN, (0, round(1 - r, 2), 1, r, 0, 0.5), ps=0.5)

    # I: transients on, correctly alignable material (Q3 with transients, Q8 which stream, amplitude restart)
    for w in ROUND1_WINDOWS:
        add("I", "S06R", w, PRESETS["P1"], tr=1)          # pink-noise identity: delay with transients on
    for w in ((512, 0, 4), (1024, 0, 4), (1024, 0, 8), (1250, 0, 4), (2048, 0, 4), (4096, 0, 8)):
        add("I", "S06", w, PRESETS["P1"], tr=1)           # click amplitude and delay vs overlap
        add("I", "S06", w, PRESETS["P1"], tr=0)
    for p in ("P2", "P4"):                                # which stream's transients count: clicks on the right
        for tr in (0, 1):
            add("I", "S06R", DEFAULT_WIN, PRESETS[p], tr=tr)
    add("I", "S06R", DEFAULT_WIN, (0.5, 0, 0.5, 1, 0, 0.5), tr=1)   # mixed amplitude, right frequencies
    add("I", "S06", DEFAULT_WIN, (0.5, 1, 0.5, 0, 0, 0.5), tr=1)    # mixed amplitude, left frequencies
    for s in ("S09", "S07"):                                       # musical-ish material with and without
        for tr in (0, 1):
            add("I", s, DEFAULT_WIN, PRESETS["P3"], tr=tr)

    # J: tonal identity and frame rate for every round-1 window configuration (Q2, Q3, Q4)
    for w in ROUND1_WINDOWS:
        add("J", "S07", w, PRESETS["P1"])
        add("J", "S01", w, HALF_FREQ)

    # K: more non-power-of-two windows and the other overlaps from the help menu (Q2)
    for w in (750, 1500, 1750, 3000):
        for ov in (4, 8):
            add("K", "S07", (w, 0, ov), PRESETS["P1"])
            add("K", "S01", (w, 0, ov), HALF_FREQ)
            add("K", "S06", (w, 0, ov), PRESETS["P1"])
    for ov in (3, 5, 6):
        add("K", "S07", (1024, 0, ov), PRESETS["P1"])
        add("K", "S01", (1024, 0, ov), HALF_FREQ)

    # L: silence rule (exact zero vs threshold) and deterministic sidelobe behaviour (Q6, spec 4.9)
    add("L", "S12", DEFAULT_WIN, PRESETS["P1"])
    add("L", "S12", DEFAULT_WIN, PRESETS["P1"], tr=1)
    add("L", "S13", DEFAULT_WIN, PRESETS["P3"])
    add("L", "S13", DEFAULT_WIN, (1, 0.5, 0, 0.5, 0, 0.5))
    add("L", "S13", DEFAULT_WIN, (1, 0.75, 0, 0.25, 0, 0.5))
    add("L", "S14", DEFAULT_WIN, PRESETS["P3"])
    add("L", "S14", DEFAULT_WIN, (1, 0.75, 0, 0.25, 0, 0.5))

    # M: phase sync off vs on, audible effect on tonal material (Q7)
    for ps in (0, 0.5):
        add("M", "S07", DEFAULT_WIN, PRESETS["P3"], ps=ps)
        add("M", "S14", DEFAULT_WIN, PRESETS["P4"], ps=ps)
    return sort_cases(cases)


def sort_cases(cases):
    # Group by window settings, then transients, so supervp.cross~ re-initialises as rarely as possible
    cases.sort(key=lambda c: (c["win"], c["fftover"], c["overlap"], c["transients"], c["id"]))
    return cases


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sr", type=int, default=48000, help="sample rate; must match Max's audio settings")
    ap.add_argument("--quick", action="store_true", help="small case set for a first trial run")
    ap.add_argument("--round", type=int, default=1, choices=(1, 2), help="which round to put in cases.txt")
    args = ap.parse_args()

    (HERE / "stimuli").mkdir(exist_ok=True)
    (HERE / "renders").mkdir(exist_ok=True)

    pre, post = np.zeros(int(PRE * args.sr)), np.zeros(int(POST * args.sr))
    stimuli = build_stimuli(args.sr)
    for name, (left, right, desc) in stimuli.items():
        data = np.stack([np.concatenate([pre, left, post]), np.concatenate([pre, right, post])], axis=1)
        sf.write(HERE / "stimuli" / f"{name}.wav", data.astype(np.float32), args.sr, subtype="FLOAT")

    r1 = build_cases_round1(args.quick)
    run = r1 if args.round == 1 else build_cases_round2()
    everything = r1 + (build_cases_round2() if args.round == 2 else [])
    cols = ["id", "stim", "win", "fftover", "overlap", "X", "Y", "x", "y", "q", "e", "phasesync", "transients"]
    with open(HERE / "cases.txt", "w") as f:
        f.write("# " + " ".join(cols) + "\n")
        for c in run:
            f.write(" ".join(str(c[k]) for k in cols) + "\n")
    with open(HERE / "cases.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["round", "group"] + cols + ["sr"])
        w.writeheader()
        for c in everything:
            w.writerow({**c, "sr": args.sr})

    secs = len(run) * (PRE + SIG + POST + 1.5)
    print(f"Wrote {len(stimuli)} stimuli and {len(run)} round-{args.round} cases at {args.sr} Hz "
          f"(cases.csv lists {len(everything)} cases in total).")
    print(f"Estimated Max run time: about {secs / 60:.0f} minutes.")


if __name__ == "__main__":
    main()
