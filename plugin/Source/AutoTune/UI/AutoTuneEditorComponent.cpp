#include "AutoTuneEditorComponent.h"

namespace omni::at
{
AutoTuneHeader::AutoTuneHeader (OmniVoiceProcessor& p, std::function<void()> onBack)
    : proc (p),
      power (p.apvts, "tune_on", "ON"),
      mode (p.apvts, "tune_mode", { "AUTO", "GRAPH" }),
      quality (p.apvts, "tune_quality", { "LOW LATENCY", "HIGH QUALITY" }, Colours::cyan),
      style (p.apvts, "tune_style", { "MODERN", "CLASSIC" }, Colours::amber)
{
    back.onClick = std::move (onBack);
    autoDetect.onClick = [this] { proc.startAutoDetect(); };
    abButton.onClick = [this] { proc.toggleAB(); };
    for (juce::Component* c : { (juce::Component*) &back, (juce::Component*) &power, (juce::Component*) &mode,
                                (juce::Component*) &quality, (juce::Component*) &style, (juce::Component*) &key,
                                (juce::Component*) &scale, (juce::Component*) &input, (juce::Component*) &autoDetect,
                                (juce::Component*) &abButton, (juce::Component*) &latency })
        addAndMakeVisible (c);
    auto fill = [&p] (juce::ComboBox& box, const char* id) {
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id))) box.addItemList (c->choices, 1);
    };
    fill (key, "tune_key");
    fill (scale, "tune_scale");
    fill (input, "tune_input");
    keyAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "tune_key", key);
    scaleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "tune_scale", scale);
    inputAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "tune_input", input);
    latency.setFont (juce::Font (juce::FontOptions (10.5f)));
    latency.setColour (juce::Label::textColourId, Colours::dim);
    latency.setJustificationType (juce::Justification::centredRight);
    abButton.setColour (juce::TextButton::buttonOnColourId, Colours::amber);
    startTimerHz (8);
}

void AutoTuneHeader::timerCallback()
{
    const bool detecting = proc.isAutoDetecting();
    autoDetect.setButtonText (detecting ? "LISTENING..." : "AUTO-DETECT");
    autoDetect.setToggleState (detecting, juce::dontSendNotification);
    abButton.setButtonText (proc.isABStateB() ? "B" : "A");
    abButton.setToggleState (proc.isABStateB(), juce::dontSendNotification);
    const double sr = proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0;
    latency.setText ("Latency " + juce::String (proc.getAutoTuneLatency() / sr * 1000.0, 1) + " ms", juce::dontSendNotification);
}

void AutoTuneHeader::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d2129), 0, r.getY(), juce::Colour (0xff15181e), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (Colours::edge);
    g.drawRoundedRectangle (r, 10.0f, 1.0f);
    g.setColour (juce::Colours::white);
    g.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
    if (showTitle) g.drawText ("AUTO-TUNE PRO", juce::Rectangle<int> (92, 0, 150, getHeight()), juce::Justification::centredLeft);
}

void AutoTuneHeader::resized()
{
    auto r = getLocalBounds().reduced (10, 9);
    showTitle = r.getWidth() > 1290;
    back.setBounds (r.removeFromLeft (70));
    if (showTitle) r.removeFromLeft (150);
    r.removeFromLeft (8);
    power.setBounds (r.removeFromLeft (40));
    r.removeFromLeft (8);
    mode.setBounds (r.removeFromLeft (128));
    r.removeFromLeft (8);
    quality.setBounds (r.removeFromLeft (196));
    r.removeFromLeft (6);
    style.setBounds (r.removeFromLeft (136));
    r.removeFromLeft (10);
    key.setBounds (r.removeFromLeft (56));
    r.removeFromLeft (4);
    scale.setBounds (r.removeFromLeft (120));
    r.removeFromLeft (10);
    input.setBounds (r.removeFromLeft (104));
    r.removeFromLeft (4);
    autoDetect.setBounds (r.removeFromLeft (100));
    r.removeFromLeft (6);
    abButton.setBounds (r.removeFromLeft (32));
    latency.setBounds (r);
}

//==============================================================================
AutoTuneEditorComponent::AutoTuneEditorComponent (OmniVoiceProcessor& p, std::function<void()> onBack)
    : header (p, std::move (onBack)), autoView (p), graphView (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (header);
    addAndMakeVisible (autoView);
    addChildComponent (graphView);
    header.modeTabs().onChange = [this] (int m) {
        autoView.setVisible (m == 0);
        graphView.setVisible (m == 1);
    };
    const bool graph = p.apvts.getRawParameterValue ("tune_mode")->load() > 0.5f;
    autoView.setVisible (! graph);
    graphView.setVisible (graph);
    setWantsKeyboardFocus (false);
}

AutoTuneEditorComponent::~AutoTuneEditorComponent() { setLookAndFeel (nullptr); }

void AutoTuneEditorComponent::resized()
{
    auto r = getLocalBounds().reduced (8);
    header.setBounds (r.removeFromTop (52));
    r.removeFromTop (6);
    autoView.setBounds (r);
    graphView.setBounds (r);
}
} // namespace omni::at
