// Custom editor (Phase 6): the 9 continuous/boolean controls, the 3 window-configuration combo boxes, and a
// preset selector for the 8 help-patch presets (spec.md sections 3.2, 3.3). v1.1 adds the Mix section below them
// (docs/features/dry-wet-envelope.md section 9.1). Logic also shows the presets in
// its own plugin-header menu (SpectralMorphAudioProcessor::getNumPrograms() et al.); this combo box gives the
// same list inside the plugin window and in the Standalone app, where that header is absent.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include <vector>

#include "PluginProcessor.h"

class PluginEditor : public juce::AudioProcessorEditor, private juce::ComboBox::Listener {
public:
    explicit PluginEditor(SpectralMorphAudioProcessor&);
    ~PluginEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    struct Knob {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    struct Dropdown {
        juce::Label label;
        juce::ComboBox box;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
    };

    std::unique_ptr<Knob> makeKnob(const juce::String& labelText, const juce::String& paramId,
                                    double min, double max, double step = 0.0);
    std::unique_ptr<Dropdown> makeDropdown(const juce::String& labelText, const juce::String& paramId);
    void comboBoxChanged(juce::ComboBox*) override;

    SpectralMorphAudioProcessor& processor_;

    juce::Label title_;
    juce::Label version_;   // the plugin version, so a build can be identified from the UI
    juce::Label presetLabel_;
    juce::ComboBox presetBox_;

    std::vector<std::unique_ptr<Knob>> knobs_;
    std::unique_ptr<Knob> ampBalance_, freqBalance_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> transientsAttachment_;
    juce::ToggleButton transientsButton_{"Transients"};

    std::vector<std::unique_ptr<Dropdown>> dropdowns_;

    // v1.1 Mix section (docs/features/dry-wet-envelope.md section 9.1): three vertical level faders, a Shape
    // toggle next to each dry fader, and an Envelope group with Attack, Release and Link. Every control's
    // componentID is its parameter ID, so processor_test can find it and check its attachment.
    struct Toggle {
        juce::ToggleButton button;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    };
    std::unique_ptr<Knob> makeFader(const juce::String& labelText, const juce::String& paramId, const juce::String& tip);
    std::unique_ptr<Toggle> makeToggle(const juce::String& text, const juce::String& paramId, const juce::String& tip);
    void layoutMixSection(juce::Rectangle<int> bounds);

    juce::GroupComponent mixGroup_{"mixGroup", "Mix"}, envelopeGroup_{"envelopeGroup", "Envelope"};
    std::unique_ptr<Knob> wetFader_, dryMainFader_, drySidechainFader_;
    std::unique_ptr<Toggle> dryMainShape_, drySidechainShape_;
    std::unique_ptr<Knob> attackKnob_, releaseKnob_, linkKnob_;
    juce::TooltipWindow tooltipWindow_{this, 700};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
