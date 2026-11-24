#include "PluginEditor.h"

#include "Presets.h"

namespace {
void layoutLabelled(juce::Label& label, juce::Component& control, juce::Rectangle<int> area, bool labelOnTop) {
    if (labelOnTop) {
        label.setBounds(area.removeFromTop(18));
        control.setBounds(area);
    } else {
        label.setBounds(area.removeFromLeft(100));
        control.setBounds(area);
    }
}
}  // namespace

PluginEditor::PluginEditor(SpectralMorphAudioProcessor& p) : AudioProcessorEditor(&p), processor_(p) {
    title_.setText("Spectral Morph", juce::dontSendNotification);
    title_.setFont(juce::Font(juce::FontOptions(22.0f, juce::Font::bold)));
    addAndMakeVisible(title_);

    // Shown so a build can be identified from the UI alone. JucePlugin_VersionString comes from the
    // VERSION in plugin/CMakeLists.txt, the single place the version is set; the fallback keeps this file
    // compilable in a plain executable that has no JUCE plugin defines (as plugin/tests does).
#ifdef JucePlugin_VersionString
    version_.setText("v" JucePlugin_VersionString, juce::dontSendNotification);
#else
    version_.setText("", juce::dontSendNotification);
#endif
    version_.setFont(juce::Font(juce::FontOptions(12.0f)));
    version_.setJustificationType(juce::Justification::bottomLeft);
    version_.setAlpha(0.6f);
    addAndMakeVisible(version_);

    presetLabel_.setText("Preset", juce::dontSendNotification);
    addAndMakeVisible(presetLabel_);
    for (auto& preset : Presets::kPresets)
        presetBox_.addItem(preset.name, (int) (&preset - &Presets::kPresets[0]) + 1);
    presetBox_.setTextWhenNothingSelected("(custom)");
    presetBox_.addListener(this);
    addAndMakeVisible(presetBox_);

    // The 7 core mixing/sync knobs (spec 3.2), laid out in a grid; Amp/Freq Balance get their own row below.
    knobs_.push_back(makeKnob("Amp Left", Params::ampLeftId, 0.0, 2.0));
    knobs_.push_back(makeKnob("Freq Left", Params::freqLeftId, 0.0, 1.0));
    knobs_.push_back(makeKnob("Amp Right", Params::ampRightId, 0.0, 2.0));
    knobs_.push_back(makeKnob("Freq Right", Params::freqRightId, 0.0, 1.0));
    knobs_.push_back(makeKnob("Q Factor", Params::qFactorId, 0.0, 2.0));
    knobs_.push_back(makeKnob("Q Exponent", Params::qExponentId, 0.1, 2.0));
    knobs_.push_back(makeKnob("Phase Sync", Params::phaseSyncId, 0.0, 1.0));
    for (auto& k : knobs_) { addAndMakeVisible(k->label); addAndMakeVisible(k->slider); }

    ampBalance_ = makeKnob("Amp Balance", Params::ampBalanceId, 0.0, 1.0);
    freqBalance_ = makeKnob("Freq Balance", Params::freqBalanceId, 0.0, 1.0);
    addAndMakeVisible(ampBalance_->label);
    addAndMakeVisible(ampBalance_->slider);
    addAndMakeVisible(freqBalance_->label);
    addAndMakeVisible(freqBalance_->slider);

    addAndMakeVisible(transientsButton_);
    transientsAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor_.apvts, Params::transientsId, transientsButton_);

    dropdowns_.push_back(makeDropdown("Window Size", Params::windowSizeId));
    dropdowns_.push_back(makeDropdown("FFT Oversampling", Params::fftOverId));
    dropdowns_.push_back(makeDropdown("Overlap", Params::overlapId));
    for (auto& d : dropdowns_) { addAndMakeVisible(d->label); addAndMakeVisible(d->box); }

    setSize(720, 420);
}

PluginEditor::~PluginEditor() { presetBox_.removeListener(this); }

std::unique_ptr<PluginEditor::Knob> PluginEditor::makeKnob(const juce::String& labelText, const juce::String& paramId,
                                                            double min, double max, double step) {
    auto k = std::make_unique<Knob>();
    k->label.setText(labelText, juce::dontSendNotification);
    k->label.setJustificationType(juce::Justification::centred);
    k->slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    k->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
    k->slider.setRange(min, max, step);
    k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, paramId, k->slider);
    return k;
}

std::unique_ptr<PluginEditor::Dropdown> PluginEditor::makeDropdown(const juce::String& labelText,
                                                                    const juce::String& paramId) {
    auto d = std::make_unique<Dropdown>();
    d->label.setText(labelText, juce::dontSendNotification);
    auto* param = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter(paramId));
    jassert(param != nullptr);
    int id = 1;
    for (auto& choice : param->choices) d->box.addItem(choice, id++);
    d->attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, paramId, d->box);
    return d;
}

void PluginEditor::comboBoxChanged(juce::ComboBox* box) {
    if (box == &presetBox_ && box->getSelectedId() > 0) processor_.setCurrentProgram(box->getSelectedId() - 1);
}

void PluginEditor::paint(juce::Graphics& g) {
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

void PluginEditor::resized() {
    auto area = getLocalBounds().reduced(12);
    auto right = area.removeFromRight(190);

    auto header = area.removeFromTop(36);
    title_.setBounds(header.removeFromLeft(160));
    version_.setBounds(header.removeFromLeft(44).withTrimmedBottom(6));
    header.removeFromLeft(20);
    presetLabel_.setBounds(header.removeFromLeft(50));
    presetBox_.setBounds(header);

    area.removeFromTop(8);
    auto grid = area.removeFromTop(220);
    const int cols = 4, rows = 2;
    const int cw = grid.getWidth() / cols, ch = grid.getHeight() / rows;
    for (size_t i = 0; i < knobs_.size(); ++i) {
        int r = (int) i / cols, c = (int) i % cols;
        auto cell = juce::Rectangle<int>(grid.getX() + c * cw, grid.getY() + r * ch, cw, ch).reduced(6);
        layoutLabelled(knobs_[i]->label, knobs_[i]->slider, cell, true);
    }

    area.removeFromTop(8);
    auto macroRow = area;
    int mw = macroRow.getWidth() / 2;
    auto ampCell = macroRow.removeFromLeft(mw).reduced(6);
    auto freqCell = macroRow.reduced(6);
    layoutLabelled(ampBalance_->label, ampBalance_->slider, ampCell, true);
    layoutLabelled(freqBalance_->label, freqBalance_->slider, freqCell, true);

    transientsButton_.setBounds(right.removeFromTop(28));
    right.removeFromTop(14);
    for (auto& d : dropdowns_) {
        auto row = right.removeFromTop(28);
        layoutLabelled(d->label, d->box, row, false);
        right.removeFromTop(10);
    }
}
