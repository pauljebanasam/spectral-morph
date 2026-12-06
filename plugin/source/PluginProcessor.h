// AU wrapper around the crossvp engine (spec.md section 5).
//
// Buses: main stereo/mono in -> matching out, plus a "Sidechain" input bus (spec 3.1: left stream = main bus,
// right stream = sidechain bus). Stereo is run as two independent mono engines (one per channel), each fed
// (main channel, sidechain channel) [spec 3.1].
//
// Window size / FFT oversampling / overlap are not automatable (spec 3.2) and changing any of them, or the
// transients switch, re-initialises the engine; that work happens on a background thread and is crossfaded
// into the audio path so that processBlock() itself never allocates, locks, or blocks (spec 5, "DSP thread").
#pragma once

#include <array>
#include <atomic>
#include <memory>

#include <crossvp/Engine.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "EnvelopeFollower.h"
#include "Params.h"
#include "Presets.h"

class SpectralMorphAudioProcessor : public juce::AudioProcessor,
                                  private juce::Thread,
                                  private juce::AsyncUpdater,
                                  private juce::AudioProcessorValueTreeState::Listener {
public:
    SpectralMorphAudioProcessor();
    ~SpectralMorphAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    // Latency-compensated bypass (feature spec section 7). JUCE 8.0.17's AU wrapper calls this when the host sets
    // kAudioUnitProperty_BypassEffect and getBypassParameter() is nullptr (juce_audio_plugin_client_AU_1.mm,
    // processBlock()), so the plugin declares no bypass parameter. Output = the dry main signal delayed by
    // exactly L; the engines, the dry ring and the follower keep running, so un-bypassing is seamless.
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // A plain literal rather than the JucePlugin_Name macro: that macro is only defined inside targets that
    // juce_add_plugin() generates (AU/Standalone), so depending on it here would stop this header from being
    // usable from a plain unit-test executable (tests/processor_test.cpp). Must match CMakeLists.txt PRODUCT_NAME.
    const juce::String getName() const override { return "Spectral Morph"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // The 8 supervp.cross~ help-patch presets (spec 3.3), exposed as AU factory presets: Logic's own plugin
    // header preset menu lists and recalls them via this, with no extra UI needed (also used by PluginEditor's
    // own preset combo box for the Standalone app, where Logic's header is absent).
    int getNumPrograms() override { return (int) Presets::kPresets.size(); }
    int getCurrentProgram() override { return currentProgram_; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts{*this, nullptr, "PARAMS", Params::createParameterLayout()};

    // Number of engine-set handoffs picked up since construction (diagnostic, read by processor_test to check
    // that one settings change causes exactly one re-initialisation).
    int getNumEngineHandoffs() const { return handoffCount_.load(); }

private:
    // One crossvp::Engine per audio channel (1 for mono, 2 for stereo), prepared for one Config.
    struct EngineChannelSet {
        std::array<std::unique_ptr<crossvp::Engine>, 2> engines;
        int numChannels = 0;
        crossvp::Config config;
        // The set's input->output delay, read once from engines[0]->latency() in buildEngineSet() (every channel
        // asserted equal). The dry taps read the ring at exactly this delay and nowhere else; it is never
        // recomputed from the formula in the plugin (feature spec 5.2, item 1).
        int latency = 0;
    };

    std::unique_ptr<EngineChannelSet> buildEngineSet(const crossvp::Config& cfg, int numChannels, int maxBlock) const;
    crossvp::Config configFromParams() const;
    crossvp::Params liveParams() const;
    int computeLatency(const crossvp::Config& cfg) const;
    void pushLiveParams(EngineChannelSet& set) const;

    // Background re-initialisation thread (juce::Thread base). Builds a new EngineChannelSet off the audio
    // thread whenever the window/fftover/overlap/transients parameters change, then hands it to the audio
    // thread for a short crossfade. See the class comment above and PROVENANCE.md ("Model/engine: ...").
    void run() override;

    // Posts a new set's latency to the host on the message thread (juce::AsyncUpdater). Replaces 1.0's
    // MessageManager::callAsync([this, ...]), which could run after the processor had been destroyed; a pending
    // async update is cancelled when the processor is destroyed. Same timing as 1.0: posted at handoff.
    void handleAsyncUpdate() override;
    std::atomic<int> pendingLatency_{0};

    // AudioProcessorValueTreeState::Listener: one-way push-through for the Amp/Freq Balance macros (spec 3.2)
    // into ampLeft/ampRight and freqLeft/freqRight. Does not read back from those four, so there is no
    // feedback loop (PROVENANCE.md). May run on the audio thread if the host automates these; see the .cpp.
    void parameterChanged(const juce::String& parameterID, float newValue) override;

    // The audio callback. processBlock() (and, from v1.1, processBlockBypassed()) both land here; the host block
    // is processed in chunks of at most maxBlockSize_ so every buffer allocated in prepareToPlay() always
    // suffices, whatever block size the host passes (docs/features/dry-wet-envelope.md section 8).
    void processInternal(juce::AudioBuffer<float>& buffer, bool bypassed);
    void processChunk(const juce::AudioBuffer<float>& mainIn, const juce::AudioBuffer<float>& scBus,
                      juce::AudioBuffer<float>& mainOut, int numCh, int start, int n, bool bypassed);
    // Hands a finished engine set to the background thread for deletion. If every garbage slot is full it is
    // parked in retiredPending_ and retried on the next chunk, so the audio thread never frees memory.
    void retireEngineSet(EngineChannelSet* old);
    void flushRetiredPending();

    // v1.1 output mixer (feature spec sections 2-5, 8). Reads the parameters once per chunk.
    using Smoother = juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>;
    enum class GainMode { zero, unity, constant, ramp };   // per chunk: lets exact 0 and 1 skip the arithmetic
    static GainMode modeOf(const Smoother& s);
    void updateMixTargets();
    void writeDryRing(int lane, const float* src, int n);
    // Writes the chunk's output: wet (from wetBuffer_) and dry taps through the faders. `fading` selects the
    // two-tap dry blend with the per-sample transition gain in fadeGain_.
    void mixChunk(juce::AudioBuffer<float>& mainOut, int numCh, int start, int n, bool fading, int latFrom, int latTo,
                  bool bypassed);

    int currentProgram_ = 0;

    static constexpr int kGarbageSlots = 4;

    std::atomic<EngineChannelSet*> current_{nullptr};
    std::atomic<EngineChannelSet*> incoming_{nullptr};
    std::array<std::atomic<EngineChannelSet*>, kGarbageSlots> garbage_{};

    juce::SpinLock requestLock_;
    crossvp::Config requestedConfig_{};
    std::atomic<bool> requestDirty_{false};
    // Audio-thread only: the config most recently posted to the background thread (or built in prepareToPlay).
    // A request is posted only when the parameters differ from it. 1.0 compared against current_, which only
    // changes when a transition ends, so it kept re-posting during the build and the fade and every change
    // re-initialised the engine twice (measured 2026-12-05, PROVENANCE.md).
    crossvp::Config lastRequestedConfig_{};

    int maxBlockSize_ = 512;
    int numChannels_ = 2;
    double sampleRate_ = 44100.0;

    // Audio-thread-only transition state (never touched by the background thread). isFading_ covers the warm-up
    // and the fade together (feature spec 6.2): the new set runs alongside the old one for fadeWarmup_ =
    // L_new + window_new samples while the old one is still heard, then g ramps 0 -> 1 over crossfadeLength_.
    bool isFading_ = false;
    EngineChannelSet* fadeFrom_ = nullptr;
    EngineChannelSet* fadeTo_ = nullptr;
    int crossfadeLength_ = 0;
    int fadeWarmup_ = 0;
    long long fadeElapsed_ = 0;   // samples since the new set was picked up
    std::atomic<int> handoffCount_{0};

    EngineChannelSet* retiredPending_ = nullptr;   // audio-thread only; see retireEngineSet()

    // All allocated in prepareToPlay(), numChannels_ x maxBlockSize_ (never resized on the audio thread).
    juce::AudioBuffer<float> inputCopy_;
    juce::AudioBuffer<float> wetBuffer_;   // engine output after the transition blend, before the Wet fader
    juce::AudioBuffer<float> fadeFromBuffer_, fadeToBuffer_;
    juce::AudioBuffer<float> fadeGain_;    // 1 x maxBlockSize_: the transition gain g per sample of the chunk
    juce::AudioBuffer<float> silentSidechain_;

    // One shared dry delay line, owned here rather than by an engine set so it never restarts at a reinit
    // (feature spec 5.2, item 2). Lanes: 0/1 = main L/R, 2/3 = filtered sidechain L/R. Capacity is a power of
    // two >= 2 * 8192 + maxBlockSize_ (item 3). Each chunk is written before any tap is read (item 4).
    static constexpr int kDryLanes = 4;
    juce::AudioBuffer<float> dryRing_;
    int ringCapacity_ = 0;
    int ringMask_ = 0;
    int ringPos_ = 0;   // ring index of the first sample of the current chunk

    Smoother wetGain_, dryMainGain_, drySidechainGain_;   // linear gain, 20 ms linear ramps
    Smoother shapeMain_, shapeSidechain_;                 // shape amount s, 0 <-> 1 over 10 ms (feature spec 4.4)
    Smoother link_;                                       // k = envLink / 100, 20 ms linear ramp
    Smoother bypass_;                                     // b: 0 = processed, 1 = bypassed; 20 ms linear ramp
    bool bypassSnapPending_ = true;   // the first callback after prepareToPlay sets b directly, without a ramp

    // Envelope follower on the wet signal (before its fader), per output channel (feature spec 4.1). Never
    // reset at an engine re-initialisation, so the envelope stays continuous through a window change.
    sm::StereoEnvelope envelope_;
    float attackMs_ = -1.0f, releaseMs_ = -1.0f;   // last values applied; coefficients recomputed on change

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpectralMorphAudioProcessor)
};
