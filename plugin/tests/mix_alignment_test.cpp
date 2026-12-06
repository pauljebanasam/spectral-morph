// T2 of docs/features/dry-wet-envelope.md: the dry/wet alignment matrix. Every window x every overlap x
// transients off/on at fftover 0, preset 1 against dry main and preset 2 against dry sidechain. Instance A: wet at
// 0 dB, both dry at -inf. Instance B: wet at -inf, the dry signal at 0 dB. Compared over the region after 2 * L.
// Pass: residual <= -200 dB, or (where transients make the identity inexact) the cross-correlation peak at lag 0
// within +-2 * window. Any non-zero lag means the engine's reported latency is wrong at that setting: stop and
// report it, never compensate (feature spec 5.2, item 6). Split out of processor_test because it takes ~2 minutes
// (feature spec section 10).
#include <chrono>
#include <string>

#include "test_helpers.h"

using namespace testutil;

namespace {

// T2: alignment matrix (feature spec section 10). Returns the number of failures; sets *lagFound if any
// configuration showed a non-zero cross-correlation lag (which must stop the work, spec 5.2 item 6).
int testAlignmentMatrix(double sr, bool* lagFound) {
    int failures = 0;
    *lagFound = false;
    const int maxWindow = Params::windowSizeChoices.getLast();
    // Long enough for the largest config: 2 * L + 4 * window (correlation margin) + 16384 measured samples.
    const Signal sig = makeNoise((size_t) (2 * 11948 + 4 * maxWindow + 16384), 31, 32);
    struct Pass { int preset; const char* drySide; const char* dryId; };
    const Pass passes[] = {{0, "dry main", Params::dryMainLevelId}, {1, "dry sidechain", Params::drySidechainLevelId}};
    double worstExact = -1000.0;
    for (const auto& pass : passes) {
        for (bool tr : {false, true}) {
            std::printf("  T2 preset %d vs %s, transients %s: residual dB (rows: window; cols: overlap)\n",
                        pass.preset + 1, pass.drySide, tr ? "on" : "off");
            std::printf("    %6s", "");
            for (double ov : Params::overlapChoices) std::printf(" %7.1f", ov);
            std::printf("\n");
            for (int w : Params::windowSizeChoices) {
                std::printf("    %6d", w);
                std::string lagNotes;
                for (double ov : Params::overlapChoices) {
                    SpectralMorphAudioProcessor a, b;
                    for (auto* proc : {&a, &b}) {
                        proc->setCurrentProgram(pass.preset);
                        setConfig(*proc, w, ov, tr);
                    }
                    setParam(b, Params::wetLevelId, Params::levelMinDb);
                    setParam(b, pass.dryId, 0.0f);
                    a.prepareToPlay(sr, 512);
                    b.prepareToPlay(sr, 512);
                    const int L = a.getLatencySamples();
                    const size_t len = (size_t) (2 * L + 4 * w + 16384);
                    Signal s;
                    for (int c = 0; c < 4; ++c) s.ch[c].assign(sig.ch[c].begin(), sig.ch[c].begin() + (long) len);
                    auto oa = runSignal(a, s, 512);
                    auto ob = runSignal(b, s, 512);
                    const size_t from = (size_t) (2 * L);
                    double res = std::max(residualRange(oa.l, ob.l, from, len), residualRange(oa.r, ob.r, from, len));
                    std::printf(" %7.1f", res);
                    if (res <= -200.0) {
                        worstExact = std::max(worstExact, res);
                        continue;
                    }
                    // Not exact: the alignment must still be exact, i.e. the correlation peak at lag 0.
                    const size_t c0 = from + (size_t) (2 * w), c1 = len - (size_t) (2 * w);
                    double peakL = 0, peakR = 0;
                    int lagL = xcorrPeakLag(oa.l, ob.l, c0, c1, 2 * w, &peakL);
                    int lagR = xcorrPeakLag(oa.r, ob.r, c0, c1, 2 * w, &peakR);
                    char note[160];
                    std::snprintf(note, sizeof note, "      [%g: residual %.1f dB, xcorr peak lag L %d (r=%.4f), R %d (r=%.4f)]\n",
                                  ov, res, lagL, peakL, lagR, peakR);
                    lagNotes += note;
                    if (lagL != 0 || lagR != 0) { *lagFound = true; ++failures; }
                }
                std::printf("\n%s", lagNotes.c_str());
            }
        }
    }
    std::printf("  T2 worst residual among exact configurations: %.1f dB\n", worstExact);
    return failures;
}

}  // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI juceInit;
    auto t0 = std::chrono::steady_clock::now();
    bool lagFound = false;
    int failures = testAlignmentMatrix(44100.0, &lagFound);
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("T2 alignment matrix: %d failure(s), %s, %.1f s\n", failures,
                lagFound ? "NON-ZERO LAG FOUND (stop and report, spec 5.2 item 6)" : "no non-zero lag", secs);
    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURE(S)\n", failures);
    return failures ? 1 : 0;
}
