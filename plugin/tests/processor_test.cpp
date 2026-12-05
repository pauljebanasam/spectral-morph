// Exercises SpectralMorphAudioProcessor directly (no AudioComponent/CoreAudio ceremony: auval already drives the
// AU wrapper itself through real render calls). This checks the Phase 5/6 logic that auval's generic tests do
// not: bus-to-engine channel wiring, the identity preset through the full processBlock() path, the "identical
// sidechain = no sidechain" quirk (spec 5), latency reporting, state save/restore, a window-size change
// crossfading without glitching, the Amp/Freq Balance macro push-through, and the 8 help-patch presets.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <vector>

#include "../source/PluginProcessor.h"
#include "../source/Presets.h"

namespace {

double residualDb(const std::vector<float>& ref, const std::vector<float>& test, size_t a, size_t b) {
    double num = 0, den = 0;
    for (size_t i = a; i < b && i < ref.size() && i < test.size(); ++i) {
        double d = (double) ref[i] - (double) test[i];
        num += d * d;
        den += (double) ref[i] * ref[i];
    }
    return 10.0 * std::log10((num + 1e-30) / (den + 1e-30));
}

bool anyNonFinite(const std::vector<float>& v) {
    for (float x : v) if (!std::isfinite(x)) return true;
    return false;
}

// Runs `numBlocks` blocks of `blockSize` samples of a 440 Hz sine through `proc`, calling `beforeBlock` just
// before each processBlock() (so a test can change parameters mid-stream). Returns the main-L input and
// output histories, and whether the sidechain channels were fed a copy of the main input (the "duplicate
// sidechain" quirk) or left silent.
struct Histories { std::vector<float> in, out; };

Histories runSine(SpectralMorphAudioProcessor& proc, int numBlocks, int blockSize, double sr, bool duplicateSidechain,
                   const std::function<void(int)>& beforeBlock = {}) {
    Histories h;
    h.in.reserve((size_t) numBlocks * (size_t) blockSize);
    h.out.reserve((size_t) numBlocks * (size_t) blockSize);
    const int channels = std::max(proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels());
    juce::MidiBuffer midi;
    double phase = 0.0;
    const double freq = 440.0;
    for (int b = 0; b < numBlocks; ++b) {
        if (beforeBlock) beforeBlock(b);
        juce::AudioBuffer<float> buf(channels, blockSize);
        buf.clear();
        for (int i = 0; i < blockSize; ++i) {
            float s = 0.2f * (float) std::sin(2.0 * M_PI * freq * phase / sr);
            phase += 1.0;
            buf.setSample(0, i, s);
            buf.setSample(1, i, s);
            if (duplicateSidechain && channels >= 4) {
                buf.setSample(2, i, s);   // bit-identical to main: the "no sidechain" quirk should trigger
                buf.setSample(3, i, s);
            }
            h.in.push_back(s);
        }
        proc.processBlock(buf, midi);
        for (int i = 0; i < blockSize; ++i) h.out.push_back(buf.getSample(0, i));
    }
    return h;
}

// Stereo main + stereo sidechain test signal, one vector per channel (main L, main R, sc L, sc R).
struct Signal { std::vector<float> ch[4]; size_t size() const { return ch[0].size(); } };

Signal makeNoise(size_t n, unsigned seedMain, unsigned seedSc, float level = 0.25f) {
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

Stereo runSignal(SpectralMorphAudioProcessor& proc, const Signal& sig, int blockSize,
                 const std::function<void(size_t)>& beforeBlock = {}) {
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
        proc.processBlock(buf, midi);
        std::memcpy(out.l.data() + pos, buf.getReadPointer(0), sizeof(float) * (size_t) n);
        std::memcpy(out.r.data() + pos, buf.getReadPointer(1), sizeof(float) * (size_t) n);
    }
    return out;
}

bool bitEqual(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), sizeof(float) * a.size()) == 0;
}

}  // namespace

int main() {
    // The background reinit thread posts the latency update via MessageManager::callAsync (PluginProcessor.cpp,
    // run()), since a real host always runs a message loop; this console test must run one too, briefly, to
    // observe that update (see the window-size-change case below).
    juce::ScopedJuceInitialiser_GUI juceInit;
    int failures = 0;
    const double sr = 44100.0;
    const int blockSize = 512;

    // --- 1. Identity preset through the real processBlock() path (defaults: X=Y=1, x=y=q=0) ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        int totalIn = proc.getTotalNumInputChannels();
        int totalOut = proc.getTotalNumOutputChannels();
        int latency = proc.getLatencySamples();
        std::printf("bus wiring: totalIn=%d totalOut=%d latency=%d (expect 4, 2, 1280)\n", totalIn, totalOut, latency);
        if (totalIn != 4 || totalOut != 2) { std::printf("  FAIL: unexpected bus channel counts\n"); ++failures; }
        if (latency != 1280) { std::printf("  FAIL: unexpected latency for the default 1024/0/4 config\n"); ++failures; }

        const int numBlocks = 60;   // 60*512 = 30720 samples, well past the 1280-sample latency
        auto h = runSine(proc, numBlocks, blockSize, sr, /*duplicateSidechain=*/false);
        if (anyNonFinite(h.out)) { std::printf("  FAIL: non-finite output on the identity preset\n"); ++failures; }
        size_t n = h.in.size() - (size_t) latency;
        double res = residualDb(h.in, std::vector<float>(h.out.begin() + latency, h.out.end()), n / 4, n);
        std::printf("  identity residual (aligned by latency): %.1f dB\n", res);
        if (res > -40.0) { std::printf("  FAIL: identity preset does not null through the AU bus wiring\n"); ++failures; }
    }

    // --- 2. Sidechain duplicate-of-main quirk, with a nonzero right-stream weight (spec 5) ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        proc.apvts.getParameter(Params::ampRightId)->setValueNotifyingHost(
            proc.apvts.getParameter(Params::ampRightId)->convertTo0to1(1.0f));   // x = 1: now sensitive to the SC
        auto h = runSine(proc, 60, blockSize, sr, /*duplicateSidechain=*/true);
        int latency = proc.getLatencySamples();
        if (anyNonFinite(h.out)) { std::printf("  FAIL: non-finite output with a duplicated sidechain\n"); ++failures; }
        size_t n = h.in.size() - (size_t) latency;
        // x=1 on a duplicated (= "no sidechain") buffer should still null like X=1 alone, not double the signal.
        double res = residualDb(h.in, std::vector<float>(h.out.begin() + latency, h.out.end()), n / 4, n);
        std::printf("duplicated-sidechain quirk residual: %.1f dB (should still null, not self-modulate)\n", res);
        if (res > -40.0) { std::printf("  FAIL: duplicated sidechain was not treated as \"no sidechain\"\n"); ++failures; }
    }

    // --- 3. State save/restore round-trips a non-default parameter set ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        proc.apvts.getParameterAsValue(Params::qFactorId) = 0.37;
        proc.apvts.getParameterAsValue(Params::phaseSyncId) = 0.2;
        juce::MemoryBlock state;
        proc.getStateInformation(state);

        SpectralMorphAudioProcessor proc2;
        proc2.prepareToPlay(sr, blockSize);
        proc2.setStateInformation(state.getData(), (int) state.getSize());
        float q1 = proc.apvts.getRawParameterValue(Params::qFactorId)->load();
        float q2 = proc2.apvts.getRawParameterValue(Params::qFactorId)->load();
        float ps1 = proc.apvts.getRawParameterValue(Params::phaseSyncId)->load();
        float ps2 = proc2.apvts.getRawParameterValue(Params::phaseSyncId)->load();
        std::printf("state round-trip: q %.3f -> %.3f, phaseSync %.3f -> %.3f\n", q1, q2, ps1, ps2);
        if (std::abs(q1 - q2) > 1e-4f || std::abs(ps1 - ps2) > 1e-4f) {
            std::printf("  FAIL: parameter state did not round-trip\n");
            ++failures;
        }
    }

    // --- 4. Changing the (non-automatable) window size mid-stream crossfades without glitching ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        auto h = runSine(proc, 80, blockSize, sr, false, [&](int b) {
            if (b == 20) {
                auto* p = (juce::AudioParameterChoice*) proc.apvts.getParameter(Params::windowSizeId);
                p->setValueNotifyingHost(p->convertTo0to1((float) Params::windowSizeChoices.indexOf(2048)));
            }
        });
        // give the background thread time to build the new engine, and pump the message loop so the
        // MessageManager::callAsync latency update (PluginProcessor.cpp, run()) actually gets dispatched
        for (int i = 0; i < 50 && proc.getLatencySamples() == 1280; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        int newLatency = proc.getLatencySamples();
        std::printf("window-size change: latency now %d (expect 2560 for 2048/0/4)\n", newLatency);
        if (anyNonFinite(h.out)) { std::printf("  FAIL: non-finite output across a window-size change\n"); ++failures; }
        if (newLatency != 2560) { std::printf("  FAIL: latency did not update after the window-size change\n"); ++failures; }
    }

    // --- 5. Amp/Freq Balance macros push through to the four underlying parameters (spec 3.2) ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        auto setNorm = [&](const char* id, float v) {
            auto* p = proc.apvts.getParameter(id);
            p->setValueNotifyingHost(p->convertTo0to1(v));
        };
        auto raw = [&](const char* id) { return proc.apvts.getRawParameterValue(id)->load(); };

        setNorm(Params::ampBalanceId, 0.3f);
        float X = raw(Params::ampLeftId), x = raw(Params::ampRightId);
        std::printf("ampBalance 0.3 -> ampLeft=%.3f (want 0.7) ampRight=%.3f (want 0.3)\n", X, x);
        if (std::abs(X - 0.7f) > 1e-4f || std::abs(x - 0.3f) > 1e-4f) {
            std::printf("  FAIL: Amp Balance did not push through correctly\n");
            ++failures;
        }

        setNorm(Params::freqBalanceId, 0.6f);
        float Y = raw(Params::freqLeftId), y = raw(Params::freqRightId);
        std::printf("freqBalance 0.6 -> freqLeft=%.3f (want 0.4) freqRight=%.3f (want 0.6)\n", Y, y);
        if (std::abs(Y - 0.4f) > 1e-4f || std::abs(y - 0.6f) > 1e-4f) {
            std::printf("  FAIL: Freq Balance did not push through correctly\n");
            ++failures;
        }
    }

    // --- 6. The 8 help-patch presets (spec 3.3) set exactly the table's X/Y/x/y/q/e/phasesync ---
    {
        SpectralMorphAudioProcessor proc;
        proc.prepareToPlay(sr, blockSize);
        if (proc.getNumPrograms() != (int) Presets::kPresets.size()) {
            std::printf("  FAIL: getNumPrograms() != %zu\n", Presets::kPresets.size());
            ++failures;
        }
        for (int i = 0; i < proc.getNumPrograms(); ++i) {
            proc.setCurrentProgram(i);
            const auto& want = Presets::kPresets[(size_t) i];
            auto raw = [&](const char* id) { return proc.apvts.getRawParameterValue(id)->load(); };
            float got[7] = {raw(Params::ampLeftId), raw(Params::freqLeftId), raw(Params::ampRightId),
                            raw(Params::freqRightId), raw(Params::qFactorId), raw(Params::qExponentId),
                            raw(Params::phaseSyncId)};
            float wantArr[7] = {want.X, want.Y, want.x, want.y, want.q, want.e, want.phaseSync};
            bool ok = true;
            for (int k = 0; k < 7; ++k) if (std::abs(got[k] - wantArr[k]) > 1e-4f) ok = false;
            std::printf("preset %d (%s): %s\n", i, want.name, ok ? "OK" : "MISMATCH");
            if (!ok) { std::printf("  FAIL: preset %d did not set the expected parameter values\n", i); ++failures; }
            if (proc.getCurrentProgram() != i) {
                std::printf("  FAIL: getCurrentProgram() did not report %d\n", i);
                ++failures;
            }
        }
        // A preset must not touch the non-automatable window/overlap/transients settings (spec 3.3 note).
        auto raw = [&](const char* id) { return proc.apvts.getRawParameterValue(id)->load(); };
        float winBefore = raw(Params::windowSizeId);
        proc.setCurrentProgram(4);   // preset 5 (q = 1, e = 0.75): the most different from the defaults
        if (std::abs(raw(Params::windowSizeId) - winBefore) > 1e-6f) {
            std::printf("  FAIL: recalling a preset changed the window size\n");
            ++failures;
        }
    }

    // --- 7. A host block longer than maxBlockSize_ is processed in chunks with no change to the output ---
    {
        const Signal sig = makeNoise(60000, 11, 12);
        SpectralMorphAudioProcessor small, big;
        small.prepareToPlay(sr, blockSize);
        big.prepareToPlay(sr, blockSize);   // maxBlockSize_ = 8192, so a 20000-sample block needs 3 chunks
        auto a = runSignal(small, sig, blockSize);
        auto b = runSignal(big, sig, 20000);
        bool same = bitEqual(a.l, b.l) && bitEqual(a.r, b.r);
        std::printf("oversized host block (20000 vs 512): %s\n", same ? "bit-identical" : "DIFFERENT");
        if (!same) { std::printf("  FAIL: chunked processing changed the output\n"); ++failures; }
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURE(S)\n", failures);
    return failures ? 1 : 0;
}
