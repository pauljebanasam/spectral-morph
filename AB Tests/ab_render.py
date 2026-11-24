#!/usr/bin/env python3
"""A/B test driver: renders the engine side, and aligns the supervp.cross~ side recorded by Max.

One test run takes two input sounds and produces 16 output files in `outputs/`, a matched pair per preset:

    preset-1_cross-engine.wav     the plugin engine (the same AudioProcessor code the AU ships)
    preset-1_cross_external.wav   supervp.cross~ in Max, recorded and trimmed to the same timeline
    ...                           ... for all 8 presets in ab_presets.txt

Both sides read the settings from `ab_presets.txt`, so they cannot drift apart.

Workflow (see README.md for the full version):

    1. put Sound1.wav (left/main stream) and Sound2.wav (right/sidechain stream) in `inputs/`
    2. python3 "AB Tests/ab_render.py" prepare      <- writes the engine side + the Max input file
    3. open ab_test.maxpat in Max, audio on, click "start"
    4. python3 "AB Tests/ab_render.py" collect      <- trims/aligns the external side, writes ab_report.md

Run both steps from anywhere; paths are resolved relative to this script.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
INPUTS, OUTPUTS, RAW = HERE / "inputs", HERE / "outputs", HERE / "raw"
PRESETS_FILE = HERE / "ab_presets.txt"
OFFLINE_RENDER = REPO / "plugin" / "build" / "offline_render"
MODEL_DIR = REPO / "model"
HARNESS_DIR = REPO / "harness"

ENGINE_NAME = "preset-{n}_cross-engine.wav"     # exact names Paul asked for (note: hyphen here ...
EXTERNAL_NAME = "preset-{n}_cross_external.wav"  # ... underscore here; kept as specified)
RAW_NAME = "preset-{n}_external_raw.wav"         # 4-channel recording straight out of Max

COLS = ["preset", "X", "Y", "x", "y", "q", "e", "phasesync", "window", "fftover", "overlap", "transients"]

# Defaults for `prepare`, kept here so --engine-only can tell "the user asked for this" from "argparse
# filled it in", and only mention the options it is actually ignoring.
PREPARE_DEFAULTS = {"tail": 1.0, "resample": None, "dither": None}


# ---------------------------------------------------------------------------- shared helpers

def load_presets():
    rows = []
    for line in PRESETS_FILE.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        # anything after "#" on a row is its description, shown in the report (ab_runner.js ignores it)
        body, _, desc = line.partition("#")
        parts = body.split()
        if len(parts) != len(COLS):
            raise SystemExit(f"{PRESETS_FILE.name}: expected {len(COLS)} columns, got {len(parts)}: {line}")
        row = dict(zip(COLS, parts))
        row["desc"] = desc.strip()
        rows.append(row)
    if not rows:
        raise SystemExit(f"{PRESETS_FILE.name} has no preset rows")
    return rows


def spectral_error(a, b, sr):
    """Median multi-resolution log-magnitude error in dB, from harness/candidates.py so the number is
    comparable with every other figure in the project. `None` if the harness is not available.

    This is the metric that matters once the two sides decorrelate. A waveform residual answers "is this the
    same signal?", and two phase vocoders fed the same input can produce the same spectrum frame by frame and
    still have unrelated waveforms, in which case the residual collapses to 0 dB and says nothing. The
    spectral error keeps measuring whether they put the same energy in the same places."""
    try:
        if str(HARNESS_DIR) not in sys.path:
            sys.path.insert(0, str(HARNESS_DIR))
        from candidates import mr_spectral_error     # noqa: E402
    except Exception:
        return None
    return float(mr_spectral_error(a, b, sr, range_db=60))


def silence_runs(data, min_len=256):
    """Runs of exact digital silence (all channels zero). These matter: the engine's handling of them is a
    known weak point (spec.md 4.9 / section 6 criterion 6), and a run long enough to produce a fully-silent
    analysis frame corrupts everything after it on the engine side but not on the external's."""
    z = np.all(data == 0.0, axis=1)
    runs, start = [], None
    for i, v in enumerate(z):
        if v and start is None:
            start = i
        elif not v and start is not None:
            if i - start >= min_len:
                runs.append((start, i - start))
            start = None
    if start is not None and len(z) - start >= min_len:
        runs.append((start, len(z) - start))
    return runs


def as_stereo(data):
    """(n,) or (n,c) -> (n,2): mono is duplicated, >2 channels are truncated to the first two."""
    if data.ndim == 1:
        return np.stack([data, data], axis=1)
    if data.shape[1] == 1:
        return np.repeat(data, 2, axis=1)
    return data[:, :2]


def resample_to(data, sr_in, sr_out):
    from scipy.signal import resample_poly
    from math import gcd
    g = gcd(int(sr_in), int(sr_out))
    return resample_poly(data, int(sr_out) // g, int(sr_in) // g, axis=0)


def xcorr_lag(signal, reference, max_lag):
    """Lag (samples) at which `signal` best matches `reference`, by FFT cross-correlation.
    Returns (lag, normalised peak height in 0..1); a weak peak means the alignment is not trustworthy."""
    n = len(signal) + len(reference)
    nfft = 1 << (n - 1).bit_length()
    xc = np.fft.irfft(np.fft.rfft(signal, nfft) * np.conj(np.fft.rfft(reference, nfft)), nfft)[:max_lag + 1]
    norm = np.sqrt(np.sum(signal.astype(np.float64) ** 2) * np.sum(reference.astype(np.float64) ** 2)) + 1e-30
    lag = int(np.argmax(xc))
    return lag, float(xc[lag] / norm)


def xcorr_offset(a, b, max_lag):
    """Signed lag that best aligns `b` to `a` (a[n] ~ g*b[n-lag]), searching +-max_lag, with the normalised
    peak height. Used to compare the two sides' outputs with each other, which stays meaningful for every
    preset - unlike correlating an output against the input, which finds spurious peaks whenever the preset
    takes its frequencies from the other stream."""
    n = len(a) + len(b)
    nfft = 1 << (n - 1).bit_length()
    xc = np.fft.irfft(np.fft.rfft(a, nfft) * np.conj(np.fft.rfft(b, nfft)), nfft)
    norm = np.sqrt(np.sum(a.astype(np.float64) ** 2) * np.sum(b.astype(np.float64) ** 2)) + 1e-30
    lags = np.concatenate([np.arange(0, max_lag + 1), np.arange(-max_lag, 0)])
    vals = np.concatenate([xc[:max_lag + 1], xc[-max_lag:]])
    k = int(np.argmax(vals))
    return int(lags[k]), float(vals[k] / norm)


def residual_db(ref, test, shift_search=8):
    """Residual of (ref - g*test) relative to ref, in dB, after a global gain fit and the best shift in
    +-shift_search samples. Same idea as harness/candidates.py's time_domain_nrmse_db."""
    n = min(len(ref), len(test))
    ref, test = ref[:n].astype(np.float64), test[:n].astype(np.float64)
    best = None
    for s in range(-shift_search, shift_search + 1):
        a, b = (ref[s:], test[:n - s]) if s >= 0 else (ref[:s], test[-s:])
        if len(a) < 16:
            continue
        g = np.dot(a, b) / (np.dot(b, b) + 1e-30)
        r = 10 * np.log10((np.sum((a - g * b) ** 2) + 1e-30) / (np.sum(a ** 2) + 1e-30))
        if best is None or r < best[0]:
            best = (r, s, g)
    return best   # (residual dB, shift, gain)


# ---------------------------------------------------------------------------- prepare

def prepare(args):
    if args.engine_only:
        return prepare_engine_only(args)
    s1 = INPUTS / "Sound1.wav"
    s2 = INPUTS / "Sound2.wav"
    for p in (s1, s2):
        if not p.exists():
            raise SystemExit(f"missing {p}. Put Sound1.wav (main/left stream) and Sound2.wav "
                             f"(sidechain/right stream) in {INPUTS}")
    d1, sr1 = sf.read(s1, always_2d=True, dtype="float32")
    d2, sr2 = sf.read(s2, always_2d=True, dtype="float32")

    if sr1 != sr2:
        if args.resample:
            target = args.resample
            if sr1 != target:
                d1, sr1 = resample_to(d1, sr1, target), target
            if sr2 != target:
                d2, sr2 = resample_to(d2, sr2, target), target
        else:
            raise SystemExit(f"Sound1.wav is {sr1} Hz but Sound2.wav is {sr2} Hz. Convert them to a common "
                             f"rate, or re-run with --resample {sr1}")
    elif args.resample and args.resample != sr1:
        d1, d2, sr1 = resample_to(d1, sr1, args.resample), resample_to(d2, sr2, args.resample), args.resample
    sr = sr1

    d1, d2 = as_stereo(d1), as_stereo(d2)

    # Optional dither, mirroring svpcross-device_noise_fix.maxpat: one noise~ at *~ 0.000001 summed into all
    # four supervp.cross~ inlets. Exact-zero samples are what make both the external misbehave (Paul's device)
    # and the engine corrupt its phase (spec 4.9), and a floor this quiet removes the condition entirely.
    # One noise sequence shared by all four channels, as in that patch, and uniform like Max's noise~.
    if args.dither:
        n_max = max(len(d1), len(d2))
        rng = np.random.default_rng(20261119)
        noise = (rng.random(n_max) * 2.0 - 1.0).astype(np.float32) * np.float32(args.dither)
        for arr in (d1, d2):
            for ch in range(arr.shape[1]):
                arr[:, ch] += noise[:len(arr)]
        print(f"Dither: {args.dither:g} ({20 * np.log10(args.dither):.0f} dBFS) added to both streams "
              f"(one shared noise sequence, as in svpcross-device_noise_fix.maxpat).")
    # Pad both streams to the same length, then add a tail so each render captures the engine's own latency
    # and decay. Both sides get bit-identical input, so neither is advantaged.
    n = max(len(d1), len(d2))
    tail = int(round(args.tail * sr))
    total = n + tail
    main = np.zeros((total, 2), dtype=np.float32)
    side = np.zeros((total, 2), dtype=np.float32)
    main[:len(d1)] = d1
    side[:len(d2)] = d2

    RAW.mkdir(exist_ok=True)
    OUTPUTS.mkdir(exist_ok=True)
    main_path, side_path = RAW / "main.wav", RAW / "sidechain.wav"
    sf.write(main_path, main, sr, subtype="FLOAT")
    sf.write(side_path, side, sr, subtype="FLOAT")
    # One 4-channel file for Max, so sfplay~ keeps the two streams sample-locked:
    # ch1-2 = Sound1 L/R (left stream), ch3-4 = Sound2 L/R (right stream).
    sf.write(RAW / "ab_input.wav", np.concatenate([main, side], axis=1), sr, subtype="FLOAT")

    presets = load_presets()
    if not OFFLINE_RENDER.exists() and not args.model:
        raise SystemExit(f"{OFFLINE_RENDER} not found. Build it first:\n"
                         f"  cmake -S plugin -B plugin/build && cmake --build plugin/build -j")

    print(f"Input: {total} samples ({total / sr:.2f} s) at {sr} Hz, stereo x stereo, "
          f"{args.tail:.2f} s tail added.")
    print(f"*** Set Max's audio sample rate to {sr} Hz before running ab_test.maxpat. ***")

    # Digital silence inside the material is a known engine weakness, so say so before a run rather than
    # leaving it to be discovered in the report (see README.md, "Digital silence in your material").
    biggest_window = max(int(r["window"]) for r in load_presets())
    for name, d in (("Sound1.wav", d1), ("Sound2.wav", d2)):
        runs = silence_runs(d)
        if not runs:
            continue
        longest = max(n for _, n in runs)
        where = ", ".join(f"{s / sr:.2f}s({n})" for s, n in runs[:4]) + (" ..." if len(runs) > 4 else "")
        print(f"\n!!! {name} contains {len(runs)} run(s) of exact digital silence >=256 samples: {where}")
        if longest >= biggest_window:
            print(f"    The longest ({longest} samples) is at least one analysis window ({biggest_window}), so it")
            print(f"    WILL produce fully-silent frames, which corrupt the engine's phase from that point on.")
            print(f"    Fix: re-run with --dither (adds a -120 dBFS floor to both streams, exactly as your")
            print(f"    svpcross-device_noise_fix.maxpat does), or trim the silence out of your material.")
        else:
            print(f"    Longest run is {longest} samples, under one analysis window ({biggest_window}), so it")
            print(f"    should not produce fully-silent frames. Watch the report anyway.")
    print()

    for row in presets:
        n_preset = row["preset"]
        out = OUTPUTS / ENGINE_NAME.format(n=n_preset)
        for stale in (out, OUTPUTS / EXTERNAL_NAME.format(n=n_preset), RAW / RAW_NAME.format(n=n_preset)):
            stale.unlink(missing_ok=True)
        if args.model:
            render_with_model(row, main, side, sr, out)
        else:
            render_with_engine(row, main_path, side_path, out)
        print(f"  engine  preset {n_preset}: {out.name}")

    print(f"\nEngine side done ({len(presets)} files in {OUTPUTS}).")
    print("Next: open ab_test.maxpat in Max, turn audio on, click \"start\", wait for \"ab: done\",")
    print(f"then run: python3 \"{Path(__file__).relative_to(REPO)}\" collect")


def prepare_engine_only(args):
    """--engine-only: re-render just the engine side, reusing the input files `prepare` already wrote and
    leaving the Max recordings in `raw/` alone.

    This exists for one situation: the engine and the external turned out to have been run at different
    settings, so the engine side has to be redone but the external side is still good. It reads the input
    from `raw/main.wav` and `raw/sidechain.wav` rather than from `inputs/`, so whatever `prepare` baked in
    (padding, tail, --dither) is reproduced exactly and both sides still share bit-identical input."""
    main_path, side_path = RAW / "main.wav", RAW / "sidechain.wav"
    for q in (main_path, side_path):
        if not q.exists():
            raise SystemExit(f"{q} not found. --engine-only reuses the input a previous `prepare` wrote; "
                             f"run `prepare` without it first.")
    main, sr = sf.read(main_path, always_2d=True, dtype="float32")
    side, sr2 = sf.read(side_path, always_2d=True, dtype="float32")
    if sr != sr2:
        raise SystemExit(f"{main_path.name} is {sr} Hz but {side_path.name} is {sr2} Hz")
    for ignored in ("tail", "resample", "dither"):
        if getattr(args, ignored, None) not in (None, PREPARE_DEFAULTS.get(ignored)):
            print(f"note: --{ignored} is ignored with --engine-only; the existing {main_path.name} / "
                  f"{side_path.name} are reused as they are, to keep both sides on identical input.")

    presets = load_presets()
    if not OFFLINE_RENDER.exists() and not args.model:
        raise SystemExit(f"{OFFLINE_RENDER} not found. Build it first:\n"
                         f"  cmake -S plugin -B plugin/build && cmake --build plugin/build -j")

    print(f"Re-rendering the engine side only, from the existing {main_path.name} / {side_path.name} "
          f"({len(main)} samples, {len(main) / sr:.2f} s at {sr} Hz).")
    kept = sorted(q.name for q in RAW.glob("preset-*_external_raw.wav"))
    print(f"Keeping {len(kept)} Max recording(s) in raw/: {', '.join(kept) if kept else '(none)'}")
    print()

    for row in presets:
        n_preset = row["preset"]
        out = OUTPUTS / ENGINE_NAME.format(n=n_preset)
        # The trimmed external files are derived from the raw recordings by `collect`, so they are stale now
        # and get removed; the raw recordings themselves are deliberately left in place.
        for stale in (out, OUTPUTS / EXTERNAL_NAME.format(n=n_preset)):
            stale.unlink(missing_ok=True)
        if args.model:
            render_with_model(row, main, side, sr, out)
        else:
            render_with_engine(row, main_path, side_path, out)
        print(f"  engine  preset {n_preset}: {out.name}")

    print(f"\nEngine side done ({len(presets)} files in {OUTPUTS}).")
    if kept:
        print("The Max recordings were kept, so if they were made with these same settings you can go")
        print(f"straight to: python3 \"{Path(__file__).relative_to(REPO)}\" collect")
        print("(collect checks the settings supervp.cross~ reported against ab_presets.txt and will say so")
        print("if they disagree.)")
    else:
        print("There are no Max recordings yet - run ab_test.maxpat, then `collect`.")


def render_with_engine(row, main_path, side_path, out_path):
    cmd = [str(OFFLINE_RENDER), "--main", str(main_path), "--sidechain", str(side_path), "--out", str(out_path),
           "--X", row["X"], "--Y", row["Y"], "--x", row["x"], "--y", row["y"], "--q", row["q"], "--e", row["e"],
           "--phasesync", row["phasesync"], "--window", row["window"], "--fftover", row["fftover"],
           "--overlap", row["overlap"]]
    if int(float(row["transients"])):
        cmd.append("--transients")
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"offline_render failed for preset {row['preset']}:\n{r.stdout}\n{r.stderr}")


def render_with_model(row, main, side, sr, out_path):
    """--model: render through the Python reference model instead of the C++ engine. Useful for telling a
    modelling gap apart from a porting bug; the C++ engine is what actually ships."""
    sys.path.insert(0, str(MODEL_DIR))
    from crossvp import Params, Tuning, render, model_delay   # noqa: E402
    p = Params(X=float(row["X"]), Y=float(row["Y"]), x=float(row["x"]), y=float(row["y"]), q=float(row["q"]),
               e=float(row["e"]), phasesync=float(row["phasesync"]), transients=bool(int(float(row["transients"]))),
               window=int(row["window"]), fftover=int(row["fftover"]), overlap=float(row["overlap"]))
    out = np.zeros_like(main)
    for ch in range(2):
        out[:, ch] = render(main[:, ch].astype(np.float64), side[:, ch].astype(np.float64), p, Tuning(),
                            delay=model_delay(p))
    sf.write(out_path, out.astype(np.float32), sr, subtype="FLOAT")


def read_max_log():
    """raw/ab_log.txt, written by ab_runner.js: what supervp.cross~ reported for each preset. Lets the report
    show the external's own latency/window, so a setting it refused or handled differently is visible."""
    path = RAW / "ab_log.txt"
    out = {}
    if not path.exists():
        return out
    for line in path.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 3:
            out.setdefault(parts[0], {})[parts[1]] = parts[2]
    return out


# The settings supervp.cross~ echoes back, and the ab_presets.txt column each one must agree with.
# supervp.cross~ silently clamps values it will not accept (measured 2026-11-19: window 8192 with
# fftover 4 is refused and set to 3, i.e. it caps the FFT at 65536 points), and it posts that to the Max
# console only. Latency does not change with fftover (spec 3.4), so a clamp like that leaves no trace in
# the Offset or Ext latency columns: without this check the two sides can run different FFT sizes and the
# report looks perfectly healthy. Hence checking it here, and refusing to call the run valid if it fails.
REPORTED_SETTINGS = {"windowsize": "window", "fftover": "fftover", "oversamp": "overlap"}


def settings_mismatches(row, rep):
    """[(key, asked, got)] for every setting the external reported differently from ab_presets.txt."""
    out = []
    for key, col in REPORTED_SETTINGS.items():
        got = rep.get(key)
        if got is None:
            continue
        try:
            if abs(float(got) - float(row[col])) > 1e-6:
                out.append((key, row[col], got))
        except ValueError:
            out.append((key, row[col], got))
    return out


# ---------------------------------------------------------------------------- collect

def collect(args):
    main_path = RAW / "main.wav"
    if not main_path.exists():
        raise SystemExit(f"{main_path} not found - run `prepare` first.")
    main, sr = sf.read(main_path, always_2d=True, dtype="float32")
    presets = load_presets()
    reported = read_max_log()

    rows = []
    missing = []
    for row in presets:
        n_preset = row["preset"]
        raw_path = RAW / RAW_NAME.format(n=n_preset)
        if not raw_path.exists():
            missing.append(raw_path.name)
            continue
        rec, rec_sr = sf.read(raw_path, always_2d=True, dtype="float32")
        if rec.shape[1] < 4:
            raise SystemExit(f"{raw_path.name} has {rec.shape[1]} channels, expected 4 "
                             f"(out L, out R, in1 L, in2 L)")
        if rec_sr != sr:
            raise SystemExit(f"{raw_path.name} is {rec_sr} Hz but the prepared input is {sr} Hz - Max's audio "
                             f"sample rate did not match. Set it to {sr} Hz and record again.")

        # The Max recording starts slightly before playback. Find that lead-in by matching the recorded copy
        # of the input (channel 3) against the input file, then trim so sample 0 lines up on both sides. Each
        # side therefore keeps its OWN processing latency, so a latency difference stays visible.
        lead, peak = xcorr_lag(rec[:, 2], main[:, 0], max_lag=min(len(rec) - 1, int(2.0 * sr)))
        ext = np.zeros((len(main), 2), dtype=np.float32)
        seg = rec[lead:lead + len(main), :2]
        ext[:len(seg)] = seg
        out_path = OUTPUTS / EXTERNAL_NAME.format(n=n_preset)
        sf.write(out_path, ext, sr, subtype="FLOAT")

        eng_path = OUTPUTS / ENGINE_NAME.format(n=n_preset)
        entry = dict(preset=n_preset, lead=lead, peak=peak, external=out_path.name)
        if eng_path.exists():
            eng, _ = sf.read(eng_path, always_2d=True, dtype="float32")
            n = min(len(ext), len(eng))
            e0, g0 = ext[:n, 0].astype(np.float64), eng[:n, 0].astype(np.float64)
            # How far apart the two sides sit in time. Both files already share the input's timeline, so this
            # should be 0: anything else is a real latency difference between engine and external.
            offset, offset_peak = xcorr_offset(e0, g0, max_lag=int(0.25 * sr))
            # Residual with that offset taken out, so this number is about timbre, not timing.
            shifted = np.roll(g0, offset)
            res, shift, gain = residual_db(e0, shifted)
            entry.update(mr60=spectral_error(e0, shifted, sr),
                         offset=offset, offset_peak=offset_peak, residual_db=res, shift=shift,
                         gain_db=20 * np.log10(abs(gain) + 1e-30),
                         ext_rms_db=20 * np.log10(np.sqrt(np.mean(e0 ** 2)) + 1e-30),
                         eng_rms_db=20 * np.log10(np.sqrt(np.mean(g0 ** 2)) + 1e-30))
        rep = reported.get(n_preset, {})
        entry["reported_latency"] = rep.get("latency")
        entry["reported_window"] = rep.get("windowsize")
        entry["reported_any"] = bool(rep)
        entry["mismatches"] = settings_mismatches(row, rep)
        rows.append(entry)
        print(f"  external preset {n_preset}: {out_path.name}  (record lead-in {lead} samples, "
              f"match {peak:.3f})")
        if peak < 0.2:
            print(f"    warning: weak alignment match for preset {n_preset} - check that Sound1.wav is not "
                  f"silent at the start, and that Max's sample rate matches {sr} Hz")

    if missing:
        print(f"\nmissing {len(missing)} Max recording(s): {', '.join(missing)}")
        print("Run ab_test.maxpat in Max (audio on, click \"start\") and wait for \"ab: done\".")

    bad = [r for r in rows if r["mismatches"]]
    if bad:
        print(f"\n!!! PARITY BROKEN on {len(bad)} of {len(rows)} preset(s): supervp.cross~ did not run at the")
        print("    settings in ab_presets.txt, so the two sides were not doing the same job and the")
        print("    Residual column below is not a like-for-like comparison.")
        for r in bad:
            for key, asked, got in r["mismatches"]:
                print(f"      preset {r['preset']}: asked {key} {asked}, external reported {got}")
        print("    supervp.cross~ clamps settings it will not accept and only says so in the Max console.")
        print("    Fix: set the column in ab_presets.txt to the value the external reported, then re-render")
        print("    the engine side only (the recordings stay valid):")
        print(f"      python3 \"{Path(__file__).relative_to(REPO)}\" prepare --engine-only")
        print("      python3 \"%s\" collect" % Path(__file__).relative_to(REPO))
    elif not any(r["reported_any"] for r in rows):
        print("\nnote: raw/ab_log.txt has nothing for these presets, so the settings supervp.cross~ actually")
        print("      used could not be verified. It is written when the Max run reaches \"ab: done\".")
    else:
        print("\nSettings check: supervp.cross~ confirmed the window, FFT oversampling and overlap in "
              "ab_presets.txt on every preset.")
    if rows:
        write_report(rows, sr, presets)


def reported_cell(r):
    """The `Ext settings` column: what supervp.cross~ confirmed, or how it disagreed."""
    if r["mismatches"]:
        return "**" + ", ".join(f"{k} {g} not {a}" for k, a, g in r["mismatches"]) + "**"
    return "ok" if r["reported_any"] else "-"


def write_report(rows, sr, presets):
    md = ["# A/B test report", "",
          f"Sample rate {sr} Hz. One pair per preset in `outputs/`: `preset-N_cross-engine.wav` (the plugin "
          f"engine) and `preset-N_cross_external.wav` (supervp.cross~ in Max), both on the same timeline.", "",
          "`Offset` is how far apart the two sides sit in time; both files share the input's timeline, so 0 "
          "means the engine's latency matches the external's exactly, and anything else is a real latency "
          "difference. `Residual` is the engine measured against the external with that offset removed and a "
          "global gain fit applied, so it is about timbre rather than timing (lower is better; it is a "
          "null-test number, not a perceptual one). `Gain` is that fitted level difference, `RMS` each side's "
          "own level.", "",
          "**Read `Spectral` first whenever `Residual` is near 0 dB.** Two phase vocoders can put the same "
          "energy in the same places frame by frame and still produce unrelated waveforms; when that happens "
          "the residual collapses to about 0 dB and stops carrying information, while the gain fit and the "
          "offset become meaningless too. `Spectral` is the median multi-resolution log-magnitude error "
          "(`harness/candidates.py`, 60 dB range), so it keeps working there: 0 dB is identical magnitudes, "
          "under about 1 dB is a close match, and 5 dB or more means the two are genuinely putting energy in "
          "different places.", "",
          "`Ext latency` is what supervp.cross~ itself reported for that pass (from `raw/ab_log.txt`), next to "
          "the engine's own figure — at these window settings that is new ground for both sides, so a "
          "disagreement here is worth knowing about. `Ext settings` checks the window, FFT oversampling and "
          "overlap the external reported against `ab_presets.txt`: `ok` means both sides really did run the "
          "same configuration. The external clamps a setting it will not accept and mentions it only in the "
          "Max console, and latency does not change with FFT oversampling, so without this column such a "
          "mismatch is invisible.", "",
          "| Preset | What it tests | Settings (X Y x y q e / ps / win) | Offset | Residual (dB) | "
          "Spectral (dB) | Gain (dB) | Ext RMS (dB) | Eng RMS (dB) | Ext latency | Ext settings |",
          "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    bad = [r for r in rows if r["mismatches"]]
    if bad:
        detail = "; ".join(f"preset {r['preset']}: asked {k} {a}, got {g}"
                           for r in bad for k, a, g in r["mismatches"])
        md[2:2] = ["> **This run is not a valid comparison.** supervp.cross~ did not run at the settings in "
                   f"`ab_presets.txt` on {len(bad)} of {len(rows)} presets, so the two sides were doing "
                   f"different jobs: {detail}. The external clamps settings it will not accept and reports it "
                   "only in the Max console. Correct `ab_presets.txt`, re-render with "
                   "`prepare --engine-only`, and re-run `collect`.", ""]
    by_preset = {r["preset"]: r for r in presets}
    for r in rows:
        p = by_preset.get(r["preset"], {})
        settings = (f"{p.get('X','?')} {p.get('Y','?')} {p.get('x','?')} {p.get('y','?')} {p.get('q','?')} "
                    f"{p.get('e','?')} / {p.get('phasesync','?')} / {p.get('window','?')}/"
                    f"{p.get('fftover','?')}/{p.get('overlap','?')}"
                    + (" +tr" if int(float(p.get("transients", 0))) else ""))
        desc = p.get("desc", "")
        if "residual_db" in r:
            flag = "" if abs(r["offset"]) <= 8 else " (!)"
            rep_lat = r.get("reported_latency") or "-"
            mr = "-" if r.get("mr60") is None else f"{r['mr60']:.2f}"
            md.append(f"| {r['preset']} | {desc} | {settings} | {r['offset']:+d}{flag} | {r['residual_db']:.1f} | "
                      f"{mr} | {r['gain_db']:+.2f} | {r['ext_rms_db']:.1f} | {r['eng_rms_db']:.1f} | {rep_lat} | "
                      f"{reported_cell(r)} |")
        else:
            md.append(f"| {r['preset']} | {desc} | {settings} | | (engine render missing) | | | | | | "
                      f"{reported_cell(r)} |")
    mixed = [r["preset"] for r in presets if float(r.get("y", 0)) > 0]
    md += ["", "Reminder: a residual of −20 dB is already a close match by null-test standards, and the "
           "project's own target for the single-frequency-source cases was −30 dB (spec.md section 6). "
           "Any row where **both** streams supply frequencies (y > 0"
           + (f": {', '.join(mixed)}" if mixed else "") + ") is expected to score worse, and to decorrelate "
           "entirely rather than degrade gracefully — that is the known open item Q12, not a new fault; judge "
           "those rows by `Spectral`, where the first real run gave 5.3–7.4 dB. Rows with one frequency source "
           "gave −79.6 dB residual and 0.00 dB spectral error on that run, so they should be close to exact. "
           "Trust your ears over this table for the A/B decision; use the table to spot a row that is wrong in "
           "an obvious way (`Ext settings` not ok, an unexpected `Ext latency`, or a row far worse than its "
           "neighbours).", ""]
    path = OUTPUTS / "ab_report.md"
    path.write_text("\n".join(md))
    print(f"\nWrote {path}\n")
    head = next(i for i, line in enumerate(md) if line.startswith("| Preset |"))
    print("\n".join(md[head:head + len(rows) + 2]))


# ---------------------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p1 = sub.add_parser("prepare", help="render the engine side and write the input file Max will play")
    p1.add_argument("--tail", type=float, default=PREPARE_DEFAULTS["tail"],
                    help="seconds of silence added after the input (default 1.0)")
    p1.add_argument("--resample", type=int, default=None, metavar="HZ",
                    help="resample both inputs to this rate (e.g. --resample 44100 to match Max)")
    p1.add_argument("--dither", type=float, nargs="?", const=1e-6, default=None, metavar="AMP",
                    help="add a tiny noise floor to both streams, as svpcross-device_noise_fix.maxpat does "
                         "(bare --dither = 1e-6, i.e. -120 dBFS). Removes the exact-zero samples that make "
                         "both the external and the engine misbehave; both sides get the identical input")
    p1.add_argument("--engine-only", action="store_true",
                    help="re-render only the engine side, reusing raw/main.wav and raw/sidechain.wav and "
                         "keeping the Max recordings in raw/. Use this after correcting a setting in "
                         "ab_presets.txt, so the external side does not have to be recorded again")
    p1.add_argument("--model", action="store_true",
                    help="render through model/crossvp.py (the Python reference) instead of the C++ engine")
    p1.set_defaults(func=prepare)

    p2 = sub.add_parser("collect", help="trim/align the Max recordings and write the report")
    p2.set_defaults(func=collect)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
