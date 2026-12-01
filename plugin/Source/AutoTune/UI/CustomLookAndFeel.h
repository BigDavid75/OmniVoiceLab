#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace omni::at
{
namespace Colours
{
    inline const juce::Colour chassis { 0xff12151b }, panel { 0xff1a1e26 }, panel2 { 0xff20252f }, edge { 0xff2b313d },
                              ink { 0xffc9d1dc }, dim { 0xff7d8796 }, blue { 0xff3aa8ff }, cyan { 0xff56e1f0 },
                              orange { 0xfff5a33a }, red { 0xffff4d5a }, amber { 0xfff5c43a }, green { 0xff5be38e };
}

/** Dark rack look shared by every Auto-Tune Pro view: glowing arc knobs, flat pill buttons, dark combos. */
class CustomLookAndFeel : public juce::LookAndFeel_V4
{
public:
    CustomLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (13.0f)); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::Font (juce::FontOptions (juce::jmin (13.5f, h * 0.5f), juce::Font::bold)); }
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

/** Rotary knob + caption + value read-out, attached to an APVTS parameter. */
class LabeledKnob : public juce::Component
{
public:
    LabeledKnob (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& caption,
                 std::function<juce::String (double)> format, juce::Colour accent = Colours::blue);
    void resized() override;
    void paint (juce::Graphics& g) override;

    juce::Slider slider;

private:
    juce::String caption;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

/** Two-or-more segment selector bound to a choice parameter (e.g. AUTO | GRAPH). */
class SegmentedChoice : public juce::Component
{
public:
    SegmentedChoice (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::StringArray& labels,
                     juce::Colour accent = Colours::blue);
    void resized() override;
    std::function<void (int)> onChange;

private:
    void update (float value);
    juce::OwnedArray<juce::TextButton> buttons;
    std::unique_ptr<juce::ParameterAttachment> attachment;
};

/** Toggle button bound to a bool parameter, drawn as a pill. */
class ParamToggle : public juce::TextButton
{
public:
    ParamToggle (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& label, juce::Colour accent = Colours::blue);

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};
} // namespace omni::at
