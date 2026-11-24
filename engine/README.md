# Phase 4: C++ real-time engine

A framework-free DSP library that ports `model/crossvp.py` one-to-one. One `crossvp::Engine` processes one
mono channel pair (main stream, sidechain stream) to one mono output; the plugin (Phase 5) owns two.

| Path | What it is |
| --- | --- |
| `include/crossvp/Engine.h` | Public API: `Config` (window, fftover, overlap, transients), `Params` (X, Y, x, y, q, e, phasesync), `Engine` (`prepare`, `reset`, `setParams`, `latency`, `process`) |
| `src/Vocoder.*` | Per-hop core: analysis, estimation, peak regions, mixing, synchronisation, transients, synthesis. Double precision. Mirrors `CrossVocoder` in the Python model method by method |
| `src/Engine.cpp` | Hop scheduling on ring buffers: frames run as soon as their window is complete; output is emitted with the fixed latency window + ceil(hop) (+ window/8 + 1 with transients) |
| `src/Fft.*` | vDSP double real FFT with numpy's conventions |
| `tests/golden_test.cpp` | Runs every case in `model/golden/` with pseudo-random block sizes and reports the residual against the Python render |
| `tests/fft_test.cpp` | FFT wrapper against a naive DFT |

Build and test (macOS, Accelerate):

```
cmake -S engine -B engine/build
cmake --build engine/build
engine/build/fft_test
engine/build/golden_test model/golden            # all golden cases; add case IDs to restrict
```

Real-time rules: `process()` allocates nothing and takes no locks; `prepare()` allocates for a window
configuration and a maximum block size; `setParams()` is applied at the next analysis frame.

## Status (2026-11-16)

`golden_test` passes 28 of 28 cases at −125 to −340 dB residual (threshold −90 dB), with pseudo-random block
sizes between 1 and 512 samples, and the engine's reported latency equals the model's for every configuration
(including 1250/4 with its fractional hop and the transients-on cases). The core runs in double precision;
peak picking uses the same relative tolerance as the Python model so that FFT rounding differences cannot change
a decision.
