// Golden-file test: runs the engine on the inputs of each case in model/golden with varying block sizes and
// compares its output with the Python model's render (model/golden/<case>.wav, aligned to the engine latency).
// Usage: golden_test <golden dir> [case ...]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "crossvp/Engine.h"
#include "wav.h"

namespace {

// tiny flat-JSON reader for the parameter files written by model/evaluate.py
std::map<std::string, double> readJson(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    std::map<std::string, double> m;
    size_t pos = 0;
    while ((pos = s.find('"', pos)) != std::string::npos) {
        size_t end = s.find('"', pos + 1);
        std::string key = s.substr(pos + 1, end - pos - 1);
        size_t colon = s.find(':', end);
        m[key] = std::atof(s.c_str() + colon + 1);
        pos = end + 1;
    }
    return m;
}

double residualDb(const std::vector<float>& ref, const std::vector<float>& test, size_t a, size_t b) {
    double num = 0, den = 0;
    for (size_t i = a; i < b && i < ref.size() && i < test.size(); ++i) {
        double d = ref[i] - test[i];
        num += d * d;
        den += double(ref[i]) * ref[i];
    }
    return 10.0 * std::log10((num + 1e-30) / (den + 1e-30));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: golden_test <golden dir> [case ...]\n");
        return 2;
    }
    std::string dir = argv[1];
    std::vector<std::string> cases;
    for (int i = 2; i < argc; ++i) cases.push_back(argv[i]);
    if (cases.empty()) {
        DIR* d = opendir(dir.c_str());
        if (!d) { std::fprintf(stderr, "cannot read %s\n", dir.c_str()); return 2; }
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            if (n.size() > 5 && n.substr(n.size() - 5) == ".json") cases.push_back(n.substr(0, n.size() - 5));
        }
        closedir(d);
        std::sort(cases.begin(), cases.end());
    }
    const double threshold = -90.0;
    int failures = 0;
    std::printf("%-14s %-22s %10s %10s\n", "case", "config", "resid(dB)", "latency");
    for (const auto& id : cases) {
        auto j = readJson(dir + "/" + id + ".json");
        Wav in = readWav(dir + "/" + id + "_in.wav");
        Wav gold = readWav(dir + "/" + id + ".wav");
        crossvp::Config cfg;
        cfg.window = static_cast<int>(j["window"]);
        cfg.fftover = static_cast<int>(j["fftover"]);
        cfg.overlap = j["overlap"];
        cfg.transients = j["transients"] > 0.5;
        crossvp::Params p;
        p.X = j["X"]; p.Y = j["Y"]; p.x = j["x"]; p.y = j["y"]; p.q = j["q"]; p.e = j["e"]; p.phasesync = j["phasesync"];
        crossvp::Engine eng;
        const int maxBlock = 512;
        eng.prepare(cfg, maxBlock);
        eng.setParams(p);
        if (eng.latency() != static_cast<int>(j["latency"]))
            std::printf("  latency mismatch: engine %d, model %d\n", eng.latency(), static_cast<int>(j["latency"]));
        size_t n = in.frames();
        std::vector<float> L(n), R(n), out(n);
        for (size_t i = 0; i < n; ++i) { L[i] = in.data[2 * i]; R[i] = in.data[2 * i + 1]; }
        // pseudo-random block sizes in [1, maxBlock] to prove blocking independence
        uint32_t rng = 12345;
        size_t pos = 0;
        while (pos < n) {
            rng = rng * 1664525u + 1013904223u;
            int blk = 1 + static_cast<int>((rng >> 8) % maxBlock);
            if (pos + blk > n) blk = static_cast<int>(n - pos);
            eng.process(L.data() + pos, R.data() + pos, out.data() + pos, blk);
            pos += blk;
        }
        size_t a = static_cast<size_t>(0.45 * in.sampleRate), b = static_cast<size_t>(3.2 * in.sampleRate);
        double res = residualDb(gold.data, out, a, b);
        bool ok = res <= threshold;
        if (!ok) ++failures;
        char cfgs[64];
        std::snprintf(cfgs, sizeof cfgs, "%d/%d/%g%s", cfg.window, cfg.fftover, cfg.overlap, cfg.transients ? " tr" : "");
        std::printf("%-14s %-22s %10.1f %10d %s\n", id.c_str(), cfgs, res, eng.latency(), ok ? "" : "FAIL");
    }
    std::printf("%d of %zu cases above %.0f dB\n", failures, cases.size(), threshold);
    return failures ? 1 : 0;
}
