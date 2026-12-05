// Exercises SpectralMorphAudioProcessor directly (no AudioComponent/CoreAudio ceremony: auval already drives the
// AU wrapper itself through real render calls). This checks the Phase 5/6 logic that auval's generic tests do
// not: bus-to-engine channel wiring, the identity preset through the full processBlock() path, the "identical
// sidechain = no sidechain" quirk (spec 5), latency reporting, state save/restore, a window-size change
// crossfading without glitching, the Amp/Freq Balance macro push-through, and the 8 help-patch presets.
// v1.1 adds the dry/wet mixer tests of docs/features/dry-wet-envelope.md section 10 (T1 and T3-T7; T2 lives in
// mix_alignment_test, the follower unit tests in envelope_test).
#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "../source/PluginProcessor.h"
#include "../source/Presets.h"
#include "test_helpers.h"

using namespace testutil;

namespace {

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

// T5: a window change 1024 -> 8192 at overlap 8 mid-stream, on stereo noise. The change is requested at
// `changeAt`; the test then pumps the message loop until the background thread has handed the new engine set
// over (its latency update arrives right after the handoff), so the set is picked up at the first sample of the
// next block, `handoff`. Measures the RMS of every 10 ms window (sliding, 1-sample step) from 100 ms before the
// handoff to the end, relative to the steady-state RMS before the change.
struct TransitionResult {
    double steadyDb = 0, minSegRelDb = 0;
    long long minSegAfterHandoff = 0, samplesBelow4dB = 0, firstBelow = -1, lastBelow = -1;
    size_t handoff = 0;
    int latBefore = 0, latAfter = 0;
    bool nonFinite = false;
    int handoffs = 0;
    Stereo out;   // after the run plus 600 ms of message-loop time and another 0.5 s of audio
    long long zeroRunStart = 0, zeroRunLength = 0;   // longest run of exact 0.0f samples after the handoff (L)
};

TransitionResult runTransition(double sr, float wetDb, float dryMainDb, bool transients) {
    TransitionResult r;
    const int blockSize = 512;
    const size_t changeAt = 44032;   // block-aligned, ~1 s
    const Signal sig = makeNoise(changeAt + (size_t) (2.5 * sr), 51, 52);
    SpectralMorphAudioProcessor proc;
    setConfig(proc, 1024, 8.0, transients);
    setParam(proc, Params::wetLevelId, wetDb);
    setParam(proc, Params::dryMainLevelId, dryMainDb);
    proc.prepareToPlay(sr, blockSize);
    r.latBefore = proc.getLatencySamples();
    auto out = runSignal(proc, sig, blockSize, [&](size_t pos) {
        if (pos == changeAt) setParam(proc, Params::windowSizeId, (float) Params::windowSizeChoices.indexOf(8192));
        if (pos == changeAt + (size_t) blockSize) {
            for (int i = 0; i < 200 && proc.getLatencySamples() == r.latBefore; ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            r.handoff = pos;
        }
    });
    r.latAfter = proc.getLatencySamples();
    r.nonFinite = anyNonFinite(out.l) || anyNonFinite(out.r);
    // Give the background thread time to (wrongly) build a second set, then run more audio so it would be
    // picked up. 1.0 did exactly that (PROVENANCE.md, 2026-12-05); the count must stay at 1.
    for (int i = 0; i < 60; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
    runSignal(proc, makeNoise((size_t) (0.5 * sr), 53, 54), blockSize);
    r.handoffs = proc.getNumEngineHandoffs();
    const int seg = (int) std::lround(0.010 * sr);
    double worst = 1e9;
    for (const auto* ch : {&out.l, &out.r}) {
        const auto& v = *ch;
        double steady = 0;
        const size_t s0 = (size_t) r.latBefore + 4096;
        for (size_t i = s0; i < changeAt; ++i) steady += (double) v[i] * v[i];
        steady /= (double) (changeAt - s0);
        r.steadyDb = 10.0 * std::log10(steady);
        std::vector<double> cum(v.size() + 1, 0.0);
        for (size_t i = 0; i < v.size(); ++i) cum[i + 1] = cum[i] + (double) v[i] * v[i];
        for (size_t a = r.handoff - (size_t) (0.1 * sr); a + (size_t) seg <= v.size(); ++a) {
            double ms = (cum[a + (size_t) seg] - cum[a]) / seg;
            double rel = 10.0 * std::log10(ms / steady + 1e-30);
            if (rel < worst) { worst = rel; r.minSegAfterHandoff = (long long) a - (long long) r.handoff; }
            if (rel < -4.0) {
                ++r.samplesBelow4dB;
                long long at = (long long) a - (long long) r.handoff;
                if (r.firstBelow < 0 || at < r.firstBelow) r.firstBelow = at;
                r.lastBelow = std::max(r.lastBelow, at + seg);
            }
        }
    }
    r.minSegRelDb = worst;
    long long run = 0;
    for (size_t i = r.handoff; i < out.l.size(); ++i) {
        run = out.l[i] == 0.0f ? run + 1 : 0;
        if (run > r.zeroRunLength) { r.zeroRunLength = run; r.zeroRunStart = (long long) (i - r.handoff) - run + 1; }
    }
    r.out = std::move(out);
    return r;
}

void printTransition(const char* name, const TransitionResult& r) {
    std::printf("T5%s: latency %d -> %d, steady %.1f dB RMS, worst 10 ms window %.1f dB re steady at handoff%+lld, "
                "%lld window positions below -4 dB", name, r.latBefore, r.latAfter, r.steadyDb, r.minSegRelDb,
                r.minSegAfterHandoff, r.samplesBelow4dB);
    if (r.samplesBelow4dB > 0) std::printf(" (from handoff%+lld to %+lld samples)", r.firstBelow, r.lastBelow);
    if (r.zeroRunLength > 0)
        std::printf("; longest exact-zero run %lld samples from handoff%+lld", r.zeroRunLength, r.zeroRunStart);
    std::printf("; %d handoff(s)%s\n", r.handoffs, r.nonFinite ? ", NON-FINITE SAMPLES" : "");
}

}  // namespace

int main() {
    // The background reinit thread posts the latency update through juce::AsyncUpdater (PluginProcessor.cpp,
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
        // async latency update (PluginProcessor.cpp, run()) actually gets dispatched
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

    // --- v1.1 parameter conventions (feature spec section 3) ---
    {
        SpectralMorphAudioProcessor proc;
        auto* wet = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts.getParameter(Params::wetLevelId));
        auto* att = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts.getParameter(Params::envAttackId));
        auto* rel = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts.getParameter(Params::envReleaseId));
        const float pos0dB = wet->convertTo0to1(0.0f);
        const juce::String bottomText = wet->getText(0.0f, 32);
        const float parsedInf = wet->convertFrom0to1(wet->getValueForText("-inf"));
        const float gain0 = Params::levelDbToGain(0.0f), gainInf = Params::levelDbToGain(Params::levelMinDb);
        const float attMid = att->convertFrom0to1(0.5f), relMid = rel->convertFrom0to1(0.5f);
        int hints = 0;
        for (auto* p : proc.getParameters()) hints += p->getVersionHint() == 2 ? 1 : 0;
        std::printf("params: 0 dB at %.4f of travel; bottom shows \"%s\"; \"-inf\" parses to %.1f dB; gain(0 dB)=%.9g, "
                    "gain(-inf)=%g; attack mid %.3f ms, release mid %.1f ms; %d parameters with version hint 2\n",
                    pos0dB, bottomText.toRawUTF8(), parsedInf, gain0, gainInf, attMid, relMid, hints);
        bool ok = std::abs(pos0dB - 0.75f) < 0.005f && bottomText == "-inf dB" && juce::exactlyEqual(parsedInf, Params::levelMinDb)
                  && juce::exactlyEqual(gain0, 1.0f) && juce::exactlyEqual(gainInf, 0.0f)
                  && std::abs(attMid - std::sqrt(0.1f * 100.0f)) < 0.01f && std::abs(relMid - std::sqrt(10.0f * 2000.0f)) < 0.1f
                  && hints == 8;
        if (!ok) { std::printf("  FAIL: a v1.1 parameter convention does not hold\n"); ++failures; }
    }

    // --- T1. Defaults are bit-identical to 1.0: crossvp::Engine run directly, one engine per channel ---
    const Signal t1sig = makeNoise(60000, 21, 22);
    Stereo t1IdentityRef;
    for (int presetIdx : {0, 2}) {
        SpectralMorphAudioProcessor proc;
        proc.setCurrentProgram(presetIdx);
        proc.prepareToPlay(sr, blockSize);
        auto out = runSignal(proc, t1sig, blockSize);
        auto ref = runEngineDirect(proc, t1sig, blockSize);
        if (presetIdx == 0) t1IdentityRef = ref;
        bool same = bitEqual(out.l, ref.l) && bitEqual(out.r, ref.r);
        double rms = 0;
        for (float v : out.l) rms += (double) v * v;
        rms = 10.0 * std::log10(rms / (double) out.l.size() + 1e-30);
        std::printf("T1 defaults, preset %d: %s vs crossvp::Engine direct (%zu samples x 2 ch, output %.1f dB RMS)\n",
                    presetIdx + 1, same ? "memcmp-equal" : "DIFFERENT", out.l.size(), rms);
        if (!same) { std::printf("  FAIL: default settings are not bit-identical to 1.0\n"); ++failures; }
    }

    // --- T7. Loading a 1.0 session: state with only the 1.0 parameters, into an instance whose new
    //         parameters were changed first. New parameters must come back at their defaults. ---
    {
        SpectralMorphAudioProcessor proc;
        setParam(proc, Params::wetLevelId, -10.0f);
        setParam(proc, Params::dryMainLevelId, 0.0f);
        setParam(proc, Params::drySidechainLevelId, -3.0f);
        setParam(proc, Params::dryMainShapeId, 1.0f);
        setParam(proc, Params::drySidechainShapeId, 1.0f);
        setParam(proc, Params::envAttackId, 50.0f);
        setParam(proc, Params::envReleaseId, 500.0f);
        setParam(proc, Params::envLinkId, 70.0f);
        juce::XmlElement xml("PARAMS");
        const std::pair<const char*, double> v10[] = {
            {Params::ampLeftId, 1.0}, {Params::freqLeftId, 1.0}, {Params::ampRightId, 0.0}, {Params::freqRightId, 0.0},
            {Params::qFactorId, 0.0}, {Params::qExponentId, 0.5}, {Params::phaseSyncId, 0.5},
            {Params::transientsId, 0.0}, {Params::ampBalanceId, 0.0}, {Params::freqBalanceId, 0.0},
            {Params::windowSizeId, 2.0}, {Params::fftOverId, 0.0}, {Params::overlapId, 2.0}};
        for (auto [id, v] : v10) {
            auto* e = xml.createNewChildElement("PARAM");
            e->setAttribute("id", id);
            e->setAttribute("value", v);
        }
        juce::MemoryBlock state;
        juce::AudioProcessor::copyXmlToBinary(xml, state);
        proc.setStateInformation(state.getData(), (int) state.getSize());
        bool allDefault = true;
        for (const char* id : {Params::wetLevelId, Params::dryMainLevelId, Params::drySidechainLevelId,
                               Params::dryMainShapeId, Params::drySidechainShapeId, Params::envAttackId,
                               Params::envReleaseId, Params::envLinkId}) {
            auto* p = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts.getParameter(id));
            float want = p->convertFrom0to1(p->getDefaultValue());
            float got = rawParam(proc, id);
            if (!juce::exactlyEqual(want, got)) {
                std::printf("  T7: %s = %g after loading a 1.0 state, default is %g\n", id, got, want);
                allDefault = false;
            }
        }
        proc.prepareToPlay(sr, blockSize);
        auto out = runSignal(proc, t1sig, blockSize);
        bool same = bitEqual(out.l, t1IdentityRef.l) && bitEqual(out.r, t1IdentityRef.r);
        std::printf("T7 1.0 session load: new parameters %s; output %s T1 reference\n",
                    allDefault ? "all at defaults" : "NOT at defaults", same ? "memcmp-equal to" : "DIFFERENT from");
        if (!allDefault || !same) { std::printf("  FAIL: 1.0 session did not load as 1.0\n"); ++failures; }
    }

    // --- T5. Engine transition (window 1024 -> 8192, overlap 8): (a) wet identity, (b) dry main ---
    {
        auto a = runTransition(sr, 0.0f, Params::levelMinDb, false);
        auto b = runTransition(sr, Params::levelMinDb, 0.0f, false);
        printTransition("(a) wet 0 dB identity, dry -inf", a);
        printTransition("(b) wet -inf, dry main 0 dB   ", b);
        // With the identity preset, (a) is the delayed input through the engines and (b) the delayed input through
        // the dry taps: if both cross over in step, the two outputs match through the whole transition.
        const size_t from = (size_t) a.latBefore, to = a.out.l.size();
        const double abRes = std::max(residualDb(a.out.l, b.out.l, from, to), residualDb(a.out.r, b.out.r, from, to));
        std::printf("T5 (a) vs (b), whole run including the transition: residual %.1f dB\n", abRes);
        if (a.handoff != b.handoff) std::printf("  (note: handoffs at different samples, %zu vs %zu)\n", a.handoff, b.handoff);
        for (auto* r : {&a, &b}) {
            if (r->minSegRelDb < -4.0 || r->nonFinite || r->latAfter != 9216 || r->handoffs != 1) {
                std::printf("  FAIL: transition gap, non-finite output, wrong new latency, or not exactly one handoff\n");
                ++failures;
            }
        }
        // Informational (not in the spec's pass condition): the same with Transient Preservation on.
        auto at = runTransition(sr, 0.0f, Params::levelMinDb, true);
        auto bt = runTransition(sr, Params::levelMinDb, 0.0f, true);
        printTransition("(a, transients on, info)", at);
        printTransition("(b, transients on, info)", bt);
        if (at.latAfter != 10241 || bt.latAfter != 10241 || at.handoffs != 1 || bt.handoffs != 1 || at.nonFinite || bt.nonFinite) {
            std::printf("  FAIL: transients-on transition: wrong latency, not exactly one handoff, or non-finite output\n");
            ++failures;
        }
    }

    // --- Latency update of a destroyed processor must never reach anything (1.0 used callAsync([this])) ---
    {
        std::optional<SpectralMorphAudioProcessor> slot;
        slot.emplace();
        slot->prepareToPlay(sr, blockSize);
        setParam(*slot, Params::windowSizeId, (float) Params::windowSizeChoices.indexOf(8192));
        runSignal(*slot, makeNoise(512, 1, 2), blockSize);   // posts the reinit request
        juce::Thread::sleep(600);                              // the set is built and its latency update queued
        slot.reset();                                          // destroyed before the message loop runs
        slot.emplace();                                        // very likely at the same address
        setConfig(*slot, 1024, 8.0, true);
        slot->prepareToPlay(sr, blockSize);
        for (int i = 0; i < 30; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        const int lat = slot->getLatencySamples();
        std::printf("stale latency update: new instance reports %d after pumping (expect its own 1281)\n", lat);
        if (lat != 1281) { std::printf("  FAIL: a destroyed processor's latency update was delivered\n"); ++failures; }
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURE(S)\n", failures);
    return failures ? 1 : 0;
}
