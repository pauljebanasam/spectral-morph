// Offline renderer for Phase 7's ABX material (spec.md section 6, criterion 7): runs a WAV file through the
// exact same SpectralMorphAudioProcessor code path the AU ships, with no Logic/CoreAudio session needed, so the
// "plugin" half of an ABX pair can be produced without having to render it live in Logic. Paul still has to
// render the matching "original" half through the real supervp.cross~ in Max, and do the actual blind listen —
// see plugin/tools/README.md.
//
// Usage:
//   offline_render --main file.wav [--sidechain file.wav] --out file.wav
//                  [--preset 1-8] [--X v] [--Y v] [--x v] [--y v] [--q v] [--e v] [--phasesync v]
//                  [--window N] [--fftover N] [--overlap N] [--transients]
//                  [--wet-db v] [--dry-main-db v] [--dry-sc-db v]          (dB, each accepts -inf)
//                  [--shape-main] [--shape-sc] [--attack-ms v] [--release-ms v] [--link v]   (link 0-100)
// With no --preset/--X.../--window... given, defaults to preset 1 (identity) at 1024/0/4. The mixer defaults
// (wet 0 dB, both dry -inf, shaping off) reproduce 1.0 exactly (docs/features/dry-wet-envelope.md).
#include <cstdio>
#include <cstring>
#include <memory>

#include <juce_audio_formats/juce_audio_formats.h>

#include "../source/PluginProcessor.h"
#include "../source/Presets.h"

namespace {

bool getFlag(int argc, char** argv, const char* name) {
    for (int i = 1; i < argc; ++i) if (std::strcmp(argv[i], name) == 0) return true;
    return false;
}

const char* getArg(int argc, char** argv, const char* name) {
    for (int i = 1; i < argc - 1; ++i) if (std::strcmp(argv[i], name) == 0) return argv[i + 1];
    return nullptr;
}

void usage() {
    std::fprintf(stderr,
        "usage: offline_render --main file.wav [--sidechain file.wav] --out file.wav\n"
        "                      [--preset 1-8] [--X v] [--Y v] [--x v] [--y v] [--q v] [--e v] [--phasesync v]\n"
        "                      [--window N] [--fftover N] [--overlap N] [--transients]\n"
        "                      [--wet-db v] [--dry-main-db v] [--dry-sc-db v]   (dB, -72 to +6; each accepts -inf)\n"
        "                      [--shape-main] [--shape-sc] [--attack-ms v] [--release-ms v] [--link v]\n"
        "  mixer defaults: --wet-db 0, both dry -inf, shaping off (identical to 1.0);\n"
        "  --attack-ms 0.1-100 (default 5), --release-ms 10-2000 (default 150), --link 0-100 %% (default 0)\n");
}

std::unique_ptr<juce::AudioFormatReaderSource> openReader(juce::AudioFormatManager& fm, const juce::String& path,
                                                           std::unique_ptr<juce::AudioFormatReader>& readerOut) {
    readerOut.reset(fm.createReaderFor(juce::File(path)));
    if (readerOut == nullptr) return nullptr;
    return std::make_unique<juce::AudioFormatReaderSource>(readerOut.get(), false);
}

}  // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI juceInit;
    const char* mainPath = getArg(argc, argv, "--main");
    const char* scPath = getArg(argc, argv, "--sidechain");
    const char* outPath = getArg(argc, argv, "--out");
    if (!mainPath || !outPath) { usage(); return 2; }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> mainReader, scReader;
    std::unique_ptr<juce::AudioFormatReaderSource> mainSrc = openReader(fm, mainPath, mainReader);
    if (!mainSrc) { std::fprintf(stderr, "cannot read %s\n", mainPath); return 1; }
    std::unique_ptr<juce::AudioFormatReaderSource> scSrc;
    if (scPath) {
        scSrc = openReader(fm, scPath, scReader);
        if (!scSrc) { std::fprintf(stderr, "cannot read %s\n", scPath); return 1; }
    }

    const double sr = mainReader->sampleRate;
    const juce::int64 numSamples = mainReader->lengthInSamples;
    const int blockSize = 1024;

    // All parameters are set BEFORE prepareToPlay, so the engine is built once, directly for the requested
    // window/fftover/overlap/transients. Setting them afterwards would make prepareToPlay build the default
    // 1024/0/4 engine first and then spend the opening ~50 ms of the render crossfading into the real one.
    SpectralMorphAudioProcessor proc;

    if (const char* presetStr = getArg(argc, argv, "--preset")) {
        int idx = std::atoi(presetStr) - 1;
        if (idx < 0 || idx >= (int) Presets::kPresets.size()) { std::fprintf(stderr, "preset must be 1-8\n"); return 2; }
        proc.setCurrentProgram(idx);
    }
    auto setIfGiven = [&](const char* flag, const char* paramId) {
        if (const char* v = getArg(argc, argv, flag)) {
            auto* p = proc.apvts.getParameter(paramId);
            p->setValueNotifyingHost(p->convertTo0to1((float) std::atof(v)));
        }
    };
    setIfGiven("--X", Params::ampLeftId);
    setIfGiven("--Y", Params::freqLeftId);
    setIfGiven("--x", Params::ampRightId);
    setIfGiven("--y", Params::freqRightId);
    setIfGiven("--q", Params::qFactorId);
    setIfGiven("--e", Params::qExponentId);
    setIfGiven("--phasesync", Params::phaseSyncId);
    if (const char* v = getArg(argc, argv, "--window")) {
        auto* p = (juce::AudioParameterChoice*) proc.apvts.getParameter(Params::windowSizeId);
        int i = Params::windowSizeChoices.indexOf(std::atoi(v));
        if (i < 0) { std::fprintf(stderr, "unsupported window size %s\n", v); return 2; }
        p->setValueNotifyingHost(p->convertTo0to1((float) i));
    }
    if (const char* v = getArg(argc, argv, "--fftover")) {
        auto* p = (juce::AudioParameterChoice*) proc.apvts.getParameter(Params::fftOverId);
        p->setValueNotifyingHost(p->convertTo0to1((float) std::atoi(v)));
    }
    if (const char* v = getArg(argc, argv, "--overlap")) {
        auto* p = (juce::AudioParameterChoice*) proc.apvts.getParameter(Params::overlapId);
        int i = Params::overlapChoices.indexOf(std::atof(v));
        if (i < 0) { std::fprintf(stderr, "unsupported overlap %s\n", v); return 2; }
        p->setValueNotifyingHost(p->convertTo0to1((float) i));
    }
    if (getFlag(argc, argv, "--transients")) {
        auto* p = proc.apvts.getParameter(Params::transientsId);
        p->setValueNotifyingHost(1.0f);
    }
    // v1.1 mixer and envelope shaping. Levels accept "-inf"; values outside a parameter's range are an error
    // rather than silently clamped, so a typo cannot produce a misleading render.
    auto setLevel = [&](const char* flag, const char* paramId) {
        const char* v = getArg(argc, argv, flag);
        if (v == nullptr) return true;
        const juce::String t = juce::String(v).trim().toLowerCase();
        float dB = Params::levelMinDb;
        if (!t.startsWith("-inf")) {
            dB = t.getFloatValue();
            if (dB < Params::levelMinDb || dB > Params::levelMaxDb) {
                std::fprintf(stderr, "%s must be -inf or between %.0f and +%.0f dB\n", flag, Params::levelMinDb, Params::levelMaxDb);
                return false;
            }
        }
        auto* p = proc.apvts.getParameter(paramId);
        p->setValueNotifyingHost(p->convertTo0to1(dB));
        return true;
    };
    auto setRanged = [&](const char* flag, const char* paramId, float lo, float hi) {
        const char* v = getArg(argc, argv, flag);
        if (v == nullptr) return true;
        const float x = (float) std::atof(v);
        if (x < lo || x > hi) { std::fprintf(stderr, "%s must be between %g and %g\n", flag, lo, hi); return false; }
        auto* p = proc.apvts.getParameter(paramId);
        p->setValueNotifyingHost(p->convertTo0to1(x));
        return true;
    };
    if (!setLevel("--wet-db", Params::wetLevelId) || !setLevel("--dry-main-db", Params::dryMainLevelId)
        || !setLevel("--dry-sc-db", Params::drySidechainLevelId) || !setRanged("--attack-ms", Params::envAttackId, 0.1f, 100.0f)
        || !setRanged("--release-ms", Params::envReleaseId, 10.0f, 2000.0f) || !setRanged("--link", Params::envLinkId, 0.0f, 100.0f))
        return 2;
    if (getFlag(argc, argv, "--shape-main")) proc.apvts.getParameter(Params::dryMainShapeId)->setValueNotifyingHost(1.0f);
    if (getFlag(argc, argv, "--shape-sc")) proc.apvts.getParameter(Params::drySidechainShapeId)->setValueNotifyingHost(1.0f);
    proc.prepareToPlay(sr, blockSize);

    auto writerOptions = juce::AudioFormatWriterOptions{}.withSampleRate(sr).withNumChannels(2).withBitsPerSample(32)
                              .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    // Delete any existing file first: juce::FileOutputStream appends to a file that already exists, which
    // would concatenate a second WAV onto the first and leave an unreadable result.
    juce::File outFile(outPath);
    if (outFile.existsAsFile() && !outFile.deleteFile()) {
        std::fprintf(stderr, "cannot overwrite %s\n", outPath);
        return 1;
    }
    auto fileStream = std::make_unique<juce::FileOutputStream>(outFile);
    if (fileStream->failedToOpen()) { std::fprintf(stderr, "cannot open %s for writing\n", outPath); return 1; }
    std::unique_ptr<juce::OutputStream> outStream(std::move(fileStream));
    auto writer = juce::WavAudioFormat().createWriterFor(outStream, writerOptions);
    if (!writer) { std::fprintf(stderr, "cannot write %s\n", outPath); return 1; }

    const int mainChannels = (int) mainReader->numChannels;
    const int scChannels = scReader ? (int) scReader->numChannels : 1;
    juce::AudioBuffer<float> mainBuf(mainChannels, blockSize);
    juce::AudioBuffer<float> scBuf(scChannels, blockSize);
    juce::MidiBuffer midi;
    for (juce::int64 pos = 0; pos < numSamples; pos += blockSize) {
        int n = (int) std::min<juce::int64>(blockSize, numSamples - pos);
        mainReader->read(&mainBuf, 0, n, pos, true, true);
        if (scReader) scReader->read(&scBuf, 0, n, pos, true, true);

        juce::AudioBuffer<float> procBuf(4, blockSize);   // 2 main + 2 sidechain, matches isBusesLayoutSupported
        procBuf.clear();
        for (int ch = 0; ch < 2; ++ch) {
            int srcCh = std::min(ch, mainBuf.getNumChannels() - 1);
            procBuf.copyFrom(ch, 0, mainBuf, srcCh, 0, n);
            if (scReader) {
                int scCh = std::min(ch, scBuf.getNumChannels() - 1);
                procBuf.copyFrom(2 + ch, 0, scBuf, scCh, 0, n);
            }
        }
        if (n < blockSize) procBuf.setSize(4, n, true, false, true);
        proc.processBlock(procBuf, midi);
        writer->writeFromAudioSampleBuffer(procBuf, 0, n);
    }
    std::printf("Wrote %s (%lld samples at %.0f Hz, latency %d samples already included in the output timing)\n",
                outPath, (long long) numSamples, sr, proc.getLatencySamples());
    return 0;
}
