// Hop scheduling on ring buffers around the per-hop Vocoder core (spec.md section 9, "Synthesis").
//
// Time is counted in input samples since reset ("stream time"). Frame u is centred at c_u = round(u * hop)
// (round half to even, as numpy) and runs as soon as input sample c_u + N/2 - 1 has arrived. Its windowed
// synthesis frame is overlap-added at c_u - N/2 together with w^2 for the normalisation. Output sample m is
// emitted as output number m + latency, by which time every frame overlapping it has run.
#include "crossvp/Engine.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "Vocoder.h"

namespace crossvp {

struct Engine::Impl {
    Config cfg;
    std::unique_ptr<Vocoder> voc;
    int N = 0, half = 0, latency = 0;
    double hop = 0;
    std::vector<double> inL, inR, out, wsum, frameL, frameR, synth, w2;
    int mask = 0;                 // ring size - 1 (power of two)
    long long nIn = 0;            // input samples received since reset
    long long nOut = 0;           // output samples emitted since reset
    long long frameIndex = 0;     // next frame to run
    long long prevCentre = -1;
    long long clearedTo = 0;      // out/wsum ring is zero for stream positions >= clearedTo

    long long centre(long long u) const { return static_cast<long long>(std::nearbyint(u * hop)); }

    void runFrame(long long c) {
        // frame samples [c - half, c + half)
        for (int i = 0; i < N; ++i) {
            long long t = c - half + i;
            int idx = static_cast<int>(t & mask);
            frameL[i] = t >= 0 ? inL[idx] : 0.0;
            frameR[i] = t >= 0 ? inR[idx] : 0.0;
        }
        double hopUsed = prevCentre < 0 ? hop : static_cast<double>(c - prevCentre);
        voc->analyse(frameL.data(), frameR.data(), hopUsed);
        voc->synthesise(synth.data());
        // make sure the ring is clear up to the end of this frame before accumulating
        long long end = c + half;
        while (clearedTo < end) {
            int idx = static_cast<int>(clearedTo & mask);
            out[idx] = 0.0;
            wsum[idx] = 0.0;
            ++clearedTo;
        }
        for (int i = 0; i < N; ++i) {
            long long t = c - half + i;
            if (t < 0) continue;
            int idx = static_cast<int>(t & mask);
            out[idx] += synth[i];
            wsum[idx] += w2[i];
        }
        prevCentre = c;
    }
};

Engine::Engine() : impl_(new Impl) {}
Engine::~Engine() = default;

void Engine::prepare(const Config& cfg, int maxBlock) {
    Impl& s = *impl_;
    s.cfg = cfg;
    s.voc.reset(new Vocoder(cfg));
    s.N = cfg.window;
    s.half = cfg.window / 2;
    s.hop = cfg.window / cfg.overlap;
    s.latency = cfg.window + static_cast<int>(std::ceil(s.hop)) + (cfg.transients ? cfg.window / 8 + 1 : 0);
    int need = 4 * s.N + s.voc->nfft() + s.latency + maxBlock + 64;
    int size = 1;
    while (size < need) size <<= 1;
    s.mask = size - 1;
    s.inL.assign(size, 0.0);
    s.inR.assign(size, 0.0);
    s.out.assign(size, 0.0);
    s.wsum.assign(size, 0.0);
    s.frameL.assign(s.N, 0.0);
    s.frameR.assign(s.N, 0.0);
    s.synth.assign(s.N, 0.0);
    s.w2.resize(s.N);
    const auto& w = s.voc->windowFn();
    for (int i = 0; i < s.N; ++i) s.w2[i] = w[i] * w[i];
    reset();
}

void Engine::reset() {
    Impl& s = *impl_;
    std::fill(s.inL.begin(), s.inL.end(), 0.0);
    std::fill(s.inR.begin(), s.inR.end(), 0.0);
    std::fill(s.out.begin(), s.out.end(), 0.0);
    std::fill(s.wsum.begin(), s.wsum.end(), 0.0);
    s.nIn = s.nOut = s.frameIndex = 0;
    s.prevCentre = -1;
    s.clearedTo = 0;
    if (s.voc) s.voc->reset();
}

void Engine::setParams(const Params& p) { if (impl_->voc) impl_->voc->setParams(p); }

int Engine::latency() const { return impl_->latency; }

void Engine::process(const float* inL, const float* inR, float* out, int n) {
    Impl& s = *impl_;
    for (int i = 0; i < n; ++i) {
        int idx = static_cast<int>(s.nIn & s.mask);
        s.inL[idx] = inL[i];
        s.inR[idx] = inR[i];
        ++s.nIn;
        // run every frame whose window is now complete
        while (true) {
            long long c = s.centre(s.frameIndex);
            if (c + s.half > s.nIn) break;
            s.runFrame(c);
            ++s.frameIndex;
        }
        // emit output sample m = nOut - latency (zeros during the first `latency` samples)
        long long m = s.nOut - s.latency;
        if (m < 0) {
            out[i] = 0.0f;
        } else {
            int oidx = static_cast<int>(m & s.mask);
            double ws = s.wsum[oidx];
            out[i] = static_cast<float>(s.out[oidx] / std::max(ws, 1e-12));
        }
        ++s.nOut;
    }
}

}  // namespace crossvp
