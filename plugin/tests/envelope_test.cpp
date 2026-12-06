// T3 of docs/features/dry-wet-envelope.md: unit tests for plugin/source/EnvelopeFollower.h. No JUCE dependency
// (the header has none, and this executable does not link it). The processor-level shape-off case of T3 is in
// processor_test.
//
// Time-constant convention under test (feature spec 4.1): tau is the time a step takes to cover 1 - 1/e ~ 63.2 %
// of the distance to its final value, so after tau * fs samples the attack (0 -> 1) reaches 0.632 and the release
// (1 -> 0) has fallen to 0.368, i.e. covered 0.632 of the way. The pass tolerance is +-0.002 (feature spec T3);
// tau * fs is rounded to whole samples, so the cases below use tau * fs >= 40 samples, where rounding moves the
// result by < 0.002. The exact discrete relation e[N] = 1 - a^N is checked separately at every tau, including the
// 0.1 ms minimum, where tau * fs is only a few samples.
#include <cmath>
#include <cstdio>
#include <random>

#include "../source/EnvelopeFollower.h"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("  FAIL: %s\n", what);
        ++failures;
    }
}

}  // namespace

int main() {
    const double rates[] = {44100.0, 48000.0, 96000.0};

    // --- Step response: attack branch (0 -> 1) ---
    std::printf("attack step 0 -> 1: e after round(tau * fs) samples (want 0.632 +- 0.002)\n");
    for (double fs : rates) {
        for (double tauMs : {1.0, 5.0, 20.0, 100.0}) {
            sm::EnvelopeFollower f;
            f.setTimes(tauMs * 1e-3, 0.150, fs);
            const long n = std::lround(tauMs * 1e-3 * fs);
            double e = 0;
            for (long i = 0; i < n; ++i) e = f.process(1.0);
            std::printf("  fs %6.0f  tau %6.1f ms  N %5ld  e = %.4f\n", fs, tauMs, n, e);
            check(std::abs(e - 0.632) <= 0.002, "attack step response");
        }
    }

    // --- Step response: release branch (1 -> 0), starting from a settled envelope of 1 ---
    std::printf("release step 1 -> 0: fraction covered after round(tau * fs) samples (want 0.632 +- 0.002)\n");
    for (double fs : rates) {
        for (double tauMs : {10.0, 150.0, 500.0, 2000.0}) {
            sm::EnvelopeFollower f;
            f.setTimes(0.005, tauMs * 1e-3, fs);
            f.reset(1.0);
            const long n = std::lround(tauMs * 1e-3 * fs);
            double e = 1;
            for (long i = 0; i < n; ++i) e = f.process(0.0);
            std::printf("  fs %6.0f  tau %6.1f ms  N %6ld  1 - e = %.4f\n", fs, tauMs, n, 1.0 - e);
            check(std::abs((1.0 - e) - 0.632) <= 0.002, "release step response");
        }
    }

    // --- Exact discrete form, including the 0.1 ms minimum attack ---
    {
        double worst = 0;
        for (double fs : rates) {
            for (double tauMs : {0.1, 0.3, 1.0, 100.0}) {
                sm::EnvelopeFollower f;
                f.setTimes(tauMs * 1e-3, 0.010, fs);
                const double a = sm::EnvelopeFollower::coefficient(tauMs * 1e-3, fs);
                double e = 0;
                for (int i = 1; i <= 64; ++i) {
                    e = f.process(1.0);
                    worst = std::max(worst, std::abs(e - (1.0 - std::pow(a, i))));
                }
            }
        }
        std::printf("discrete form e[N] = 1 - aA^N over 64 samples, all tau incl. 0.1 ms: max error %.2e\n", worst);
        check(worst < 1e-12, "discrete attack form");
    }

    // --- Attack and release act independently ---
    {
        sm::EnvelopeFollower a, b;
        a.setTimes(0.005, 0.010, 48000.0);
        b.setTimes(0.005, 2.000, 48000.0);   // same attack, very different release
        double ea = 0, eb = 0;
        for (int i = 0; i < 2000; ++i) { ea = a.process(1.0); eb = b.process(1.0); }
        std::printf("rising input with release 10 ms vs 2000 ms: e = %.17g vs %.17g\n", ea, eb);
        check(ea == eb, "release setting changed a rising envelope");
    }

    // --- Input amplitude 4.0 gives G = 1 (the cap) ---
    {
        sm::StereoEnvelope env;
        env.setTimes(0.001, 0.150, 44100.0);
        float w[2] = {4.0f, -4.0f}, G[2] = {};
        for (int i = 0; i < 4410; ++i) env.process(w, 2, 0.0, G);
        std::printf("amplitude 4.0: e = %.4f / %.4f, G = %.9g / %.9g (want exactly 1)\n", env.envelope(0),
                    env.envelope(1), G[0], G[1]);
        check(G[0] == 1.0f && G[1] == 1.0f, "gain cap at 1");
    }

    // --- Link 0 %: drive L only; e_R and G_R stay exactly 0 ---
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);
    {
        sm::StereoEnvelope env;
        env.setTimes(0.005, 0.150, 44100.0);
        float G[2] = {};
        bool rZero = true;
        double maxL = 0;
        for (int i = 0; i < 44100; ++i) {
            float w[2] = {u(rng), 0.0f};
            env.process(w, 2, 0.0, G);
            rZero = rZero && env.envelope(1) == 0.0 && G[1] == 0.0f;
            maxL = std::max(maxL, (double) G[0]);
        }
        std::printf("link 0 %%, L driven only: max G_L = %.4f, e_R and G_R exactly 0 throughout: %s\n", maxL,
                    rZero ? "yes" : "NO");
        check(rZero && maxL > 0.1, "link 0 % keeps the channels separate");
    }

    // --- Link 100 %: both channels equal min(max(e_L, e_R), 1); Link 50 % is the midpoint ---
    {
        sm::StereoEnvelope env;
        env.setTimes(0.005, 0.150, 44100.0);
        float G[2] = {}, Gh[2] = {};
        bool equal = true, isMax = true, half = true;
        for (int i = 0; i < 44100; ++i) {
            float w[2] = {u(rng), 0.4f * u(rng)};
            env.process(w, 2, 1.0, G);
            const double eL = env.envelope(0), eR = env.envelope(1);
            env.gainsFor(2, 0.5, Gh);
            equal = equal && G[0] == G[1];
            isMax = isMax && G[0] == (float) std::min(std::max(eL, eR), 1.0);
            const double mx = std::max(eL, eR);
            half = half && Gh[0] == (float) std::min(0.5 * eL + 0.5 * mx, 1.0) && Gh[1] == (float) std::min(0.5 * eR + 0.5 * mx, 1.0);
        }
        std::printf("link 100 %%: G_L == G_R exactly: %s; == min(max(e_L, e_R), 1): %s; link 50 %% midpoint: %s\n",
                    equal ? "yes" : "NO", isMax ? "yes" : "NO", half ? "yes" : "NO");
        check(equal && isMax && half, "link 100 % / 50 %");
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURE(S)\n", failures);
    return failures ? 1 : 0;
}
