#!/usr/bin/env python3
"""Analyse the supervp.cross~ renders and test candidate models against them.

Reads cases.csv and renders/<case>.aif (written by the Max harness). Each render has 4 channels:
1-2 = supervp.cross~ output (L, R; identical for mono stimuli), 3 = left stream input, 4 = right stream input.

Writes renders/report.md (a readable summary) and renders/results.csv (one row per case).

What it measures (question numbers refer to spec.md section 8):
  Q3     delay per window configuration, separately for transients off and on, from identity cases
         (exact null on stationary material, or the first click after reset), cross-checked with harness_log.txt
  Q4     identity gain and null residual per configuration, on stationary material only (clicks are reported
         separately: a phase vocoder does not reproduce isolated clicks after silence, see spec 4.9)
  Q1/Q7  model in the loop: candidate renderers (candidates.py: window type, estimator, phase locking) are run on
         the same stimulus and compared with the render by time-domain residual and multi-resolution spectral error
  Q10    the exponent of the product term, from the level-step stimulus S10 (group D)
  Q5/Q6  output peak frequencies on the sine-pair stimulus (S01/S02), against the absolute, deviation and wrapped
         predictions; frame rate (hop) from the sideband spacing on Y = 0.5 cases
  Q7/Q8  attack concentration on click stimuli (S06, S06R), transients on vs off, aligned with each case's own delay

Usage:
  python3 analyse.py
  python3 analyse.py --renders renders_selftest     # analyse the self-test renders instead
  python3 analyse.py --no-models                    # skip the (slow) model-in-the-loop section
  python3 analyse.py --models-max 40                # limit the model section to the first N eligible cases
"""
import argparse
import csv
import time
from collections import defaultdict
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.signal import get_window

import candidates as cand

HERE = Path(__file__).resolve().parent
PRE, SIG = 0.25, 3.0          # must match generate_stimuli.py
EPS = 1e-12
VECTOR = 64                   # Max signal vector size assumed in the reported-latency cross-check (spec 3.4)
STATIONARY = {"S01", "S03", "S07", "S08", "S06R", "S13", "S14"}   # left stream has no silence (identity usable)
CLICK_STIMS = {"S06", "S12"}                                      # left stream is clicks
MODEL_CANDIDATES = [  # candidates.py configurations tried on every eligible case (window / estimator / locking)
    ("hann/region/identity", dict(window="hann", estimator="region", locking="identity")),
    ("blackman/region/identity", dict(window="blackman", estimator="region", locking="identity")),
    ("hann/phasediff/none", dict(window="hann", estimator="phasediff", locking="none")),
    ("blackman/phasediff/none", dict(window="blackman", estimator="phasediff", locking="none")),
]


# ---------------------------------------------------------------------------- helpers

def load_cases():
    with open(HERE / "cases.csv") as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        for k in ("win", "fftover", "overlap", "transients", "sr"):
            r[k] = int(float(r[k]))
        for k in ("X", "Y", "x", "y", "q", "e", "phasesync"):
            r[k] = float(r[k])
        r.setdefault("round", "1")
    return rows


def load_log(rdir):
    """supervp.cross~'s own replies per case: {'latency': int, 'reinit': bool}."""
    log = defaultdict(dict)
    p = rdir / "harness_log.txt"
    if not p.exists():
        return log
    for line in p.read_text().splitlines():
        t = line.split()
        if len(t) >= 2 and t[1] == "latency":
            log[t[0]]["latency"] = int(float(t[2]))
        elif len(t) >= 2 and t[1] == "reinitialized":
            log[t[0]]["reinit"] = True
        elif t and t[0] == "startup" and len(t) >= 3:
            log["startup"][t[1]] = t[2]
    return log


def cfgkey(c):
    return (c["win"], c["fftover"], c["overlap"])


def is_identity(c):
    return (c["X"], c["Y"], c["x"], c["y"], c["q"]) == (1, 1, 0, 0, 0)


def rms(x):
    return np.sqrt(np.mean(x ** 2) + EPS)


def db20(x):
    return 20 * np.log10(np.maximum(x, EPS))


def xcorr(out, ref, max_lag):
    n = len(out) + len(ref)
    nfft = 1 << (n - 1).bit_length()
    xc = np.fft.irfft(np.fft.rfft(out, nfft) * np.conj(np.fft.rfft(ref, nfft)), nfft)[:max_lag + 1]
    return xc / (np.sqrt(np.sum(out ** 2) * np.sum(ref ** 2)) + EPS)


def align(sig, lag, n):
    s = sig[lag:lag + n]
    return np.pad(s, (0, n - len(s)))


def gain_and_null(out, ref, lag):
    n = len(ref) - lag
    o, l = align(out, lag, n), ref[:n]
    g = float(np.dot(o, l) / (np.dot(l, l) + EPS))
    return g, float(db20(rms(o - g * l) / rms(l)))


def click_starts(x, thr=0.1):
    idx = np.where(x > thr)[0]
    if len(idx) == 0:
        return np.array([], dtype=int)
    return idx[np.r_[True, np.diff(idx) > 1]]


def first_click_delay(out, L, search=12000):
    """Delay from the first input click to the first output sample above half the input click level.
    The first click after `reset` is reproduced exactly by supervp.cross~, so this is sample-accurate."""
    s = click_starts(L)
    if len(s) == 0:
        return None, None
    seg = out[s[0]:s[0] + search]
    thr = 0.5 * L[s[0]]
    nz = np.where(np.abs(seg) > thr)[0]
    if len(nz) == 0:
        return None, None
    k = int(nz[0])
    return k, float(np.max(np.abs(seg[k:k + 3])) / L[s[0]])


def stft_mag(x, win, nfft, hop, wname):
    w = get_window(wname, win)
    w = w / (np.sum(w) / 2)
    nfr = 1 + (len(x) - win) // hop
    idx = np.arange(win)[None, :] + hop * np.arange(nfr)[:, None]
    return np.abs(np.fft.rfft(x[idx] * w, nfft, axis=1))


def signal_region(c, n):
    a, b = int((PRE + 0.2) * c["sr"]), int((PRE + SIG - 0.2) * c["sr"])
    return slice(a, min(b, n))


# ---------------------------------------------------------------------------- measurements

STEP_LEVELS_DB = (-42.0, -30.0, -18.0, -6.0)   # right-stream levels in S10, from generate_stimuli.py


def step_exponent(c, out, R):
    sr = c["sr"]
    seg = int(SIG * sr) // len(STEP_LEVELS_DB)
    start = int(PRE * sr)
    lo, ro = [], []
    for i in range(len(STEP_LEVELS_DB)):
        a = start + i * seg + int(0.15 * sr)
        b = start + (i + 1) * seg - int(0.15 * sr)
        lo.append(db20(rms(out[a:b])))
        ro.append(db20(rms(R[a:b])))
    return float(np.polyfit(ro, lo, 1)[0])


def spectrum_peaks(x, sr, n_peaks=4, floor_db=-60):
    """Strongest spectral peaks (Hz, dB re max) of a long Blackman-Harris-windowed segment, parabolic interpolation."""
    n = len(x)
    S = np.abs(np.fft.rfft(x * get_window("blackmanharris", n), 4 * n))
    mags = db20(S / (S.max() + EPS))
    k = np.arange(1, len(S) - 1)
    cand_k = k[(mags[1:-1] > mags[:-2]) & (mags[1:-1] >= mags[2:]) & (mags[1:-1] > floor_db)]
    cand_k = cand_k[np.argsort(mags[cand_k])[::-1]][:n_peaks]
    res = []
    for kk in cand_k:
        a, b, g = mags[kk - 1], mags[kk], mags[kk + 1]
        p = 0.5 * (a - g) / (a - 2 * b + g) if (a - 2 * b + g) != 0 else 0.0
        res.append((round((kk + p) * sr / (4 * n), 1), round(float(b), 1)))
    return res


def sideband_hop(peaks, sr):
    """If the two strongest peaks are a carrier and its first frame-rate sideband, return sr / spacing (the hop)."""
    if len(peaks) < 2:
        return None
    f0 = peaks[0][0]
    for f, _ in peaks[1:]:
        d = abs(f - f0)
        if d > 20:
            return round(sr / d, 1)
    return None


def attack_concentration(x, c, lat):
    """Mean share of energy within +-3 ms of each click, relative to +-60 ms (1 = perfectly sharp)."""
    sr = c["sr"]
    vals = []
    for i in range(int(SIG * 4)):
        t = int((PRE + (i + 0.5) / 4) * sr) + lat
        near, far = int(0.003 * sr), int(0.060 * sr)
        if t - far < 0 or t + far > len(x):
            continue
        e_near = np.sum(x[t - near:t + near] ** 2)
        e_far = np.sum(x[t - far:t + far] ** 2) + EPS
        vals.append(e_near / e_far)
    return float(np.mean(vals)) if vals else np.nan


def click_positions(out, L, lat):
    """Per-click output offset relative to the expected delay, and amplitude ratio (first few clicks)."""
    res = []
    for s in click_starts(L)[:6]:
        seg = out[s:s + 4000]
        k = int(np.argmax(np.abs(seg)))
        res.append((k - lat, round(float(abs(seg[k]) / L[s]), 2)))
    return res


# ---------------------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--renders", default="renders", help="folder of rendered .aif files (inside harness/)")
    ap.add_argument("--no-models", action="store_true", help="skip the model-in-the-loop section")
    ap.add_argument("--models-max", type=int, default=0, help="limit the model section to N cases (0 = all)")
    args = ap.parse_args()
    rdir = HERE / args.renders

    cases = load_cases()
    log = load_log(rdir)
    data, missing = {}, []
    for c in cases:
        p = rdir / f"{c['id']}.aif"
        if not p.exists():
            missing.append(c["id"])
            continue
        d, sr = sf.read(p, always_2d=True)
        if d.shape[1] < 4:
            print(f"warning: {p.name} has {d.shape[1]} channels, expected 4; skipped")
            continue
        if sr != c["sr"]:
            print(f"warning: {p.name} is {sr} Hz but the stimuli were made at {c['sr']} Hz")
        data[c["id"]] = d
    if not data:
        raise SystemExit(f"No renders found in {rdir}. Run the Max harness first.")
    cases = [c for c in cases if c["id"] in data]
    results = {c["id"]: dict(c) for c in cases}
    notes = []

    # 1. Delay per (window config, transients) from identity cases (Q3) ------------------------------------
    delay_meas = defaultdict(list)       # (cfg, tr) -> [(delay, method, case, null_db)]
    for c in cases:
        if not is_identity(c):
            continue
        d = data[c["id"]]
        out, L = d[:, 0], d[:, 2]
        r = results[c["id"]]
        if c["stim"] in CLICK_STIMS:
            k, amp = first_click_delay(out, L)
            if k is not None:
                r.update(delay_firstclick=k, firstclick_amp_ratio=round(amp, 3))
                delay_meas[(cfgkey(c), c["transients"])].append((k, "first click", c["id"], None))
            r["click_offsets"] = " ".join(f"{o:+d}/{a}" for o, a in click_positions(out, L, k or 0))
        else:
            xc = xcorr(out, L, int(0.5 * c["sr"]))
            lag = int(np.argmax(xc))
            g, null = gain_and_null(out, L, lag)
            r.update(delay_xcorr=lag, xcorr_peak=round(float(xc[lag]), 3),
                     gain_db=round(float(db20(abs(g))), 2), null_db=round(null, 1))
            ok = null < -20 or c["stim"] in STATIONARY and null < -10
            if ok:
                delay_meas[(cfgkey(c), c["transients"])].append((lag, "xcorr", c["id"], null))
            else:
                notes.append(f"{c['id']}: identity on {c['stim']} does not null (lag {lag}, {null:.1f} dB); "
                             f"not used for the delay table.")
        if np.max(np.abs(d[:, 0] - d[:, 1])) > 1e-4:
            notes.append(f"{c['id']}: output channels 1 and 2 differ (unexpected for a mono stimulus).")

    delay_tab = {}
    for key, v in delay_meas.items():
        vals = [x[0] for x in v]
        med = int(np.median(vals))
        spread = max(vals) - min(vals)
        delay_tab[key] = dict(delay=med, n=len(vals), spread=spread, cases=[x[2] for x in v])
        if spread > 2:
            notes.append(f"delay for window {key[0]} transients={key[1]} disagrees between identity cases: "
                         f"{sorted(vals)}; median {med} used.")

    def case_delay(c):
        """Delay to use for a case: measured for its (config, transients); else inferred and noted."""
        key = (cfgkey(c), c["transients"])
        if key in delay_tab:
            return delay_tab[key]["delay"], "measured"
        off = (cfgkey(c), 0)
        lat = log.get(c["id"], {}).get("latency")
        hop = c["win"] / c["overlap"]
        if c["transients"] and off in delay_tab:
            # transients on adds latency; only measured at 1024/0/4 so far (1473 - 1280 = 193). Use the log
            # difference as the best available estimate and flag it.
            base = delay_tab[off]["delay"]
            lat0 = None
            for cc in cases:
                if cfgkey(cc) == cfgkey(c) and not cc["transients"] and cc["id"] in log:
                    lat0 = log[cc["id"]].get("latency")
                    break
            if lat is not None and lat0 is not None:
                return base + (lat - lat0) - (VECTOR - 1), "inferred (log difference)"
            return base + int(hop) - (VECTOR - 1), "inferred (+hop-63)"
        if lat is not None:
            n = c["win"]
            if n & (n - 1) == 0:
                return lat - int(hop) - VECTOR, "inferred (log - hop - 64)"
            return lat, "inferred (log)"
        return c["win"] + int(hop), "inferred (window + hop)"

    # 2. Per-case alignment and measurements ---------------------------------------------------------------
    for c in cases:
        r = results[c["id"]]
        d = data[c["id"]]
        lag, how = case_delay(c)
        r["delay_used"], r["delay_source"] = lag, how
        r["log_latency"] = log.get(c["id"], {}).get("latency", "")
        n = len(d) - lag
        out, L, R = align(d[:, 0], lag, n), d[:n, 2], d[:n, 3]

        # Product exponent (Q10)
        if c["stim"] == "S10" and c["X"] == 0 and c["x"] == 0 and c["q"] > 0:
            r["e_fitted"] = round(step_exponent(c, out, R), 3)

        # Frequencies on the sine pair (Q5, Q6, Q11) and hop from sidebands (Q2)
        if c["stim"] in ("S01", "S02", "S13"):
            reg = signal_region(c, n)
            pk = spectrum_peaks(out[reg], c["sr"])
            r["out_peaks_hz"] = " ".join(f"{f}({l})" for f, l in pk)
            fl, fr = 440.0, (660.0 if c["stim"] in ("S01", "S13") else 0.0)
            f_abs = c["Y"] * fl + c["y"] * fr
            f_dev = fl + c["y"] * (fr - fl) if fr else fl
            f_amp = fl if (c["X"] >= c["x"] or not fr) else fr
            band = c["sr"] / (c["win"] / c["overlap"])
            wrap = lambda f: f_amp + ((f - f_amp + band / 2) % band) - band / 2
            r["pred_absolute_hz"] = round(f_abs, 1)
            r["pred_deviation_hz"] = round(f_dev, 1)
            r["pred_abs_wrapped_hz"] = round(wrap(f_abs), 1)
            if pk:
                r["peak_err_wrapped_hz"] = round(pk[0][0] - wrap(f_abs), 1)
            if c["Y"] == 0.5 and c["y"] == 0 and c["X"] == 1 and c["x"] == 0:
                r["hop_from_sidebands"] = sideband_hop(pk, c["sr"])

        # Attack concentration (Q7, Q8), aligned with this case's delay
        if c["stim"] in CLICK_STIMS or c["stim"] == "S06R":
            r["attack_conc_out"] = round(attack_concentration(d[:, 0], c, lag), 3)
            src = d[:, 2] if c["stim"] in CLICK_STIMS else d[:, 3]
            r["attack_conc_clicks_in"] = round(attack_concentration(src, c, 0), 3)

    # 3. Model in the loop (Q1, Q7): candidate renderers vs the render -----------------------------------
    model_rows = []
    if not args.no_models:
        eligible = [c for c in cases if not c["transients"] and c["stim"] not in CLICK_STIMS
                    and c["stim"] not in ("S06R", "S09", "S12")]
        if args.models_max:
            eligible = eligible[:args.models_max]
        t0 = time.time()
        for i, c in enumerate(eligible):
            d = data[c["id"]]
            out, L, R = d[:, 0], d[:, 2], d[:, 3]
            lag, _ = case_delay(c)
            a, b = int(0.45 * c["sr"]), min(int(3.2 * c["sr"]), len(out))
            r = results[c["id"]]
            scores = []
            for name, kw in MODEL_CANDIDATES:
                yhat = cand.render(L, R, c["sr"], c["win"], c["fftover"], c["overlap"],
                                   c["X"], c["Y"], c["x"], c["y"], c["q"], c["e"], delay=lag, **kw)
                td = cand.time_domain_nrmse_db(out[a:b], yhat[a:b])
                mr = cand.mr_spectral_error(out[a:b], yhat[a:b], c["sr"])
                tag = name.replace("/", "_")
                r[f"td_{tag}"] = round(td, 1)
                r[f"mr_{tag}"] = round(mr, 2)
                scores.append((mr, td, name))
            scores.sort()
            # a tie (all candidates within 0.01 dB, e.g. the exact identity) is reported as such
            r["best_model"] = scores[0][2] if scores[-1][0] - scores[0][0] > 0.01 else "tie (all within 0.01 dB)"
            model_rows.append(r)
            if i % 20 == 0:
                print(f"  models: {i + 1}/{len(eligible)} ({time.time() - t0:.0f} s)")

    write_outputs(rdir, cases, results, delay_tab, log, missing, notes, model_rows)


def write_outputs(rdir, cases, results, delay_tab, log, missing, notes, model_rows):
    tags = [n.replace("/", "_") for n, _ in MODEL_CANDIDATES]
    cols = (["id", "round", "group", "stim", "win", "fftover", "overlap", "X", "Y", "x", "y", "q", "e", "phasesync",
             "transients", "delay_used", "delay_source", "log_latency", "delay_xcorr", "xcorr_peak",
             "delay_firstclick", "firstclick_amp_ratio", "gain_db", "null_db", "click_offsets", "e_fitted",
             "out_peaks_hz", "pred_absolute_hz", "pred_deviation_hz", "pred_abs_wrapped_hz", "peak_err_wrapped_hz",
             "hop_from_sidebands", "attack_conc_out", "attack_conc_clicks_in", "best_model"]
            + [f"td_{t}" for t in tags] + [f"mr_{t}" for t in tags])
    with open(rdir / "results.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        for c in cases:
            w.writerow(results[c["id"]])

    R = [results[c["id"]] for c in cases]
    sr = R[0]["sr"]
    md = ["# supervp.cross~ measurement report", "",
          f"{len(R)} cases analysed at {sr} Hz (rounds: {', '.join(sorted({r['round'] for r in R}))}). "
          f"Full numbers: `results.csv`. Generated by `analyse.py`.", ""]
    if missing:
        md += [f"Missing renders: {len(missing)} (first few: {', '.join(missing[:5])}).", ""]
    if "startup" in log:
        md += ["Startup state reported by supervp.cross~: " +
               ", ".join(f"{k} = {v}" for k, v in log["startup"].items()), ""]

    # Delay table
    md += ["## Delay per configuration (Q3)", "",
           "Delay = actual input-to-output delay in samples, from identity cases: the cross-correlation lag where "
           "stationary material nulls, or the position of the first click after `reset` (which supervp.cross~ "
           "reproduces exactly). `Reported` is supervp.cross~'s own `getlatency` reply from `harness_log.txt`. "
           "For power-of-two windows with transients off, reported = window + 2·hop + 64 while the real delay is "
           "window + hop; 64 is presumably Max's signal vector size.", "",
           "| Window | fftover | Overlap | Transients | Delay (samples) | Delay (ms) | window + hop | Reported | "
           "Reported − delay | From |",
           "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for (cfg, tr), v in sorted(delay_tab.items()):
        rep = ""
        for cid in v["cases"]:
            rep = log.get(cid, {}).get("latency", "")
            if rep != "":
                break
        hop = cfg[0] / cfg[2]
        diff = (rep - v["delay"]) if rep != "" else ""
        md.append(f"| {cfg[0]} | {cfg[1]} | {cfg[2]} | {'on' if tr else 'off'} | {v['delay']} | "
                  f"{1000 * v['delay'] / sr:.2f} | {cfg[0] + hop:g} | {rep} | {diff} | "
                  f"{v['n']} case(s), spread {v['spread']} |")
    md.append("")

    # Identity gain / null
    ident = [r for r in R if "null_db" in r]
    if ident:
        md += ["## Identity gain and null (Q4)", "",
               "Preset 1 (X = Y = 1) on material without silence. A null far below 0 dB means the output is the "
               "input delayed. Click stimuli are excluded (see the click section): after a silent gap the phase "
               "vocoder re-places clicks, which is a property of the algorithm, not a gain.", "",
               "| Case | Stimulus | Window | phasesync | Transients | Delay | Gain (dB) | Null (dB) |",
               "| --- | --- | --- | --- | --- | --- | --- | --- |"]
        for r in sorted(ident, key=lambda r: (r["win"], r["fftover"], r["overlap"], r["transients"], r["id"])):
            md.append(f"| {r['id']} | {r['stim']} | {r['win']}/{r['fftover']}/{r['overlap']} | {r['phasesync']} | "
                      f"{'on' if r['transients'] else 'off'} | {r['delay_xcorr']} | {r['gain_db']} | {r['null_db']} |")
        md.append("")

    clicks = [r for r in R if "delay_firstclick" in r]
    if clicks:
        md += ["## Clicks through the identity preset", "",
               "First click after `reset`: delay to the first output sample above half the click level, and its "
               "amplitude ratio (1.0 = exact). Later clicks: output offset relative to that delay / amplitude ratio. "
               "With transients off, supervp.cross~ re-places every click after the first (frozen synthesis phase "
               "during digital silence, spec 4.9); with transients on, phases are reinitialised and all clicks "
               "land at the same delay.", "",
               "| Case | Window | phasesync | Transients | First click delay | Amp ratio | Later clicks (offset/amp) |",
               "| --- | --- | --- | --- | --- | --- | --- |"]
        for r in sorted(clicks, key=lambda r: (r["win"], r["fftover"], r["overlap"], r["transients"], r["id"])):
            md.append(f"| {r['id']} | {r['win']}/{r['fftover']}/{r['overlap']} | {r['phasesync']} | "
                      f"{'on' if r['transients'] else 'off'} | {r['delay_firstclick']} | {r['firstclick_amp_ratio']} | "
                      f"{r.get('click_offsets', '')} |")
        md.append("")

    if model_rows:
        md += ["## Model in the loop (Q1, Q7)", "",
               "Each eligible case (transients off, no click/burst material) is re-rendered by the candidate "
               "models in `candidates.py` on the same stimulus and compared with the supervp.cross~ render: "
               "`td` = time-domain residual after a global gain and ±4-sample shift (dB, lower is better; "
               "−118 dB is float precision), `mr` = multi-resolution log-magnitude error (dB, median over bins "
               "within 60 dB of the maximum, windows 256/1024/4096). Candidates: window type / frequency "
               "estimator (`phasediff` = per-bin phase difference, `region` = phase difference at the peak bin "
               "propagated to its region, silent bins → 0 Hz) / phase locking (`identity` = Laroche & Dolson "
               "identity locking from the stream with the larger frequency weight, `none`).", "",
               "| Candidate | Cases where best (mr) | Median mr (dB) | Median td (dB) |", "| --- | --- | --- | --- |"]
        for name, _ in MODEL_CANDIDATES:
            tag = name.replace("/", "_")
            mrs = [r[f"mr_{tag}"] for r in model_rows if np.isfinite(r.get(f"mr_{tag}", np.nan))]
            tds = [r[f"td_{tag}"] for r in model_rows if np.isfinite(r.get(f"td_{tag}", np.nan))]
            nbest = sum(1 for r in model_rows if r["best_model"] == name)
            md.append(f"| {name} | {nbest} / {len(model_rows)} | {np.median(mrs):.2f} | {np.median(tds):.1f} |")
        nties = sum(1 for r in model_rows if r["best_model"].startswith("tie"))
        md.append(f"| (tie: every candidate within 0.01 dB, e.g. the exact identity) | {nties} / {len(model_rows)} | | |")
        md += ["", "Per case (best candidate, its errors, and the Blackman-window counterpart):", "",
               "| Case | Stimulus | Window | X Y x y q e | phasesync | Best | mr best | td best | mr blackman | td blackman |",
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
        for r in model_rows:
            bt = (r["best_model"] if not r["best_model"].startswith("tie") else MODEL_CANDIDATES[0][0]).replace("/", "_")
            md.append(f"| {r['id']} | {r['stim']} | {r['win']}/{r['fftover']}/{r['overlap']} | "
                      f"{r['X']:g} {r['Y']:g} {r['x']:g} {r['y']:g} {r['q']:g} {r['e']:g} | {r['phasesync']} | "
                      f"{r['best_model']} | {r[f'mr_{bt}']} | {r[f'td_{bt}']} | "
                      f"{r.get('mr_blackman_region_identity', '')} | {r.get('td_blackman_region_identity', '')} |")
        md.append("")

    D = [r for r in R if "e_fitted" in r and np.isfinite(r["e_fitted"])]
    if D:
        md += ["## Product exponent (Q10)", "",
               "Product-only cases (X = x = 0) on S10, where both streams are 440 Hz sines and the right stream "
               "steps in level. If eq. A holds, the fitted slope (output dB per right-stream dB) equals `qexp`.",
               "", "| Case | q | qexp set | Exponent fitted |", "| --- | --- | --- | --- |"]
        for r in D:
            md.append(f"| {r['id']} | {r['q']} | {r['e']} | {r['e_fitted']} |")
        md.append("")

    F = [r for r in R if "out_peaks_hz" in r]
    if F:
        md += ["## Frequency mixing on the sine pair (Q5, Q6, Q11)", "",
               "Left stream 440 Hz, right stream 660 Hz (S02: right silent). `Absolute` predicts Y·440 + y·660; "
               "`deviation` mixes each stream's offset from the bin centre; `wrapped` is the absolute prediction "
               "folded into ±sr/(2·hop) around the amplitude source's frequency, which is where a phase vocoder "
               "must put it (energy stays in the amplitude's bins). Peaks are listed as Hz(dB re strongest). "
               "`hop` is sr divided by the spacing between the strongest peak and its first frame-rate sideband "
               "(Y = 0.5 cases only): the frame rate actually used.", "",
               "| Case | Window | X | Y | x | y | phasesync | Output peaks Hz(dB) | Absolute | Deviation | Wrapped | "
               "Peak − wrapped | hop |",
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
        for r in F:
            md.append(f"| {r['id']} | {r['win']}/{r['fftover']}/{r['overlap']} | {r['X']:g} | {r['Y']:g} | "
                      f"{r['x']:g} | {r['y']:g} | {r['phasesync']} | {r['out_peaks_hz']} | {r['pred_absolute_hz']} | "
                      f"{r['pred_deviation_hz']} | {r['pred_abs_wrapped_hz']} | {r.get('peak_err_wrapped_hz', '')} | "
                      f"{r.get('hop_from_sidebands', '') or ''} |")
        md.append("")

    T = [r for r in R if "attack_conc_out" in r]
    if T:
        md += ["## Attack sharpness on clicks (Q7, Q8)", "",
               "Share of energy within ±3 ms of each click (1.0 = as sharp as the input click), with the output "
               "aligned by each case's own delay (transients on adds delay). S06 has clicks in the left stream, "
               "S06R in the right stream. Note that with transients off and preset 1, clicks are reproduced sharply "
               "but displaced (see the click section), so this metric is low for a reason other than smearing.", "",
               "| Stimulus | Group | Window | X Y x y q | phasesync | Transients | Delay used | Output | Input clicks |",
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
        for r in sorted(T, key=lambda r: (r["stim"], r["group"], r["win"], r["X"], r["Y"], r["q"],
                                         r["phasesync"], r["transients"])):
            md.append(f"| {r['stim']} | {r['group']} | {r['win']}/{r['fftover']}/{r['overlap']} | "
                      f"{r['X']:g} {r['Y']:g} {r['x']:g} {r['y']:g} {r['q']:g} | {r['phasesync']} | "
                      f"{'on' if r['transients'] else 'off'} | {r['delay_used']} ({r['delay_source']}) | "
                      f"{r['attack_conc_out']} | {r['attack_conc_clicks_in']} |")
        md.append("")

    if notes:
        md += ["## Notes", ""] + [f"- {n}" for n in notes[:60]] + [""]
    (rdir / "report.md").write_text("\n".join(md))
    print(f"Wrote {rdir / 'report.md'} and {rdir / 'results.csv'}")


if __name__ == "__main__":
    main()
