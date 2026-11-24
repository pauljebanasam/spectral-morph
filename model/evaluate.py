#!/usr/bin/env python3
"""Render harness cases with the reference model and score them against the supervp.cross~ renders.

Usage (from the repo root):
  python3 model/evaluate.py                       # all cases with renders, writes model/fit_report.md
  python3 model/evaluate.py 061_C_S01 054_C_S01   # a few cases, prints scores
  python3 model/evaluate.py --group H --tuning disconnect=linear
  python3 model/evaluate.py --golden               # also write model/golden/<case>.wav for Phase 4

Scores (same definitions as harness/candidates.py): `td` = time-domain residual in dB after a global gain and
the best shift within +-4 samples (lower is better; -118 dB is float precision); `mr` = multi-resolution
log-magnitude error in dB (median over bins within 60 dB of the maximum at windows 256/1024/4096).
"""
import argparse
import csv
import sys
import time
from pathlib import Path

import numpy as np
import soundfile as sf

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "model"))
import candidates as cand  # noqa: E402  (metrics)
from crossvp import Params, Tuning, model_delay, render  # noqa: E402

HARNESS = ROOT / "harness"


def load_cases(renders):
    rows = list(csv.DictReader(open(HARNESS / "cases.csv")))
    res = {}
    for r in csv.DictReader(open(HARNESS / renders / "results.csv")):
        res[r["id"]] = r
    out = []
    for r in rows:
        if (HARNESS / renders / f"{r['id']}.aif").exists():
            r["delay_used"] = int(res[r["id"]]["delay_used"]) if r["id"] in res and res[r["id"]].get("delay_used") else None
            out.append(r)
    return out


def params_of(c):
    return Params(X=float(c["X"]), Y=float(c["Y"]), x=float(c["x"]), y=float(c["y"]), q=float(c["q"]),
                  e=float(c["e"]), phasesync=float(c["phasesync"]), transients=bool(int(c["transients"])),
                  window=int(c["win"]), fftover=int(c["fftover"]), overlap=float(c["overlap"]))


def score_case(c, t, renders, golden=False):
    d, sr = sf.read(HARNESS / renders / f"{c['id']}.aif", always_2d=True)
    out, L, R = d[:, 0], d[:, 2], d[:, 3]
    p = params_of(c)
    delay = c["delay_used"] if c["delay_used"] is not None else model_delay(p)
    yhat = render(L, R, p, t, delay=delay)
    a, b = int(0.45 * sr), min(int(3.2 * sr), len(out))
    td = cand.time_domain_nrmse_db(out[a:b], yhat[a:b])
    mr = cand.mr_spectral_error(out[a:b], yhat[a:b], sr)
    mr40 = cand.mr_spectral_error(out[a:b], yhat[a:b], sr, range_db=40)
    if golden:
        # Golden files for the C++ engine: model output aligned to the engine's own latency (model_delay), the
        # inputs, and the parameters. The score above still uses the external's measured delay.
        g = ROOT / "model" / "golden"
        g.mkdir(exist_ok=True)
        ygold = render(L, R, p, t, delay=model_delay(p)) if model_delay(p) != delay else yhat
        sf.write(g / f"{c['id']}.wav", ygold.astype(np.float32), sr, subtype="FLOAT")
        sf.write(g / f"{c['id']}_in.wav", np.stack([L, R], axis=1).astype(np.float32), sr, subtype="FLOAT")
        import json
        (g / f"{c['id']}.json").write_text(json.dumps(dict(
            X=p.X, Y=p.Y, x=p.x, y=p.y, q=p.q, e=p.e, phasesync=p.phasesync, transients=int(p.transients),
            window=p.window, fftover=p.fftover, overlap=p.overlap, sr=int(sr), latency=model_delay(p)), indent=1))
    return td, mr, delay, mr40


def parse_tuning(items):
    t = Tuning()
    for it in items or []:
        k, v = it.split("=", 1)
        cur = getattr(t, k)
        if isinstance(cur, bool):
            v = v.lower() in ("1", "true", "yes")
        elif isinstance(cur, int):
            v = int(v)
        elif isinstance(cur, float):
            v = float(v)
        setattr(t, k, v)
    return t


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cases", nargs="*")
    ap.add_argument("--renders", default="renders")
    ap.add_argument("--group", action="append", help="restrict to these groups (A-M)")
    ap.add_argument("--tuning", action="append", help="override Tuning fields, e.g. disconnect=linear")
    ap.add_argument("--golden", action="store_true")
    ap.add_argument("--transients", choices=("off", "on", "all"), default="off",
                    help="which transient settings to evaluate (default: off only)")
    args = ap.parse_args()
    t = parse_tuning(args.tuning)
    cases = load_cases(args.renders)
    if args.cases:
        cases = [c for c in cases if c["id"] in args.cases]
    if args.group:
        cases = [c for c in cases if c["group"] in args.group]
    if args.transients != "all":
        cases = [c for c in cases if int(c["transients"]) == (1 if args.transients == "on" else 0)]
    t0 = time.time()
    rows = []
    for i, c in enumerate(cases):
        td, mr, delay, mr40 = score_case(c, t, args.renders, golden=args.golden)
        rows.append((c, td, mr, delay, mr40))
        print(f"{c['id']:12s} {c['stim']:5s} {c['win']}/{c['fftover']}/{c['overlap']:>4} XYxyq={c['X']} {c['Y']} "
              f"{c['x']} {c['y']} {c['q']} ps={c['phasesync']} tr={c['transients']} delay={delay}  "
              f"td {td:7.1f} dB  mr60 {mr:5.2f} dB  mr40 {mr40:5.2f} dB", flush=True)
    if not args.cases:
        write_report(rows, t, time.time() - t0)


def write_report(rows, t, secs):
    md = ["# Reference model fit report", "",
          f"{len(rows)} cases, tuning: `{t}`. Metrics as in `harness/candidates.py` "
          f"(`td` time-domain residual dB, `mr` multi-resolution spectral error dB). {secs:.0f} s.", ""]
    # summary per category
    def cat(c):
        Y, y = float(c["Y"]), float(c["y"])
        if Y * y == 0 and float(c["q"]) == 0 and not int(c["transients"]):
            return "single frequency source"
        if Y * y > 0:
            return "mixed frequency sources"
        if int(c["transients"]):
            return "transients on"
        return "product term"
    md += ["| Category | Cases | Median td (dB) | Median mr60 (dB) | Worst mr60 (dB) | Median mr40 (dB) | Worst mr40 (dB) |",
           "| --- | --- | --- | --- | --- | --- | --- |"]
    for name in ("single frequency source", "product term", "mixed frequency sources", "transients on"):
        sel = [r for r in rows if cat(r[0]) == name]
        if sel:
            md.append(f"| {name} | {len(sel)} | {np.median([r[1] for r in sel]):.1f} | "
                      f"{np.median([r[2] for r in sel]):.2f} | {max(r[2] for r in sel):.2f} | "
                      f"{np.median([r[4] for r in sel]):.2f} | {max(r[4] for r in sel):.2f} |")
    md += ["", "`mr60`/`mr40`: bins within 60/40 dB of the maximum. `mr40` is the perceptually relevant one; "
           "`mr60` is dominated by lines 30-60 dB down.", "",
           "| Case | Stimulus | Window | X Y x y q e | phasesync | tr | delay | td (dB) | mr60 (dB) | mr40 (dB) |",
           "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for c, td, mr, delay, mr40 in rows:
        md.append(f"| {c['id']} | {c['stim']} | {c['win']}/{c['fftover']}/{c['overlap']} | {c['X']} {c['Y']} {c['x']} "
                  f"{c['y']} {c['q']} {c['e']} | {c['phasesync']} | {c['transients']} | {delay} | {td:.1f} | {mr:.2f} | {mr40:.2f} |")
    (ROOT / "model" / "fit_report.md").write_text("\n".join(md) + "\n")
    print(f"Wrote {ROOT / 'model' / 'fit_report.md'}")


if __name__ == "__main__":
    main()
