// Parameter IDs and layout for the AU wrapper (spec.md section 3.2).
//
// Amp Balance / Freq Balance (the "set X=1-b,x=b" / "set Y=1-b,y=b" macros, spec 3.2) are real automatable
// parameters here (Phase 6), one-way push-through to ampLeft/ampRight and freqLeft/freqRight respectively
// (PluginProcessor.cpp); they do not read back from X/x or Y/y (PROVENANCE.md).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace Params {

// --- continuous, automatable (eq. A / eq. F coefficients and phasesync; spec 3.2) ---
inline constexpr const char* ampLeftId = "ampLeft";        // X,  0..2 (spec: "0-1, allow 0-2"), default 1
inline constexpr const char* freqLeftId = "freqLeft";       // Y,  0..1, default 1
inline constexpr const char* ampRightId = "ampRight";       // x,  0..2, default 0
inline constexpr const char* freqRightId = "freqRight";     // y,  0..1, default 0
inline constexpr const char* qFactorId = "qFactor";         // q,  0..2, default 0
inline constexpr const char* qExponentId = "qExponent";     // e (CE), 0..2, default 0.5
inline constexpr const char* phaseSyncId = "phaseSync";     // 0..1, default 0.5
inline constexpr const char* transientsId = "transients";   // bool, default off (spec Q9)

// --- macro knobs (spec 3.2): one-way push-through to the pairs above, see PluginProcessor.cpp ---
inline constexpr const char* ampBalanceId = "ampBalance";    // b, 0..1 default 0 -> X=1-b, x=b
inline constexpr const char* freqBalanceId = "freqBalance";  // b, 0..1 default 0 -> Y=1-b, y=b

// --- window configuration, NOT automatable (spec 3.2: "changing window settings re-initialises the engine") ---
inline constexpr const char* windowSizeId = "windowSize";
inline constexpr const char* fftOverId = "fftOversampling";
inline constexpr const char* overlapId = "overlap";

// --- v1.1 output mixer and envelope shaping (docs/features/dry-wet-envelope.md section 3) ---
// ParameterID version hint 2 for all of these: JUCE's AU wrapper orders parameters by version hint, then by
// ID hash, so a higher hint keeps the 1.0 parameters' indices (and Logic's index-based automation) unchanged
// (juce_AudioProcessorParameter.h, "Rationale"; PROVENANCE.md).
inline constexpr const char* wetLevelId = "wetLevel";                   // dB, -inf..+6, default 0
inline constexpr const char* dryMainLevelId = "dryMainLevel";           // dB, -inf..+6, default -inf
inline constexpr const char* drySidechainLevelId = "drySidechainLevel"; // dB, -inf..+6, default -inf
inline constexpr const char* dryMainShapeId = "dryMainShape";           // bool, default off
inline constexpr const char* drySidechainShapeId = "drySidechainShape"; // bool, default off
inline constexpr const char* envAttackId = "envAttack";                 // ms, 0.1..100 log, default 5
inline constexpr const char* envReleaseId = "envRelease";               // ms, 10..2000 log, default 150
inline constexpr const char* envLinkId = "envLink";                     // %, 0..100, default 0

// Level faders: the bottom of the range is -inf (a gain of exactly 0). 0 dB converts to exactly 1.0.
inline constexpr float levelMinDb = -72.0f;
inline constexpr float levelMaxDb = 6.0f;
inline float levelDbToGain(float dB) { return juce::Decibels::decibelsToGain(dB, levelMinDb); }

// Window size menu, from the supervp.cross~ help patch (spec 3.2 note).
inline const juce::Array<int> windowSizeChoices{512, 750, 1024, 1250, 1500, 1750, 2048, 2250, 2500,
                                                 2750, 3000, 3500, 4096, 5000, 6000, 7000, 8192};
inline constexpr int windowSizeDefaultIndex = 2;   // 1024

inline const juce::StringArray fftOverChoices{"0", "1", "2", "3", "4"};
inline constexpr int fftOverDefaultIndex = 0;

// Overlap menu: 3-6 from the help patch, plus 8 (AudioSculpt's -oversamp 8; spec 3.2 note).
inline const juce::Array<double> overlapChoices{3.0, 3.5, 4.0, 4.5, 5.0, 6.0, 8.0};
inline constexpr int overlapDefaultIndex = 2;   // 4

inline juce::StringArray overlapChoiceStrings() {
    juce::StringArray s;
    for (double v : overlapChoices) s.add(juce::String(v, juce::exactlyEqual(v, (double) (int) v) ? 0 : 1));
    return s;
}

// AudioParameterChoice with isAutomatable() forced false: hosts should not offer these for automation
// (spec 3.2, "no"), even though re-applying the same value mid-playback is harmless.
class NonAutomatableChoiceParameter : public juce::AudioParameterChoice {
public:
    using juce::AudioParameterChoice::AudioParameterChoice;
    bool isAutomatable() const override { return false; }
};

inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ampLeftId, 1}, "Amp Left", NormalisableRange<float>(0.0f, 2.0f), 1.0f));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{freqLeftId, 1}, "Freq Left", NormalisableRange<float>(0.0f, 1.0f), 1.0f));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ampRightId, 1}, "Amp Right", NormalisableRange<float>(0.0f, 2.0f), 0.0f));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{freqRightId, 1}, "Freq Right", NormalisableRange<float>(0.0f, 1.0f), 0.0f));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{qFactorId, 1}, "Q Factor", NormalisableRange<float>(0.0f, 2.0f), 0.0f));
    // Lower bound is 0, not 0.1: SuperVP's -cross_exp accepts 0 ("Exponent values have to be positive or 0"),
    // and e = 0 is a real setting - it makes the product term a constant q added to every bin. spec.md 3.2's
    // old 0.1 floor was a project choice, not a property of the original (PROVENANCE.md, 2026-11-18).
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{qExponentId, 1}, "Q Exponent", NormalisableRange<float>(0.0f, 2.0f), 0.5f));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{phaseSyncId, 1}, "Phase Sync", NormalisableRange<float>(0.0f, 1.0f), 0.5f));
    p.push_back(std::make_unique<AudioParameterBool>(
        ParameterID{transientsId, 1}, "Transients", false));
    // .withMeta(true): these two change other parameters' values as a side effect (ampLeft/ampRight and
    // freqLeft/freqRight, PluginProcessor.cpp parameterChanged()). Without this flag auval fails ("Parameter
    // values are different since last set"), since a host is entitled to assume a non-meta parameter's value
    // never has side effects on others.
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ampBalanceId, 1}, "Amp Balance", NormalisableRange<float>(0.0f, 1.0f), 0.0f,
        AudioParameterFloatAttributes().withMeta(true)));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{freqBalanceId, 1}, "Freq Balance", NormalisableRange<float>(0.0f, 1.0f), 0.0f,
        AudioParameterFloatAttributes().withMeta(true)));

    StringArray windowStrings;
    for (int w : windowSizeChoices) windowStrings.add(String(w));
    p.push_back(std::make_unique<NonAutomatableChoiceParameter>(
        ParameterID{windowSizeId, 1}, "Window Size", windowStrings, windowSizeDefaultIndex));
    p.push_back(std::make_unique<NonAutomatableChoiceParameter>(
        ParameterID{fftOverId, 1}, "Frequency Oversampling", fftOverChoices, fftOverDefaultIndex));
    p.push_back(std::make_unique<NonAutomatableChoiceParameter>(
        ParameterID{overlapId, 1}, "Overlap", overlapChoiceStrings(), overlapDefaultIndex));

    // --- v1.1 mixer (feature spec section 3) ---
    // Skew chosen so 0 dB sits at three-quarters of the travel: ((0 - min) / (max - min))^skew = 0.75.
    const float levelSkew = std::log(0.75f) / std::log(-levelMinDb / (levelMaxDb - levelMinDb));
    auto levelAttributes = AudioParameterFloatAttributes()
        .withStringFromValueFunction([](float v, int) {
            return v <= levelMinDb ? String("-inf dB") : String(v, 1) + " dB";
        })
        .withValueFromStringFunction([](const String& text) {
            auto t = text.trim().toLowerCase();
            if (t.startsWith("-inf") || t.startsWith("inf")) return levelMinDb;
            return jlimit(levelMinDb, levelMaxDb, t.upToFirstOccurrenceOf("db", false, true).trim().getFloatValue());
        });
    auto levelParam = [&](const char* id, const char* name, float def) {
        p.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{id, 2}, name, NormalisableRange<float>(levelMinDb, levelMaxDb, 0.0f, levelSkew), def,
            levelAttributes));
    };
    levelParam(wetLevelId, "Wet Level", 0.0f);
    levelParam(dryMainLevelId, "Dry Main Level", levelMinDb);
    levelParam(drySidechainLevelId, "Dry Sidechain Level", levelMinDb);

    p.push_back(std::make_unique<AudioParameterBool>(ParameterID{dryMainShapeId, 2}, "Dry Main Shape", false));
    p.push_back(std::make_unique<AudioParameterBool>(ParameterID{drySidechainShapeId, 2}, "Dry Sidechain Shape", false));

    // Attack/Release: a true logarithmic mapping (equal ratios per unit of travel), not a power-law skew.
    auto logRange = [](float lo, float hi) {
        return NormalisableRange<float>(
            lo, hi,
            [](float start, float end, float x) { return start * std::pow(end / start, x); },
            [](float start, float end, float v) { return std::log(v / start) / std::log(end / start); },
            [](float start, float end, float v) { return jlimit(start, end, v); });
    };
    auto msAttributes = AudioParameterFloatAttributes()
        .withStringFromValueFunction([](float v, int) { return String(v, v < 10.0f ? 2 : (v < 100.0f ? 1 : 0)) + " ms"; })
        .withValueFromStringFunction([](const String& t) { return t.trim().getFloatValue(); });
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{envAttackId, 2}, "Envelope Attack", logRange(0.1f, 100.0f), 5.0f, msAttributes));
    // The 10 ms floor is deliberate (feature spec 4.3): shorter releases follow single cycles of bass content.
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{envReleaseId, 2}, "Envelope Release", logRange(10.0f, 2000.0f), 150.0f, msAttributes));
    p.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{envLinkId, 2}, "Envelope Link", NormalisableRange<float>(0.0f, 100.0f), 0.0f,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float v, int) { return String(v, 0) + " %"; })
            .withValueFromStringFunction([](const String& t) { return t.trim().getFloatValue(); })));

    return {p.begin(), p.end()};
}

}  // namespace Params
