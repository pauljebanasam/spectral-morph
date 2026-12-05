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

    // --- v1.1 Mix section (feature spec 9.1) ---
    addAndMakeVisible(mixGroup_);
    addAndMakeVisible(envelopeGroup_);
    const juce::String shapeTip =
        "Multiplies this dry signal by an envelope that follows the wet signal, per channel, so it takes on the "
        "cross-synthesis output's dynamics and left/right shape. It follows the wet signal's absolute level and "
        "only ever attenuates (the gain is capped at 1): a wet signal peaking at -20 dBFS holds the shaped signal "
        "at least 20 dB down, and a silent wet signal silences it.";
    wetFader_ = makeFader("Wet", Params::wetLevelId,
        "Level of the cross-synthesis output. The envelope follower reads the wet signal before this fader, so "
        "the dry signals can still be shaped with Wet at -inf.");
    dryMainFader_ = makeFader("Dry Main", Params::dryMainLevelId,
        "Level of the track's own input, delayed by exactly the plugin's latency so it stays sample-aligned with "
        "the wet signal.");
    drySidechainFader_ = makeFader("Dry Sidechain", Params::drySidechainLevelId,
        "Level of the sidechain input, delayed by exactly the plugin's latency so it stays sample-aligned with the "
        "wet signal. It is the same signal the engine receives, so it is silent when no sidechain is routed.");
    dryMainShape_ = makeToggle("Shape", Params::dryMainShapeId, shapeTip);
    drySidechainShape_ = makeToggle("Shape", Params::drySidechainShapeId, shapeTip);
    attackKnob_ = makeKnob("Attack", Params::envAttackId, 0.1, 100.0);
    releaseKnob_ = makeKnob("Release", Params::envReleaseId, 10.0, 2000.0);
    linkKnob_ = makeKnob("Link", Params::envLinkId, 0.0, 100.0);
    attackKnob_->slider.setTooltip(
        "Envelope attack: the time a rising step takes to reach 63.2 % (1 - 1/e) of its final value.");
    releaseKnob_->slider.setTooltip(
        "Envelope release: the time a falling step takes to cover 63.2 % (1 - 1/e) of the way down. Very short "
        "releases follow single cycles of bass content and can distort it.");
    linkKnob_->slider.setTooltip(
        "0 %: each channel follows its own envelope, so the dry signal takes on the wet signal's left/right shape. "
        "100 %: both channels follow one shared envelope (the louder channel's), so the dry signal keeps its "
        "stereo position.");
    for (auto* k : {attackKnob_.get(), releaseKnob_.get(), linkKnob_.get()}) {
        addAndMakeVisible(k->label);
        addAndMakeVisible(k->slider);
    }
    attackKnob_->slider.setComponentID(Params::envAttackId);
    releaseKnob_->slider.setComponentID(Params::envReleaseId);
    linkKnob_->slider.setComponentID(Params::envLinkId);

    setSize(720, 600);
}

std::unique_ptr<PluginEditor::Knob> PluginEditor::makeFader(const juce::String& labelText, const juce::String& paramId,
                                                             const juce::String& tip) {
    auto k = std::make_unique<Knob>();
    k->label.setText(labelText, juce::dontSendNotification);
    k->label.setJustificationType(juce::Justification::centred);
    k->slider.setSliderStyle(juce::Slider::LinearVertical);
    k->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 72, 18);
    k->slider.setTooltip(tip);
    k->slider.setComponentID(paramId);
    // The range, skew and "-inf dB" text all come from the parameter through the attachment.
    k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor_.apvts, paramId,
                                                                                           k->slider);
    addAndMakeVisible(k->label);
    addAndMakeVisible(k->slider);
    return k;
}

std::unique_ptr<PluginEditor::Toggle> PluginEditor::makeToggle(const juce::String& text, const juce::String& paramId,
                                                               const juce::String& tip) {
    auto t = std::make_unique<Toggle>();
    t->button.setButtonText(text);
    t->button.setTooltip(tip);
    t->button.setComponentID(paramId);
    t->attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor_.apvts, paramId,
                                                                                          t->button);
    addAndMakeVisible(t->button);
    return t;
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
    // v1.1: the Mix section takes the bottom 172 px (+ an 8 px gap). The 1.0 controls keep exactly the 696 x 396
    // area they had in the 720 x 420 window, so none of them moves.
    auto mixArea = area.removeFromBottom(172);
    area.removeFromBottom(8);
    layoutMixSection(mixArea);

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

void PluginEditor::layoutMixSection(juce::Rectangle<int> bounds) {
    auto mix = bounds.removeFromLeft(420);
    bounds.removeFromLeft(10);
    mixGroup_.setBounds(mix);
    envelopeGroup_.setBounds(bounds);

    // Faders: Wet | Dry Main + Shape | Dry Sidechain + Shape.
    auto inner = mix.reduced(8).withTrimmedTop(10);
    auto column = [&](int width) { return inner.removeFromLeft(width); };
    auto layoutFader = [](Knob& k, juce::Rectangle<int> cell) {
        k.label.setBounds(cell.removeFromTop(18));
        k.slider.setBounds(cell);
    };
    // 404 px inside the group: Wet 80 | Dry Main 90 + Shape 72 | Dry Sidechain 90 + Shape 72.
    layoutFader(*wetFader_, column(80));
    auto mainCell = column(162);
    layoutFader(*dryMainFader_, mainCell.removeFromLeft(90));
    dryMainShape_->button.setBounds(mainCell.withSizeKeepingCentre(mainCell.getWidth() - 2, 24));
    auto scCell = inner;
    layoutFader(*drySidechainFader_, scCell.removeFromLeft(90));
    drySidechainShape_->button.setBounds(scCell.withSizeKeepingCentre(scCell.getWidth() - 2, 24));

    // Envelope knobs: Attack, Release, Link.
    auto knobs = bounds.reduced(8).withTrimmedTop(10);
    const int kw = knobs.getWidth() / 3;
    for (auto* k : {attackKnob_.get(), releaseKnob_.get(), linkKnob_.get()})
        layoutLabelled(k->label, k->slider, knobs.removeFromLeft(kw).reduced(2), true);
}
