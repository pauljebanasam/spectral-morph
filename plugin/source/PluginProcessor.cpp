#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <utility>

#include "PluginEditor.h"

namespace {
constexpr int kMinMaxBlock = 8192;   // crossvp::Engine::prepare() needs maxBlock >= every process() call size
}

SpectralMorphAudioProcessor::SpectralMorphAudioProcessor()
    : AudioProcessor(BusesProperties()
                          .withInput("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput("Sidechain", juce::AudioChannelSet::stereo(), true)),
      juce::Thread("crossvp-reinit") {
    apvts.addParameterListener(Params::ampBalanceId, this);
    apvts.addParameterListener(Params::freqBalanceId, this);
    startThread(juce::Thread::Priority::low);
}

SpectralMorphAudioProcessor::~SpectralMorphAudioProcessor() {
    apvts.removeParameterListener(Params::ampBalanceId, this);
    apvts.removeParameterListener(Params::freqBalanceId, this);
    stopThread(2000);
    delete current_.load();
    delete incoming_.exchange(nullptr);
    for (auto& g : garbage_) delete g.exchange(nullptr);
    delete retiredPending_;
}

void SpectralMorphAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue) {
    // One-way macro push-through (spec 3.2): "Amp Balance" sets X=1-b, x=b; "Freq Balance" sets Y=1-b, y=b.
    // Deliberately synchronous (not deferred to the message thread): unlike a window-size change this does
    // not allocate, and these two knobs are moved by the UI or a preset recall, not host automation at
    // audio rate, so the small amount of host-notification work setValueNotifyingHost does is an acceptable
    // trade-off here (DECISION, PROVENANCE.md).
    const char *aId = nullptr, *bId = nullptr;
    if (parameterID == Params::ampBalanceId) { aId = Params::ampLeftId; bId = Params::ampRightId; }
    else if (parameterID == Params::freqBalanceId) { aId = Params::freqLeftId; bId = Params::freqRightId; }
    else return;
    auto* pa = apvts.getParameter(aId);
    auto* pb = apvts.getParameter(bId);
    pa->setValueNotifyingHost(pa->convertTo0to1(1.0f - newValue));
    pb->setValueNotifyingHost(pb->convertTo0to1(newValue));
}

void SpectralMorphAudioProcessor::setCurrentProgram(int index) {
    if (index < 0 || index >= (int) Presets::kPresets.size()) return;
    currentProgram_ = index;
    const auto& preset = Presets::kPresets[(size_t) index];
    // Presets set only the mixing coefficients and phasesync (spec 3.3); window/fftover/overlap/transients are
    // left as the user currently has them (DECISION, PROVENANCE.md), so recalling a preset never reinitialises
    // the engine. Set X/x and Y/y directly, not via the balance macros, so the balance knobs are left wherever
    // they were (a preset is not representable as a balance in general, e.g. presets 5-8 keep q != 0).
    for (auto [id, v] : std::initializer_list<std::pair<const char*, float>>{
             {Params::ampLeftId, preset.X}, {Params::freqLeftId, preset.Y}, {Params::ampRightId, preset.x},
             {Params::freqRightId, preset.y}, {Params::qFactorId, preset.q}, {Params::qExponentId, preset.e},
             {Params::phaseSyncId, preset.phaseSync}}) {
        auto* p = apvts.getParameter(id);
        p->setValueNotifyingHost(p->convertTo0to1(v));
    }
}

const juce::String SpectralMorphAudioProcessor::getProgramName(int index) {
    if (index < 0 || index >= (int) Presets::kPresets.size()) return {};
    return Presets::kPresets[(size_t) index].name;
}

crossvp::Config SpectralMorphAudioProcessor::configFromParams() const {
    crossvp::Config cfg;
    int wIdx = (int) apvts.getRawParameterValue(Params::windowSizeId)->load();
    wIdx = juce::jlimit(0, Params::windowSizeChoices.size() - 1, wIdx);
    cfg.window = Params::windowSizeChoices[wIdx];
    int foIdx = (int) apvts.getRawParameterValue(Params::fftOverId)->load();
    cfg.fftover = juce::jlimit(0, Params::fftOverChoices.size() - 1, foIdx);
    int ovIdx = (int) apvts.getRawParameterValue(Params::overlapId)->load();
    ovIdx = juce::jlimit(0, Params::overlapChoices.size() - 1, ovIdx);
    cfg.overlap = Params::overlapChoices[ovIdx];
    cfg.transients = apvts.getRawParameterValue(Params::transientsId)->load() > 0.5f;
    return cfg;
}

crossvp::Params SpectralMorphAudioProcessor::liveParams() const {
    crossvp::Params p;
    p.X = apvts.getRawParameterValue(Params::ampLeftId)->load();
    p.Y = apvts.getRawParameterValue(Params::freqLeftId)->load();
    p.x = apvts.getRawParameterValue(Params::ampRightId)->load();
    p.y = apvts.getRawParameterValue(Params::freqRightId)->load();
    p.q = apvts.getRawParameterValue(Params::qFactorId)->load();
    p.e = apvts.getRawParameterValue(Params::qExponentId)->load();
    p.phasesync = apvts.getRawParameterValue(Params::phaseSyncId)->load();
    return p;
}

std::unique_ptr<SpectralMorphAudioProcessor::EngineChannelSet> SpectralMorphAudioProcessor::buildEngineSet(
    const crossvp::Config& cfg, int numChannels, int maxBlock) const {
    auto set = std::make_unique<EngineChannelSet>();
    set->numChannels = numChannels;
    set->config = cfg;
    for (int ch = 0; ch < numChannels; ++ch) {
        set->engines[(size_t) ch] = std::make_unique<crossvp::Engine>();
        set->engines[(size_t) ch]->prepare(cfg, maxBlock);
        set->engines[(size_t) ch]->setParams(liveParams());
    }
    return set;
}

void SpectralMorphAudioProcessor::pushLiveParams(EngineChannelSet& set) const {
    auto p = liveParams();
    for (int ch = 0; ch < set.numChannels; ++ch) set.engines[(size_t) ch]->setParams(p);
}

int SpectralMorphAudioProcessor::computeLatency(const crossvp::Config& cfg) const {
    // One already-prepared engine tells us its own latency (spec 3.4); building a throwaway one here would
    // allocate, so this is only ever called from prepareToPlay/the background thread, never from processBlock.
    crossvp::Engine probe;
    probe.prepare(cfg, 64);
    return probe.latency();
}

void SpectralMorphAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    sampleRate_ = sampleRate;
    maxBlockSize_ = std::max(samplesPerBlock, kMinMaxBlock);
    numChannels_ = std::max(1, getMainBusNumInputChannels());

    inputCopy_.setSize(numChannels_, maxBlockSize_);
    fadeFromBuffer_.setSize(numChannels_, maxBlockSize_);
    fadeToBuffer_.setSize(numChannels_, maxBlockSize_);
    silentSidechain_.setSize(1, maxBlockSize_);
    silentSidechain_.clear();

    auto cfg = configFromParams();
    auto fresh = buildEngineSet(cfg, numChannels_, maxBlockSize_);
    setLatencySamples(fresh->engines[0]->latency());

    delete current_.exchange(fresh.release());
    delete incoming_.exchange(nullptr);
    for (auto& g : garbage_) delete g.exchange(nullptr);
    delete retiredPending_;
    retiredPending_ = nullptr;
    isFading_ = false;
    fadeFrom_ = fadeTo_ = nullptr;
    crossfadeLength_ = (int) std::round(0.05 * sampleRate_);   // ~50 ms (spec 3.2, "short engine crossfade")
    crossfadeRemaining_ = 0;
}

void SpectralMorphAudioProcessor::releaseResources() {}

bool SpectralMorphAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    // Fixed to stereo main in/out: auval fails ("mismatch between reported channel layouts and reported
    // numChannels") when the main bus's channel count varies (mono-or-stereo) alongside an aux/sidechain bus,
    // because JUCE's AU wrapper then cannot emit a single consistent AUChannelInfo/layout-tag list (observed
    // 2026-11-16; a known rough edge of JUCE's AU channel-capability negotiation with aux buses). Mono support
    // from spec.md 3.2 is deferred until that is resolved (PROVENANCE.md).
    auto mainIn = layouts.getChannelSet(true, 0);
    auto mainOut = layouts.getChannelSet(false, 0);
    if (mainIn != juce::AudioChannelSet::stereo() || mainOut != juce::AudioChannelSet::stereo()) return false;
    auto sc = layouts.getChannelSet(true, 1);
    if (!sc.isDisabled() && sc != juce::AudioChannelSet::stereo()) return false;
    return true;
}

void SpectralMorphAudioProcessor::run() {
    // Off the audio thread: waits for a window/fftover/overlap/transients change, builds a fully-prepared
    // EngineChannelSet (which allocates), then hands it to processBlock() via the incoming_ atomic for a
    // crossfade. Fully serialised: never starts a second build until the previous handoff was consumed.
    while (!threadShouldExit()) {
        wait(50);
        // Free whatever the audio thread retired since the last wake-up (never freed on the audio thread).
        for (auto& g : garbage_) delete g.exchange(nullptr);
        if (!requestDirty_.exchange(false)) continue;
        crossvp::Config cfg;
        {
            const juce::SpinLock::ScopedLockType lock(requestLock_);
            cfg = requestedConfig_;
        }
        auto fresh = buildEngineSet(cfg, numChannels_, maxBlockSize_);
        auto* raw = fresh.release();
        while (!threadShouldExit() && incoming_.load() != nullptr) wait(5);   // previous handoff not consumed yet
        if (threadShouldExit()) {
            delete raw;
            return;
        }
        incoming_.store(raw);
        juce::MessageManager::callAsync([this, lat = raw->engines[0]->latency()] { setLatencySamples(lat); });
    }
}

void SpectralMorphAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    processInternal(buffer);
}

void SpectralMorphAudioProcessor::processInternal(juce::AudioBuffer<float>& buffer) {
    juce::ScopedNoDenormals noDenormals;

    // Request a reinit if a window/fftover/overlap/transients parameter changed since the last block. This
    // only ever writes a small POD struct behind a try-lock, never blocks.
    auto cfg = configFromParams();
    if (auto* cur = current_.load(); cur == nullptr || !(cur->config == cfg)) {
        if (requestLock_.tryEnter()) {
            requestedConfig_ = cfg;
            requestDirty_.store(true);
            requestLock_.exit();
        }
    }

    const int numSamples = buffer.getNumSamples();
    auto mainIn = getBusBuffer(buffer, true, 0);
    auto scBus = getBusBuffer(buffer, true, 1);   // 0 channels if the Sidechain bus is disabled (safe either way)
    auto mainOut = getBusBuffer(buffer, false, 0);
    const int numCh = std::min(numChannels_, mainOut.getNumChannels());

    for (int start = 0; start < numSamples; start += maxBlockSize_)
        processChunk(mainIn, scBus, mainOut, numCh, start, std::min(maxBlockSize_, numSamples - start));

    for (int ch = numCh; ch < mainOut.getNumChannels(); ++ch) mainOut.clear(ch, 0, numSamples);
}

void SpectralMorphAudioProcessor::processChunk(const juce::AudioBuffer<float>& mainIn,
                                               const juce::AudioBuffer<float>& scBus,
                                               juce::AudioBuffer<float>& mainOut, int numCh, int start, int n) {
    flushRetiredPending();

    // Snapshot the main input before engines overwrite the (possibly aliased) output buffer in place.
    for (int ch = 0; ch < numCh; ++ch) inputCopy_.copyFrom(ch, 0, mainIn, ch, start, n);

    std::array<const float*, 2> rightIn{};
    for (int ch = 0; ch < numCh; ++ch) {
        const float* sc = (scBus.getNumChannels() > ch) ? scBus.getReadPointer(ch, start) : nullptr;
        // Logic quirk (spec 5): some versions pass the main input as the sidechain when none is routed.
        // Treat a bit-identical sidechain as "no sidechain" so a nonzero x/y does not self-modulate.
        bool identical = sc != nullptr && std::memcmp(sc, inputCopy_.getReadPointer(ch), sizeof(float) * (size_t) n) == 0;
        rightIn[(size_t) ch] = (sc != nullptr && !identical) ? sc : silentSidechain_.getReadPointer(0);
    }

    // Pick up a ready reinit at a chunk boundary and start its crossfade. Not while a retired set is still
    // parked, so at most one set is ever waiting in retiredPending_.
    if (!isFading_ && retiredPending_ == nullptr) {
        if (auto* next = incoming_.exchange(nullptr)) {
            fadeFrom_ = current_.load();
            fadeTo_ = next;
            pushLiveParams(*fadeFrom_);
            pushLiveParams(*fadeTo_);
            isFading_ = true;
            crossfadeRemaining_ = crossfadeLength_;
        }
    }

    if (!isFading_) {
        auto* set = current_.load();
        pushLiveParams(*set);
        for (int ch = 0; ch < numCh; ++ch)
            set->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                mainOut.getWritePointer(ch, start), n);
    } else {
        for (int ch = 0; ch < numCh; ++ch) {
            fadeFrom_->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                      fadeFromBuffer_.getWritePointer(ch), n);
            fadeTo_->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                    fadeToBuffer_.getWritePointer(ch), n);
        }
        for (int i = 0; i < n; ++i) {
            float g = crossfadeLength_ > 0
                          ? 1.0f - (float) std::max(0, crossfadeRemaining_ - i) / (float) crossfadeLength_
                          : 1.0f;
            for (int ch = 0; ch < numCh; ++ch)
                mainOut.getWritePointer(ch, start)[i] = (1.0f - g) * fadeFromBuffer_.getReadPointer(ch)[i]
                                                       + g * fadeToBuffer_.getReadPointer(ch)[i];
        }
        crossfadeRemaining_ -= n;
        if (crossfadeRemaining_ <= 0) {
            isFading_ = false;
            current_.store(fadeTo_);
            auto* old = fadeFrom_;
            fadeFrom_ = fadeTo_ = nullptr;
            retireEngineSet(old);
        }
    }
}

void SpectralMorphAudioProcessor::retireEngineSet(EngineChannelSet* old) {
    for (auto& g : garbage_) {
        EngineChannelSet* expected = nullptr;
        if (g.compare_exchange_strong(expected, old)) return;
    }
    // Every garbage slot is full (extremely rare: the background thread empties them every 50 ms). Park it and
    // retry on the next chunk rather than freeing it here (decision, Paul, 2026-12-05; PROVENANCE.md).
    jassert(retiredPending_ == nullptr);   // guaranteed: no new handoff is picked up while one is parked
    retiredPending_ = old;
}

void SpectralMorphAudioProcessor::flushRetiredPending() {
    if (retiredPending_ == nullptr) return;
    auto* old = retiredPending_;
    retiredPending_ = nullptr;
    retireEngineSet(old);
}

juce::AudioProcessorEditor* SpectralMorphAudioProcessor::createEditor() { return new PluginEditor(*this); }

void SpectralMorphAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    if (auto state = apvts.copyState(); true) {
        if (auto xml = state.createXml()) copyXmlToBinary(*xml, destData);
    }
}

void SpectralMorphAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SpectralMorphAudioProcessor(); }
