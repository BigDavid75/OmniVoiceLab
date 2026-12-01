#include "CustomLookAndFeel.h"

namespace omni::at
{
CustomLookAndFeel::CustomLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Colours::chassis);
    setColour (juce::Slider::textBoxTextColourId, Colours::ink);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::rotarySliderFillColourId, Colours::blue);
    setColour (juce::Label::textColourId, Colours::ink);
    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0e1015));
    setColour (juce::ComboBox::outlineColourId, Colours::edge);
    setColour (juce::ComboBox::textColourId, Colours::ink);
    setColour (juce::ComboBox::arrowColourId, Colours::dim);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff161a21));
    setColour (juce::PopupMenu::textColourId, Colours::ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Colours::blue.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::TextButton::buttonColourId, Colours::panel2);
    setColour (juce::TextButton::buttonOnColourId, Colours::blue);
    setColour (juce::TextButton::textColourOffId, Colours::ink);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
}

void CustomLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) / 2.0f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const auto accent = s.findColour (juce::Slider::rotarySliderFillColourId);
    const float arcW = juce::jmax (2.5f, radius * 0.09f);

    juce::Path track;
    track.addCentredArc (c.x, c.y, radius - arcW, radius - arcW, 0, start, end, true);
    g.setColour (juce::Colour (0xff262b35));
    g.strokePath (track, juce::PathStrokeType (arcW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const bool bipolar = s.getProperties()["bipolar"];
    const float from = bipolar ? (start + end) / 2.0f : start;
    juce::Path value;
    value.addCentredArc (c.x, c.y, radius - arcW, radius - arcW, 0, juce::jmin (from, angle), juce::jmax (from, angle), true);
    g.setColour (accent.withAlpha (0.35f));
    g.strokePath (value, juce::PathStrokeType (arcW * 2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (accent);
    g.strokePath (value, juce::PathStrokeType (arcW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float body = radius - arcW * 2.6f;
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a414e), c.x - body * 0.4f, c.y - body * 0.6f,
                                             juce::Colour (0xff0e1014), c.x + body, c.y + body, true));
    g.fillEllipse (c.x - body, c.y - body, body * 2, body * 2);
    g.setColour (juce::Colour (0xff3b4250));
    g.drawEllipse (c.x - body, c.y - body, body * 2, body * 2, 1.0f);
    juce::Path pointer;
    pointer.addRoundedRectangle (-1.5f, -body + 3.0f, 3.0f, body * 0.55f, 1.5f);
    g.setColour (juce::Colours::white.withAlpha (0.92f));
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (c.x, c.y));
}

void CustomLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                          juce::Slider::SliderStyle, juce::Slider& s)
{
    const auto r = juce::Rectangle<float> ((float) x, (float) y + h * 0.5f - 2.5f, (float) w, 5.0f);
    g.setColour (juce::Colour (0xff0b0d11));
    g.fillRoundedRectangle (r, 2.5f);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
    g.fillRoundedRectangle (r.withRight (pos), 2.5f);
    g.setColour (juce::Colours::white);
    g.fillEllipse (pos - 6.0f, r.getCentreY() - 6.0f, 12.0f, 12.0f);
}

void CustomLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool highlighted, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    const auto accent = b.findColour (juce::TextButton::buttonOnColourId);
    const float corner = juce::jmin (6.0f, r.getHeight() / 2.0f);
    if (on)
    {
        g.setColour (accent.withAlpha (0.22f));
        g.fillRoundedRectangle (r, corner);
        g.setColour (accent);
        g.drawRoundedRectangle (r, corner, 1.2f);
    }
    else
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff262b34), 0, r.getY(), juce::Colour (0xff1b1f26), 0, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (highlighted ? juce::Colour (0xff4b5363) : juce::Colour (0xff353b47));
        g.drawRoundedRectangle (r, corner, 1.0f);
    }
    if (down)
    {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRoundedRectangle (r, corner);
    }
}

void CustomLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.getToggleState() ? juce::Colours::white : (b.isEnabled() ? Colours::ink : Colours::dim));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1);
}

void CustomLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour (Colours::dim);
    g.fillPath (arrow);
}

juce::Label* CustomLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (juce::Font (juce::FontOptions (11.5f)));
    l->setColour (juce::Label::textColourId, Colours::dim);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

//==============================================================================
LabeledKnob::LabeledKnob (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& cap,
                          std::function<juce::String (double)> format, juce::Colour accent)
    : caption (cap)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, true, 90, 16);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setVelocityBasedMode (false);
    slider.setMouseDragSensitivity (220);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, id, slider);
    if (format) slider.textFromValueFunction = std::move (format);
    slider.updateText();
}

void LabeledKnob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (18);
    slider.setBounds (r);
}

void LabeledKnob::paint (juce::Graphics& g)
{
    g.setColour (Colours::ink);
    g.setFont (juce::Font (juce::FontOptions (12.5f, juce::Font::bold)));
    g.drawText (caption, getLocalBounds().removeFromTop (18), juce::Justification::centred);
}

//==============================================================================
SegmentedChoice::SegmentedChoice (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::StringArray& labels, juce::Colour accent)
{
    auto* prm = s.getParameter (id);
    jassert (prm != nullptr);
    for (int i = 0; i < labels.size(); ++i)
    {
        auto* b = buttons.add (new juce::TextButton (labels[i]));
        b->setColour (juce::TextButton::buttonOnColourId, accent);
        b->setClickingTogglesState (false);
        b->onClick = [this, i] { if (attachment) attachment->setValueAsCompleteGesture ((float) i); };
        addAndMakeVisible (b);
    }
    attachment = std::make_unique<juce::ParameterAttachment> (*prm, [this] (float v) { update (v); });
    attachment->sendInitialUpdate();
}

void SegmentedChoice::update (float v)
{
    const int idx = juce::roundToInt (v);
    for (int i = 0; i < buttons.size(); ++i) buttons[i]->setToggleState (i == idx, juce::dontSendNotification);
    if (onChange) onChange (idx);
}

void SegmentedChoice::resized()
{
    auto r = getLocalBounds();
    const int w = r.getWidth() / juce::jmax (1, buttons.size());
    for (auto* b : buttons) b->setBounds (r.removeFromLeft (w).reduced (1, 0));
}

//==============================================================================
ParamToggle::ParamToggle (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& label, juce::Colour accent)
    : juce::TextButton (label)
{
    setClickingTogglesState (true);
    setColour (juce::TextButton::buttonOnColourId, accent);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (s, id, *this);
}
} // namespace omni::at
