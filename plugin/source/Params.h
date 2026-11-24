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

    return {p.begin(), p.end()};
}

}  // namespace Params
