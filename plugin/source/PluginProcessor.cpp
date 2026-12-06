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
    cancelPendingUpdate();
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
    set->latency = set->engines[0]->latency();
    for (int ch = 1; ch < numChannels; ++ch) jassert(set->engines[(size_t) ch]->latency() == set->latency);
    // The dry ring must hold the largest tap plus one chunk (feature spec 5.2, item 3).
    jassert(set->latency + maxBlock <= ringCapacity_);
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
    wetBuffer_.setSize(numChannels_, maxBlockSize_);
    fadeFromBuffer_.setSize(numChannels_, maxBlockSize_);
    fadeToBuffer_.setSize(numChannels_, maxBlockSize_);
    fadeGain_.setSize(1, maxBlockSize_);
    silentSidechain_.setSize(1, maxBlockSize_);
    silentSidechain_.clear();

    // Dry ring: next power of two >= 2 * largest window + maxBlockSize_. 2 * window bounds the largest latency
    // (8192 + ceil(8192/3) + 8192/8 + 1 = 11948 < 16384), feature spec 5.2 item 3.
    ringCapacity_ = juce::nextPowerOfTwo(2 * Params::windowSizeChoices.getLast() + maxBlockSize_);
    ringMask_ = ringCapacity_ - 1;
    ringPos_ = 0;
    dryRing_.setSize(kDryLanes, ringCapacity_);
    dryRing_.clear();

    // Every smoother starts at its target, so nothing ramps at start-up (feature spec section 3).
    wetGain_.reset(sampleRate_, 0.02);
    dryMainGain_.reset(sampleRate_, 0.02);
    drySidechainGain_.reset(sampleRate_, 0.02);
    shapeMain_.reset(sampleRate_, 0.01);
    shapeSidechain_.reset(sampleRate_, 0.01);
    link_.reset(sampleRate_, 0.02);
    bypass_.reset(sampleRate_, 0.02);
    bypass_.setCurrentAndTargetValue(0.0f);
    bypassSnapPending_ = true;
    envelope_.reset();                       // detector state starts at 0 (feature spec 4.1)
    attackMs_ = releaseMs_ = -1.0f;          // force the coefficients to be computed for this sample rate
    updateMixTargets();
    for (auto* sm : {&wetGain_, &dryMainGain_, &drySidechainGain_, &shapeMain_, &shapeSidechain_, &link_})
        sm->setCurrentAndTargetValue(sm->getTargetValue());

    auto cfg = configFromParams();
    auto fresh = buildEngineSet(cfg, numChannels_, maxBlockSize_);
    setLatencySamples(fresh->latency);

    delete current_.exchange(fresh.release());
    delete incoming_.exchange(nullptr);
    for (auto& g : garbage_) delete g.exchange(nullptr);
    delete retiredPending_;
    retiredPending_ = nullptr;
    isFading_ = false;
    fadeFrom_ = fadeTo_ = nullptr;
    crossfadeLength_ = (int) std::round(0.05 * sampleRate_);   // ~50 ms (spec 3.2, "short engine crossfade")
    fadeWarmup_ = 0;
    fadeElapsed_ = 0;
    lastRequestedConfig_ = cfg;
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
        pendingLatency_.store(raw->latency);
        triggerAsyncUpdate();
    }
}

void SpectralMorphAudioProcessor::handleAsyncUpdate() { setLatencySamples(pendingLatency_.load()); }

void SpectralMorphAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    processInternal(buffer, false);
}

void SpectralMorphAudioProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    processInternal(buffer, true);
}

void SpectralMorphAudioProcessor::processInternal(juce::AudioBuffer<float>& buffer, bool bypassed) {
    juce::ScopedNoDenormals noDenormals;

    // Request a reinit if a window/fftover/overlap/transients parameter differs from the config last requested.
    // This only ever writes a small POD struct behind a try-lock, never blocks; if the try-lock fails,
    // lastRequestedConfig_ is left alone so the next block tries again.
    auto cfg = configFromParams();
    if (cfg != lastRequestedConfig_) {
        if (requestLock_.tryEnter()) {
            requestedConfig_ = cfg;
            requestDirty_.store(true);
            requestLock_.exit();
            lastRequestedConfig_ = cfg;
        }
    }

    const int numSamples = buffer.getNumSamples();
    auto mainIn = getBusBuffer(buffer, true, 0);
    auto scBus = getBusBuffer(buffer, true, 1);   // 0 channels if the Sidechain bus is disabled (safe either way)
    auto mainOut = getBusBuffer(buffer, false, 0);
    const int numCh = std::min(numChannels_, mainOut.getNumChannels());

    for (int start = 0; start < numSamples; start += maxBlockSize_)
        processChunk(mainIn, scBus, mainOut, numCh, start, std::min(maxBlockSize_, numSamples - start), bypassed);

    for (int ch = numCh; ch < mainOut.getNumChannels(); ++ch) mainOut.clear(ch, 0, numSamples);
}

void SpectralMorphAudioProcessor::processChunk(const juce::AudioBuffer<float>& mainIn,
                                               const juce::AudioBuffer<float>& scBus,
                                               juce::AudioBuffer<float>& mainOut, int numCh, int start, int n,
                                               bool bypassed) {
    flushRetiredPending();
    updateMixTargets();

    // 1. Snapshot the main input before anything writes the (possibly aliased) output buffer.
    for (int ch = 0; ch < numCh; ++ch) inputCopy_.copyFrom(ch, 0, mainIn, ch, start, n);

    // 2. The filtered sidechain the engines receive (and the dry sidechain uses, feature spec section 2).
    std::array<const float*, 2> rightIn{};
    for (int ch = 0; ch < numCh; ++ch) {
        const float* sc = (scBus.getNumChannels() > ch) ? scBus.getReadPointer(ch, start) : nullptr;
        // Logic quirk (spec 5): some versions pass the main input as the sidechain when none is routed.
        // Treat a bit-identical sidechain as "no sidechain" so a nonzero x/y does not self-modulate.
        bool identical = sc != nullptr && std::memcmp(sc, inputCopy_.getReadPointer(ch), sizeof(float) * (size_t) n) == 0;
        rightIn[(size_t) ch] = (sc != nullptr && !identical) ? sc : silentSidechain_.getReadPointer(0);
    }

    // 3. Write main and filtered sidechain into the dry ring, before any tap is read.
    for (int ch = 0; ch < numCh; ++ch) {
        writeDryRing(ch, inputCopy_.getReadPointer(ch), n);
        writeDryRing(2 + ch, rightIn[(size_t) ch], n);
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
            // Warm-up (feature spec 6.2): L_new samples of silence, then one window so every frame contributing
            // to the faded-in output lies entirely after the handoff.
            fadeWarmup_ = fadeTo_->latency + fadeTo_->config.window;
            fadeElapsed_ = 0;
            handoffCount_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // 4. Run the engine set(s) into wetBuffer_, blending two sets during a transition.
    const bool fading = isFading_;
    int latFrom = 0, latTo = 0;
    if (!fading) {
        auto* set = current_.load();
        pushLiveParams(*set);
        for (int ch = 0; ch < numCh; ++ch)
            set->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                wetBuffer_.getWritePointer(ch), n);
        latFrom = latTo = set->latency;
    } else {
        for (int ch = 0; ch < numCh; ++ch) {
            fadeFrom_->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                      fadeFromBuffer_.getWritePointer(ch), n);
            fadeTo_->engines[(size_t) ch]->process(inputCopy_.getReadPointer(ch), rightIn[(size_t) ch],
                                                    fadeToBuffer_.getWritePointer(ch), n);
        }
        // g(t) = clamp((t - W) / crossfadeLength_, 0, 1), t = samples since the pickup (feature spec 6.2).
        float* gains = fadeGain_.getWritePointer(0);
        for (int i = 0; i < n; ++i) {
            const long long t = fadeElapsed_ + i - fadeWarmup_;
            float g = t <= 0 ? 0.0f
                    : (crossfadeLength_ <= 0 || t >= crossfadeLength_) ? 1.0f
                    : (float) t / (float) crossfadeLength_;
            gains[i] = g;
            for (int ch = 0; ch < numCh; ++ch)
                wetBuffer_.getWritePointer(ch)[i] = (1.0f - g) * fadeFromBuffer_.getReadPointer(ch)[i]
                                                   + g * fadeToBuffer_.getReadPointer(ch)[i];
        }
        latFrom = fadeFrom_->latency;
        latTo = fadeTo_->latency;
    }

    // 5. Faders and dry taps into the output.
    mixChunk(mainOut, numCh, start, n, fading, latFrom, latTo, bypassed);

    // 6. Advance the ring, then finish the transition if it has run its course.
    ringPos_ = (ringPos_ + n) & ringMask_;
    if (fading) {
        fadeElapsed_ += n;
        // Done once the last sample processed had g = 1 (t_last = fadeElapsed_ - 1 >= W + crossfadeLength_).
        if (fadeElapsed_ > (long long) fadeWarmup_ + crossfadeLength_) {
            isFading_ = false;
            current_.store(fadeTo_);
            auto* old = fadeFrom_;
            fadeFrom_ = fadeTo_ = nullptr;
            retireEngineSet(old);
        }
    }
}

SpectralMorphAudioProcessor::GainMode SpectralMorphAudioProcessor::modeOf(const Smoother& s) {
    if (s.isSmoothing()) return GainMode::ramp;
    const float v = s.getCurrentValue();
    if (juce::exactlyEqual(v, 0.0f)) return GainMode::zero;
    if (juce::exactlyEqual(v, 1.0f)) return GainMode::unity;
    return GainMode::constant;
}

void SpectralMorphAudioProcessor::updateMixTargets() {
    auto raw = [this](const char* id) { return apvts.getRawParameterValue(id)->load(); };
    wetGain_.setTargetValue(Params::levelDbToGain(raw(Params::wetLevelId)));
    dryMainGain_.setTargetValue(Params::levelDbToGain(raw(Params::dryMainLevelId)));
    drySidechainGain_.setTargetValue(Params::levelDbToGain(raw(Params::drySidechainLevelId)));
    shapeMain_.setTargetValue(raw(Params::dryMainShapeId) > 0.5f ? 1.0f : 0.0f);
    shapeSidechain_.setTargetValue(raw(Params::drySidechainShapeId) > 0.5f ? 1.0f : 0.0f);
    link_.setTargetValue(raw(Params::envLinkId) / 100.0f);
    // Attack/Release: no smoothing; the coefficients are recomputed (once per chunk at most) when a value changes.
    const float a = raw(Params::envAttackId), r = raw(Params::envReleaseId);
    if (!juce::exactlyEqual(a, attackMs_) || !juce::exactlyEqual(r, releaseMs_)) {
        attackMs_ = a;
        releaseMs_ = r;
        envelope_.setTimes(0.001 * a, 0.001 * r, sampleRate_);
    }
}

void SpectralMorphAudioProcessor::writeDryRing(int lane, const float* src, int n) {
    float* dst = dryRing_.getWritePointer(lane);
    const int first = std::min(n, ringCapacity_ - ringPos_);
    std::memcpy(dst + ringPos_, src, sizeof(float) * (size_t) first);
    if (first < n) std::memcpy(dst, src + first, sizeof(float) * (size_t) (n - first));
}

void SpectralMorphAudioProcessor::mixChunk(juce::AudioBuffer<float>& mainOut, int numCh, int start, int n,
                                           bool fading, int latFrom, int latTo, bool bypassed) {
    // Bypass ramp target for this chunk; the first chunk after prepareToPlay jumps straight to it.
    if (bypassSnapPending_) {
        bypass_.setCurrentAndTargetValue(bypassed ? 1.0f : 0.0f);
        bypassSnapPending_ = false;
    } else {
        bypass_.setTargetValue(bypassed ? 1.0f : 0.0f);
    }
    const GainMode bypassMode = modeOf(bypass_);
    const GainMode wetMode = modeOf(wetGain_);
    const GainMode mainMode = modeOf(dryMainGain_);
    const GainMode scMode = modeOf(drySidechainGain_);
    const GainMode shapeMainMode = modeOf(shapeMain_);
    const GainMode shapeScMode = modeOf(shapeSidechain_);
    const bool linkRamp = link_.isSmoothing();
    const int envCh = std::min(numCh, sm::StereoEnvelope::kMaxChannels);
    float w[sm::StereoEnvelope::kMaxChannels] = {};

    // Fast path (feature spec 8.4): at the default settings the output is the wet signal, bit for bit as in 1.0.
    // Multiplying by 1 and adding 0 would not be enough (-0.0f + 0.0f == +0.0f). The follower still tracks the
    // wet signal and the shape/link ramps still advance, so raising a dry fader later starts from current state.
    if (bypassMode == GainMode::zero && wetMode == GainMode::unity && mainMode == GainMode::zero
        && scMode == GainMode::zero) {
        for (int ch = 0; ch < numCh; ++ch) mainOut.copyFrom(ch, start, wetBuffer_, ch, 0, n);
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < envCh; ++c) w[c] = wetBuffer_.getReadPointer(c)[i];
            envelope_.track(w, envCh);
        }
        shapeMain_.skip(n);
        shapeSidechain_.skip(n);
        link_.skip(n);
        return;
    }

    const float* gains = fadeGain_.getReadPointer(0);
    // Dry tap for sample i of the chunk: the ring read at exactly the active set's latency; during a transition
    // the two sets' taps blended with the same g as the wet signal (feature spec 6.2).
    auto tap = [&](int lane, int i) -> float {
        const float* r = dryRing_.getReadPointer(lane);
        const int pos = ringPos_ + i;
        const float a = r[(pos - latFrom) & ringMask_];
        if (!fading) return a;
        const float g = gains[i];
        const float b = r[(pos - latTo) & ringMask_];
        if (juce::exactlyEqual(g, 0.0f)) return a;
        if (juce::exactlyEqual(g, 1.0f)) return b;
        return (1.0f - g) * a + g * b;
    };
    // Steady bypass (feature spec 7): the output is the dry main tap, unshaped and at unity, so it equals the input
    // delayed by L bit for bit. The follower keeps tracking the wet signal and every ramp keeps advancing.
    if (bypassMode == GainMode::unity) {
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < envCh; ++c) w[c] = wetBuffer_.getReadPointer(c)[i];
            envelope_.track(w, envCh);
            for (int ch = 0; ch < numCh; ++ch) mainOut.getWritePointer(ch, start)[i] = tap(ch, i);
        }
        for (auto* sm : {&wetGain_, &dryMainGain_, &drySidechainGain_, &shapeMain_, &shapeSidechain_, &link_}) sm->skip(n);
        return;
    }

    // Shape gain S = (1 - s) + s * G (feature spec 4.4). Shape off and steady: the dry signal passes untouched.
    auto shape = [](GainMode m, float s, float G, float x) {
        if (m == GainMode::zero) return x;
        if (m == GainMode::unity) return G * x;
        return ((1.0f - s) + s * G) * x;
    };

    float G[sm::StereoEnvelope::kMaxChannels] = {};
    for (int i = 0; i < n; ++i) {
        const float wg = wetMode == GainMode::ramp ? wetGain_.getNextValue() : wetGain_.getCurrentValue();
        const float mg = mainMode == GainMode::ramp ? dryMainGain_.getNextValue() : dryMainGain_.getCurrentValue();
        const float sg = scMode == GainMode::ramp ? drySidechainGain_.getNextValue() : drySidechainGain_.getCurrentValue();
        const float sM = shapeMainMode == GainMode::ramp ? shapeMain_.getNextValue() : shapeMain_.getCurrentValue();
        const float sS = shapeScMode == GainMode::ramp ? shapeSidechain_.getNextValue() : shapeSidechain_.getCurrentValue();
        const double k = linkRamp ? (double) link_.getNextValue() : (double) link_.getCurrentValue();
        const float b = bypassMode == GainMode::ramp ? bypass_.getNextValue() : 0.0f;

        // Follower and Link for this sample, from the wet signal before its fader (feature spec 4.1).
        for (int c = 0; c < envCh; ++c) w[c] = wetBuffer_.getReadPointer(c)[i];
        envelope_.process(w, envCh, k, G);

        for (int ch = 0; ch < numCh; ++ch) {
            const float Gc = G[std::min(ch, envCh - 1)];
            // Sum only the terms that contribute; a steady gain of exactly 1 skips its multiply, so a single
            // unity term passes bit-exactly.
            float acc = 0.0f;
            bool any = false;
            auto add = [&](GainMode m, float gain, float x) {
                if (m == GainMode::zero) return;
                const float v = m == GainMode::unity ? x : gain * x;
                acc = any ? acc + v : v;
                any = true;
            };
            add(wetMode, wg, wetBuffer_.getReadPointer(ch)[i]);
            if (mainMode != GainMode::zero) add(mainMode, mg, shape(shapeMainMode, sM, Gc, tap(ch, i)));
            if (scMode != GainMode::zero) add(scMode, sg, shape(shapeScMode, sS, Gc, tap(2 + ch, i)));
            // Switching ramp between the mix and the bypassed signal: out = (1 - b) * mix + b * dry main tap.
            if (bypassMode == GainMode::ramp) acc = (1.0f - b) * acc + b * tap(ch, i);
            mainOut.getWritePointer(ch, start)[i] = acc;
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
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr) return;
    auto incoming = juce::ValueTree::fromXml(*xml);
    // A parameter missing from the incoming state (e.g. one added after the version that saved it) is set to
    // its default. AudioProcessorValueTreeState::replaceState alone would leave it at its current value, so
    // recalling a 1.0 setting into an instance with Dry Main up would leave the dry signal up (decision, Paul,
    // 2026-12-05; feature spec T7). The child type and property names are copied from our own state tree.
    if (incoming.hasType(apvts.state.getType()) && apvts.state.getNumChildren() > 0) {
        const auto childType = apvts.state.getChild(0).getType();
        static const juce::Identifier idProp("id"), valueProp("value");
        for (auto* param : getParameters()) {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(param);
            if (ranged == nullptr || incoming.getChildWithProperty(idProp, ranged->paramID).isValid()) continue;
            juce::ValueTree child(childType);
            child.setProperty(idProp, ranged->paramID, nullptr);
            child.setProperty(valueProp, ranged->convertFrom0to1(ranged->getDefaultValue()), nullptr);
            incoming.appendChild(child, nullptr);
        }
    }
    apvts.replaceState(incoming);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SpectralMorphAudioProcessor(); }
