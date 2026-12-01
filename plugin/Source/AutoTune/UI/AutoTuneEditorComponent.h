#pragma once
#include "AutoModeView.h"
#include "GraphModeView.h"

namespace omni::at
{
/** Persistent header: Auto/Graph tabs, LL/HQ, Classic/Modern, Key/Scale, Input Type + Auto-Detect, A/B. */
class AutoTuneHeader : public juce::Component, private juce::Timer
{
public:
    AutoTuneHeader (OmniVoiceProcessor& p, std::function<void()> onBack);
    void resized() override;
    void paint (juce::Graphics& g) override;
    SegmentedChoice& modeTabs() noexcept { return mode; }

private:
    void timerCallback() override;
    OmniVoiceProcessor& proc;
    juce::TextButton back { "< RACK" }, autoDetect { "AUTO-DETECT" }, abButton { "A" };
    ParamToggle power;
    SegmentedChoice mode, quality, style;
    juce::ComboBox key, scale, input;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> keyAtt, scaleAtt, inputAtt;
    juce::Label latency;
    bool showTitle = false;
};

/** Native Auto-Tune Pro editor shown in place of the rack UI. */
class AutoTuneEditorComponent : public juce::Component
{
public:
    AutoTuneEditorComponent (OmniVoiceProcessor& p, std::function<void()> onBack);
    ~AutoTuneEditorComponent() override;
    void resized() override;
    void paint (juce::Graphics& g) override { g.fillAll (Colours::chassis); }

private:
    CustomLookAndFeel lnf;
    AutoTuneHeader header;
    AutoModeView autoView;
    GraphModeView graphView;
};
} // namespace omni::at
