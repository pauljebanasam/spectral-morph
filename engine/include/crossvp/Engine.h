// Cross-synthesis engine: real-time port of model/crossvp.py (spec.md section 9).
// One Engine processes one mono channel pair (main stream L, sidechain stream R) to one mono output.
// No allocation, locks or I/O happen in process(); everything is allocated in prepare().
#pragma once

#include <cstddef>
#include <memory>

namespace crossvp {

struct Params {
    double X = 1.0;          // amp left        [K -G]
    double Y = 1.0;          // freq left
    double x = 0.0;          // amp right
    double y = 0.0;          // freq right
    double q = 0.0;          // product factor
    double e = 0.5;          // product exponent CE [K -cross_exp]
    double phasesync = 0.5;  // = -ps_fac, 0 = synchronisation off
};

struct Config {
    int window = 1024;       // analysis = synthesis window length
    int fftover = 0;         // FFT size = next power of two >= window * 2^fftover
    double overlap = 4.0;    // hop = window / overlap (may be fractional)
    bool transients = false; // transient preservation (-P1); changes the latency

    bool operator==(const Config& o) const {
        // overlap is always one of a small fixed set of literal values (spec.md 3.2), so an exact comparison is
        // intentional here; written without `==` on doubles to avoid -Wfloat-equal (engine/ has no JUCE helper).
        bool overlapEqual = !(overlap < o.overlap) && !(o.overlap < overlap);
        return window == o.window && fftover == o.fftover && overlapEqual && transients == o.transients;
    }
    bool operator!=(const Config& o) const { return !(*this == o); }
};

class Vocoder;

class Engine {
public:
    Engine();
    ~Engine();

    // Allocates everything for `cfg` and resets the state. Not real-time safe. `maxBlock` is the largest
    // number of samples a single process() call may pass.
    void prepare(const Config& cfg, int maxBlock);

    // Empties all buffers and the vocoder state (supervp.cross~ "reset"). Real-time safe.
    void reset();

    // Parameters take effect at the next analysis frame. Real-time safe.
    void setParams(const Params& p);

    // Input -> output delay in samples: window + ceil(hop) (+ window/8 + 1 with transients) [M spec 3.4].
    int latency() const;

    // Processes `n` samples. `inL` is the main stream, `inR` the sidechain stream; `out` receives `n`
    // samples delayed by latency(). Any n in [0, maxBlock] is allowed; results do not depend on the blocking.
    void process(const float* inL, const float* inR, float* out, int n);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace crossvp
