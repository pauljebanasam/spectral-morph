// Minimal float32 WAV reader for the golden tests (libsndfile "FLOAT" files: RIFF/WAVE, fmt tag 3 or extensible).
#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

struct Wav {
    int channels = 0;
    int sampleRate = 0;
    std::vector<float> data;   // interleaved
    size_t frames() const { return channels ? data.size() / channels : 0; }
};

inline Wav readWav(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        throw std::runtime_error("not a WAV file: " + path);
    Wav w;
    int format = 0, bits = 0;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        char id[5] = {0};
        std::memcpy(id, bytes.data() + pos, 4);
        uint32_t size;
        std::memcpy(&size, bytes.data() + pos + 4, 4);
        size_t body = pos + 8;
        if (std::strcmp(id, "fmt ") == 0) {
            uint16_t fmt, ch, bps;
            uint32_t sr;
            std::memcpy(&fmt, bytes.data() + body, 2);
            std::memcpy(&ch, bytes.data() + body + 2, 2);
            std::memcpy(&sr, bytes.data() + body + 4, 4);
            std::memcpy(&bps, bytes.data() + body + 14, 2);
            format = fmt;
            if (fmt == 0xFFFE && size >= 26) std::memcpy(&format, bytes.data() + body + 24, 2);
            w.channels = ch;
            w.sampleRate = static_cast<int>(sr);
            bits = bps;
        } else if (std::strcmp(id, "data") == 0) {
            if (format != 3 || bits != 32) throw std::runtime_error("expected float32 WAV: " + path);
            size_t n = size / 4;
            w.data.resize(n);
            std::memcpy(w.data.data(), bytes.data() + body, n * 4);
        }
        pos = body + size + (size & 1);
    }
    return w;
}
