// Shared helpers for the plugin tests (processor_test, mix_alignment_test): test signals, running a signal
// through SpectralMorphAudioProcessor, parameter setters, residuals and cross-correlation.
#pragma once

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <vector>

#include <crossvp/Engine.h>

#include "../source/PluginProcessor.h"

namespace testutil {

inline double residualDb(const std::vector<float>& ref, const std::vector<float>& test, size_t a, size_t b) {
    double num = 0, den = 0;
    for (size_t i = a; i < b && i < ref.size() && i < test.size(); ++i) {
        double d = (double) ref[i] - (double) test[i];
        num += d * d;
        den += (double) ref[i] * ref[i];
    }
    return 10.0 * std::log10((num + 1e-30) / (den + 1e-30));
}

inline bool anyNonFinite(const std::vector<float>& v) {
    for (float x : v) if (!std::isfinite(x)) return true;
    return false;
}
// Stereo main + stereo sidechain test signal, one vector per channel (main L, main R, sc L, sc R).
struct Signal { std::vector<float> ch[4]; size_t size() const { return ch[0].size(); } };

inline Signal makeNoise(size_t n, unsigned seedMain, unsigned seedSc, float level = 0.25f) {
    Signal s;
    std::mt19937 rm(seedMain), rs(seedSc);
    std::uniform_real_distribution<float> u(-level, level);
    for (auto& c : s.ch) c.resize(n);
    for (size_t i = 0; i < n; ++i) {
        s.ch[0][i] = u(rm);
        s.ch[1][i] = u(rm);
        s.ch[2][i] = u(rs);
        s.ch[3][i] = u(rs);
    }
    return s;
}

// Runs `sig` through `proc` in host blocks of `blockSize` (the last one may be shorter). Returns the two output
// channels. `beforeBlock(sampleOffset)` runs before each block.
struct Stereo { std::vector<float> l, r; };

// `bypassed(sampleOffset)`, if given, chooses processBlockBypassed() for that block.
inline Stereo runSignal(SpectralMorphAudioProcessor& proc, const Signal& sig, int blockSize,
                 const std::function<void(size_t)>& beforeBlock = {},
                 const std::function<bool(size_t)>& bypassed = {}) {
    Stereo out;
    out.l.resize(sig.size());
    out.r.resize(sig.size());
    juce::AudioBuffer<float> buf(4, blockSize);
    juce::MidiBuffer midi;
    for (size_t pos = 0; pos < sig.size(); pos += (size_t) blockSize) {
        const int n = (int) std::min<size_t>((size_t) blockSize, sig.size() - pos);
        if (beforeBlock) beforeBlock(pos);
        buf.setSize(4, n, false, false, true);
        for (int c = 0; c < 4; ++c) std::memcpy(buf.getWritePointer(c), sig.ch[c].data() + pos, sizeof(float) * (size_t) n);
        if (bypassed && bypassed(pos)) proc.processBlockBypassed(buf, midi);
        else proc.processBlock(buf, midi);
        std::memcpy(out.l.data() + pos, buf.getReadPointer(0), sizeof(float) * (size_t) n);
        std::memcpy(out.r.data() + pos, buf.getReadPointer(1), sizeof(float) * (size_t) n);
    }
    return out;
}

inline bool bitEqual(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), sizeof(float) * a.size()) == 0;
}

inline void setParam(SpectralMorphAudioProcessor& proc, const char* id, float value) {
    auto* p = proc.apvts.getParameter(id);
    p->setValueNotifyingHost(p->convertTo0to1(value));
}

inline float rawParam(SpectralMorphAudioProcessor& proc, const char* id) { return proc.apvts.getRawParameterValue(id)->load(); }

inline void setConfig(SpectralMorphAudioProcessor& proc, int window, double overlap, bool transients, int fftover = 0) {
    setParam(proc, Params::windowSizeId, (float) Params::windowSizeChoices.indexOf(window));
    setParam(proc, Params::overlapId, (float) Params::overlapChoices.indexOf(overlap));
    setParam(proc, Params::fftOverId, (float) fftover);
    setParam(proc, Params::transientsId, transients ? 1.0f : 0.0f);
}

// The reference for T1/T7: crossvp::Engine run directly, one engine per channel, with exactly the parameter
// values the processor holds (read back from it, so no rounding difference can creep in).
inline Stereo runEngineDirect(SpectralMorphAudioProcessor& proc, const Signal& sig, int blockSize) {
    crossvp::Params p;
    p.X = rawParam(proc, Params::ampLeftId);
    p.Y = rawParam(proc, Params::freqLeftId);
    p.x = rawParam(proc, Params::ampRightId);
    p.y = rawParam(proc, Params::freqRightId);
    p.q = rawParam(proc, Params::qFactorId);
    p.e = rawParam(proc, Params::qExponentId);
    p.phasesync = rawParam(proc, Params::phaseSyncId);
    crossvp::Config cfg;   // 1024/0/4, transients off: the defaults
    Stereo out;
    std::vector<float>* dst[2] = {&out.l, &out.r};
    for (int ch = 0; ch < 2; ++ch) {
        crossvp::Engine e;
        e.prepare(cfg, 8192);
        e.setParams(p);
        dst[ch]->resize(sig.size());
        for (size_t pos = 0; pos < sig.size(); pos += (size_t) blockSize) {
            int n = (int) std::min<size_t>((size_t) blockSize, sig.size() - pos);
            e.process(sig.ch[ch].data() + pos, sig.ch[2 + ch].data() + pos, dst[ch]->data() + pos, n);
        }
    }
    return out;
}

inline double residualRange(const std::vector<float>& ref, const std::vector<float>& test, size_t a, size_t b) {
    return residualDb(ref, test, a, b);
}

// Lag (in samples) of `b` relative to `a` that maximises the normalised cross-correlation over [a0, a1), searching
// [-maxLag, maxLag]. `a0 - maxLag` and `a1 + maxLag` must lie inside both signals.
inline int xcorrPeakLag(const std::vector<float>& a, const std::vector<float>& b, size_t a0, size_t a1, int maxLag,
                 double* peakOut) {
    double ea = 0;
    for (size_t i = a0; i < a1; ++i) ea += (double) a[i] * a[i];
    int bestLag = 0;
    double best = -1;
    for (int lag = -maxLag; lag <= maxLag; ++lag) {
        double c = 0, eb = 0;
        for (size_t i = a0; i < a1; ++i) {
            double y = b[(size_t) ((long long) i + lag)];
            c += (double) a[i] * y;
            eb += y * y;
        }
        double r = std::abs(c) / std::sqrt(ea * eb + 1e-300);
        if (r > best) { best = r; bestLag = lag; }
    }
    if (peakOut) *peakOut = best;
    return bestLag;
}

}  // namespace testutil
