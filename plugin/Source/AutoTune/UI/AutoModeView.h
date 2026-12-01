#pragma once
#include "CustomLookAndFeel.h"
#include "../../PluginProcessor.h"

namespace omni::at
{
/** Real-time pitch correction display: incoming (orange) vs corrected (cyan) pitch, target lane, cents meter. */
class PitchCorrectionVisualizer : public juce::Component, private juce::Timer
{
public:
    explicit PitchCorrectionVisualizer (OmniVoiceProcessor& p);
    void paint (juce::Graphics& g) override;

private:
    void timerCallback() override { repaint(); }
    OmniVoiceProcessor& proc;
    float centre = 64.0f, meter = 0.0f;
};

/** 12-note (or 78-note) keyboard filter: click a key to cycle On -> Bypass -> Remove. */
class KeyboardFilter : public juce::Component, private juce::Timer
{
public:
    explicit KeyboardFilter (OmniVoiceProcessor& p);
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void setFullRange (bool full) { fullRange = full; repaint(); }
    bool isFullRange() const noexcept { return fullRange; }

private:
    void timerCallback() override { repaint(); }
    int noteAt (juce::Point<float> p) const;
    juce::Rectangle<float> keyBounds (int midi, bool& black) const;
    NoteState stateOf (int midi) const;
    void cycle (int midi);

    OmniVoiceProcessor& proc;
    bool fullRange = false;
};

/** Expandable synthetic vibrato panel. */
class VibratoPanel : public juce::Component
{
public:
    explicit VibratoPanel (juce::AudioProcessorValueTreeState& s);
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    LabeledKnob rate, depth, formant, amp, delay, onset;
};

class AutoModeView : public juce::Component
{
public:
    explicit AutoModeView (OmniVoiceProcessor& p);
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    OmniVoiceProcessor& proc;
    PitchCorrectionVisualizer visualizer;
    LabeledKnob retune, flex, humanize, transpose, throat;
    ParamToggle formant, naturalVibrato, midiTarget, octaveSync;
    KeyboardFilter keyboard;
    juce::TextButton rangeButton { "78-NOTE" }, vibratoButton { "VIBRATO" };
    VibratoPanel vibrato;
};
} // namespace omni::at
