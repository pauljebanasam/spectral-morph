// CPU benchmark for Phase 7 (spec.md section 6, acceptance criterion 8: "Logic CPU meter stays reasonable at
// window 8192 / overlap 8"). Not a pass/fail test (no single number is "the" right answer for a personal
// project), so it is not wired into ctest: it prints, for a matrix of configurations, the ratio of wall-clock
// processing time to audio time for a single mono crossvp::Engine (one of the two the plugin runs for a
// stereo track) at a realistic host block size. A ratio of 100% would mean the engine alone saturates one
// core; comfortably real-time means well under that, leaving headroom for the second channel, the host, and
// everything else running on the machine.
//
// Usage: cpu_bench [blockSize] [secondsPerConfig]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "crossvp/Engine.h"

namespace {

struct Config {
    int window, fftover;
    double overlap;
    bool transients;
};

double benchOne(const Config& cfg, int blockSize, double seconds, double sampleRate = 44100.0) {
    crossvp::Engine engine;
    engine.prepare({cfg.window, cfg.fftover, cfg.overlap, cfg.transients}, std::max(blockSize, 8192));
    crossvp::Params p;   // defaults (X=Y=1, x=y=q=0): the identity path still runs the full analysis/synthesis
    engine.setParams(p);

    const int totalSamples = (int) (seconds * sampleRate);
    std::vector<float> inL(totalSamples), inR(totalSamples), out(totalSamples);
    for (int i = 0; i < totalSamples; ++i) {
        inL[(size_t) i] = 0.2f * (float) std::sin(2.0 * M_PI * 440.0 * i / sampleRate);
        inR[(size_t) i] = 0.2f * (float) std::sin(2.0 * M_PI * 523.25 * i / sampleRate);
    }

    // warm-up (first-touch page faults, branch prediction, etc. should not count against the measurement)
    int warm = std::min(totalSamples, blockSize * 8);
    for (int pos = 0; pos < warm; pos += blockSize) {
        int n = std::min(blockSize, warm - pos);
        engine.process(inL.data() + pos, inR.data() + pos, out.data() + pos, n);
    }
    engine.reset();

    auto t0 = std::chrono::steady_clock::now();
    for (int pos = 0; pos < totalSamples; pos += blockSize) {
        int n = std::min(blockSize, totalSamples - pos);
        engine.process(inL.data() + pos, inR.data() + pos, out.data() + pos, n);
    }
    auto t1 = std::chrono::steady_clock::now();

    double wallSeconds = std::chrono::duration<double>(t1 - t0).count();
    return 100.0 * wallSeconds / seconds;   // percent of real time, one mono engine
}

}  // namespace

int main(int argc, char** argv) {
    int blockSize = argc > 1 ? std::atoi(argv[1]) : 512;
    double seconds = argc > 2 ? std::atof(argv[2]) : 5.0;

    std::printf("Single mono crossvp::Engine, block size %d, %.1f s of audio per configuration.\n", blockSize, seconds);
    std::printf("%-12s %-10s %-10s %-10s %-14s\n", "window", "fftover", "overlap", "transients", "% of real time");
    std::printf("---------------------------------------------------------------\n");

    std::vector<Config> configs = {
        {512, 0, 4, false}, {1024, 0, 4, false}, {1024, 0, 8, false}, {1024, 0, 4, true},
        {2048, 0, 4, false}, {2048, 0, 8, false}, {4096, 0, 4, false}, {4096, 0, 8, false},
        {4096, 0, 8, true}, {8192, 0, 4, false}, {8192, 0, 8, false}, {8192, 0, 8, true},
        {8192, 1, 8, true},
        {8192, 3, 8, false},  // the A/B test settings: a 65536-point FFT, the largest the original accepts
        {8192, 3, 8, true},   // ... with transients, i.e. the heaviest the original can be run at
        {8192, 4, 8, false},  // a 131072-point FFT: the plugin allows it, the original refuses it (spec Q19)
        {8192, 4, 8, true},   // the worst case the menus allow at all
    };
    double worst = 0;
    Config worstCfg{};
    for (const auto& c : configs) {
        double pct = benchOne(c, blockSize, seconds);
        std::printf("%-12d %-10d %-10g %-10s %13.2f%%\n", c.window, c.fftover, c.overlap,
                    c.transients ? "on" : "off", pct);
        if (pct > worst) { worst = pct; worstCfg = c; }
    }
    std::printf("---------------------------------------------------------------\n");
    std::printf("Worst case: window %d, fftover %d, overlap %g, transients %s -> %.2f%% of real time "
                "(one mono engine; a stereo track runs two).\n",
                worstCfg.window, worstCfg.fftover, worstCfg.overlap, worstCfg.transients ? "on" : "off", worst);
    return 0;
}
