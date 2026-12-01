#include "AutoModeView.h"
#include "../DSP/AutoQuantizer.h"

namespace omni::at
{
namespace
{
const char* kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
juce::String noteName (int midi) { return juce::String (kNames[((midi % 12) + 12) % 12]) + juce::String (midi / 12 - 1); }
bool isBlack (int midi) { const int pc = midi % 12; return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
juce::String fmtMs (double v) { const auto ms = Map::retuneMs ((float) v); return ms < 0.5f ? "0 ms" : juce::String (ms, ms < 10 ? 1 : 0) + " ms"; }
juce::String fmtPct (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; }
} // namespace

//==============================================================================
PitchCorrectionVisualizer::PitchCorrectionVisualizer (OmniVoiceProcessor& p) : proc (p) { startTimerHz (30); }

void PitchCorrectionVisualizer::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff10141a));
    g.fillRoundedRectangle (r, 6.0f);
    auto meterArea = r.removeFromRight (64.0f).reduced (8.0f, 10.0f);
    auto plot = r.reduced (6.0f);

    const auto& hist = proc.getVisHistory();
    // follow the voice
    float latest = 0;
    for (auto it = hist.rbegin(); it != hist.rend(); ++it)
        if (it->out > 0) { latest = it->out; break; }
    if (latest > 0) centre += (latest - centre) * 0.08f;
    const float span = 14.0f, lo = centre - span / 2;
    auto yOf = [&] (float midi) { return plot.getBottom() - (midi - lo) / span * plot.getHeight(); };

    // scale-highlighted note lanes
    const auto& s = proc.apvts;
    const int key = (int) s.getRawParameterValue ("tune_key")->load();
    const auto mask = Scales::mask ((int) s.getRawParameterValue ("tune_scale")->load());
    for (int n = (int) std::floor (lo); n <= (int) std::ceil (lo + span); ++n)
    {
        const bool inScale = (mask >> (((n - key) % 12 + 12) % 12)) & 1u;
        const float y = yOf ((float) n);
        g.setColour (inScale ? juce::Colour (0x2256e1f0) : juce::Colour (0x0affffff));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        if (inScale)
        {
            g.setColour (Colours::dim);
            g.setFont (juce::Font (juce::FontOptions (10.0f)));
            g.drawText (noteName (n), juce::Rectangle<float> (plot.getX() + 2, y - 12, 40, 12), juce::Justification::left);
        }
    }

    // traces
    const int count = juce::jmin ((int) hist.size(), 600);
    if (count > 1)
    {
        const float dx = plot.getWidth() / 600.0f;
        auto trace = [&] (auto member, juce::Colour c, float width) {
            juce::Path path;
            bool pen = false;
            for (int i = 0; i < count; ++i)
            {
                const auto& v = hist[hist.size() - (size_t) count + (size_t) i];
                const float m = v.*member;
                if (m <= 0) { pen = false; continue; }
                const float x = plot.getRight() - (float) (count - i) * dx, y = yOf (m);
                if (! pen) path.startNewSubPath (x, y); else path.lineTo (x, y);
                pen = true;
            }
            g.setColour (c.withAlpha (0.35f));
            g.strokePath (path, juce::PathStrokeType (width * 2.5f));
            g.setColour (c);
            g.strokePath (path, juce::PathStrokeType (width));
        };
        // target lane
        for (int i = 0; i < count; ++i)
        {
            const auto& v = hist[hist.size() - (size_t) count + (size_t) i];
            if (v.target <= 0) continue;
            g.setColour (Colours::blue.withAlpha (0.13f));
            g.fillRect (plot.getRight() - (float) (count - i) * dx, yOf (v.target) - 5, dx + 0.5f, 10.0f);
        }
        trace (&VisPoint::raw, Colours::orange, 1.6f);
        trace (&VisPoint::out, Colours::cyan, 2.2f);
    }
    g.setColour (Colours::dim);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText ("INPUT", plot.removeFromTop (14).removeFromRight (120), juce::Justification::right);
    g.setColour (Colours::orange);
    g.fillRect (plot.getRight() - 160.0f, plot.getY() - 9.0f, 10.0f, 3.0f);
    g.setColour (Colours::cyan);
    g.drawText ("CORRECTED", juce::Rectangle<float> (plot.getRight() - 120, plot.getY() + 2, 120, 14), juce::Justification::right);

    // cents deviation meter (-50 .. +50)
    const float cents = juce::jlimit (-50.0f, 50.0f, proc.getCentsDeviation());
    meter += (cents - meter) * 0.25f;
    g.setColour (juce::Colour (0xff0b0d11));
    g.fillRoundedRectangle (meterArea, 4.0f);
    const float my = meterArea.getCentreY() - meter / 50.0f * meterArea.getHeight() / 2;
    g.setColour ((std::abs (meter) < 10 ? Colours::green : Colours::amber).withAlpha (0.85f));
    g.fillRect (meterArea.getX() + 3, juce::jmin (my, meterArea.getCentreY()), meterArea.getWidth() - 6, std::abs (my - meterArea.getCentreY()));
    g.setColour (juce::Colours::white);
    g.drawHorizontalLine ((int) meterArea.getCentreY(), meterArea.getX(), meterArea.getRight());
    g.setColour (Colours::dim);
    g.setFont (juce::Font (juce::FontOptions (9.5f)));
    g.drawText ("+50", meterArea.withHeight (12).translated (0, -12), juce::Justification::centred);
    g.drawText ("-50", meterArea.withTop (meterArea.getBottom()).withHeight (12), juce::Justification::centred);
    g.drawText (juce::String (juce::roundToInt (meter)) + "c", meterArea.withY (meterArea.getCentreY() + 4).withHeight (12), juce::Justification::centred);
}

//==============================================================================
KeyboardFilter::KeyboardFilter (OmniVoiceProcessor& p) : proc (p) { startTimerHz (15); }

NoteState KeyboardFilter::stateOf (int midi) const
{
    const bool sync = proc.apvts.getRawParameterValue ("tune_octaveSync")->load() > 0.5f;
    if (sync || ! fullRange) return (NoteState) juce::roundToInt (proc.apvts.getRawParameterValue ("tune_note" + juce::String (midi % 12))->load());
    return proc.getKeyboard().get (midi);
}

void KeyboardFilter::cycle (int midi)
{
    const auto next = (NoteState) (((int) stateOf (midi) + 1) % 3);
    const bool sync = proc.apvts.getRawParameterValue ("tune_octaveSync")->load() > 0.5f;
    if (sync || ! fullRange)
    {
        if (auto* prm = proc.apvts.getParameter ("tune_note" + juce::String (midi % 12)))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 ((float) (int) next));
            prm->endChangeGesture();
        }
    }
    else
        proc.getKeyboard().set (midi, next);
    repaint();
}

juce::Rectangle<float> KeyboardFilter::keyBounds (int midi, bool& black) const
{
    const int lo = fullRange ? kKeyboardLow : 60, count = fullRange ? kKeyboardNotes : 12;
    int whites = 0;
    for (int n = lo; n < lo + count; ++n) if (! isBlack (n)) ++whites;
    const float ww = (float) getWidth() / (float) whites, h = (float) getHeight();
    int wi = 0;
    for (int n = lo; n < midi; ++n) if (! isBlack (n)) ++wi;
    black = isBlack (midi);
    if (! black) return { wi * ww, 0, ww, h };
    return { wi * ww - ww * 0.32f, 0, ww * 0.64f, h * 0.6f };
}

int KeyboardFilter::noteAt (juce::Point<float> p) const
{
    const int lo = fullRange ? kKeyboardLow : 60, count = fullRange ? kKeyboardNotes : 12;
    bool black;
    for (int n = lo; n < lo + count; ++n) if (isBlack (n) && keyBounds (n, black).contains (p)) return n;
    for (int n = lo; n < lo + count; ++n) if (! isBlack (n) && keyBounds (n, black).contains (p)) return n;
    return -1;
}

void KeyboardFilter::mouseDown (const juce::MouseEvent& e)
{
    const int n = noteAt (e.position);
    if (n >= 0) cycle (n);
}

void KeyboardFilter::paint (juce::Graphics& g)
{
    const int lo = fullRange ? kKeyboardLow : 60, count = fullRange ? kKeyboardNotes : 12;
    const auto& s = proc.apvts;
    const int key = (int) s.getRawParameterValue ("tune_key")->load();
    const auto mask = Scales::mask ((int) s.getRawParameterValue ("tune_scale")->load());
    const auto& hist = proc.getVisHistory();
    const int sung = hist.empty() || hist.back().target <= 0 ? -1 : juce::roundToInt (hist.back().target);

    for (int pass = 0; pass < 2; ++pass)
        for (int n = lo; n < lo + count; ++n)
        {
            bool black;
            const auto r = keyBounds (n, black);
            if ((pass == 0) == black) continue;
            const bool inScale = (mask >> (((n - key) % 12 + 12) % 12)) & 1u;
            const auto st = stateOf (n);
            juce::Colour fill = black ? juce::Colour (0xff1b1f27) : juce::Colour (0xffd9dee6);
            if (! inScale) fill = black ? juce::Colour (0xff111318) : juce::Colour (0xff6b7280);
            if (st == NoteState::Bypass) fill = Colours::amber.withAlpha (black ? 0.7f : 0.85f);
            if (st == NoteState::Remove) fill = juce::Colour (0xff2a1418);
            const bool active = sung >= 0 && (fullRange ? n == sung : n % 12 == sung % 12);
            if (active) fill = Colours::cyan;
            g.setColour (fill);
            g.fillRoundedRectangle (r.reduced (0.6f), 2.5f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawRoundedRectangle (r.reduced (0.6f), 2.5f, 1.0f);
            if (st == NoteState::Remove)
            {
                g.setColour (Colours::red);
                const auto c = r.reduced (r.getWidth() * 0.28f).withHeight (juce::jmin (r.getWidth() * 0.44f, r.getHeight() * 0.3f)).withY (r.getBottom() - r.getWidth() * 0.6f);
                g.drawLine ({ c.getTopLeft(), c.getBottomRight() }, 1.8f);
                g.drawLine ({ c.getTopRight(), c.getBottomLeft() }, 1.8f);
            }
            if (! black && (! fullRange || n % 12 == 0))
            {
                g.setColour (juce::Colours::black.withAlpha (0.7f));
                g.setFont (juce::Font (juce::FontOptions (fullRange ? 8.5f : 11.0f, juce::Font::bold)));
                g.drawText (fullRange ? noteName (n) : juce::String (kNames[n % 12]), r.withTrimmedTop (r.getHeight() - 16), juce::Justification::centred);
            }
        }
}

//==============================================================================
VibratoPanel::VibratoPanel (juce::AudioProcessorValueTreeState& s)
    : rate (s, "tune_vibRate", "Rate", [] (double v) { return juce::String (Map::vibRateHz ((float) v), 1) + " Hz"; }, Colours::cyan),
      depth (s, "tune_vibDepth", "Pitch Amt", [] (double v) { return juce::String (juce::roundToInt (Map::vibCents ((float) v))) + " c"; }, Colours::cyan),
      formant (s, "tune_vibFormant", "Formant Var", fmtPct, Colours::cyan),
      amp (s, "tune_vibAmp", "Amplitude Var", fmtPct, Colours::cyan),
      delay (s, "tune_vibDelay", "Delay", [] (double v) { return juce::String (juce::roundToInt (Map::vibMs ((float) v))) + " ms"; }, Colours::cyan),
      onset (s, "tune_vibOnset", "Onset Rate", [] (double v) { return juce::String (juce::roundToInt (Map::vibMs ((float) v))) + " ms"; }, Colours::cyan)
{
    for (auto* k : { &rate, &depth, &formant, &amp, &delay, &onset }) addAndMakeVisible (k);
}

void VibratoPanel::paint (juce::Graphics& g)
{
    g.setColour (Colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    g.setColour (Colours::cyan.withAlpha (0.45f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void VibratoPanel::resized()
{
    auto r = getLocalBounds().reduced (10, 6);
    const int w = r.getWidth() / 6;
    for (auto* k : { &rate, &depth, &formant, &amp, &delay, &onset }) k->setBounds (r.removeFromLeft (w));
}

//==============================================================================
AutoModeView::AutoModeView (OmniVoiceProcessor& p)
    : proc (p), visualizer (p),
      retune (p.apvts, "tune_speed", "RETUNE SPEED", fmtMs, Colours::blue),
      flex (p.apvts, "tune_flex", "Flex-Tune", fmtPct),
      humanize (p.apvts, "tune_humanize", "Humanize", fmtPct),
      transpose (p.apvts, "tune_pitch", "Transpose", [] (double v) { const int st = juce::roundToInt (v); return (st > 0 ? "+" : "") + juce::String (st) + " st"; }),
      throat (p.apvts, "tune_throat", "Throat Length", [] (double v) { return juce::String (juce::roundToInt (Map::throat ((float) v) * 100.0f)) + "%"; }),
      formant (p.apvts, "tune_formant", "FORMANT"),
      naturalVibrato (p.apvts, "tune_vibrato", "NATURAL VIB"),
      midiTarget (p.apvts, "tune_midi", "MIDI TARGET", Colours::amber),
      octaveSync (p.apvts, "tune_octaveSync", "OCTAVE SYNC"),
      keyboard (p), vibrato (p.apvts)
{
    transpose.slider.getProperties().set ("bipolar", true);
    throat.slider.getProperties().set ("bipolar", true);
    for (juce::Component* c : { (juce::Component*) &visualizer, (juce::Component*) &retune, (juce::Component*) &flex,
                                (juce::Component*) &humanize, (juce::Component*) &transpose, (juce::Component*) &throat,
                                (juce::Component*) &formant, (juce::Component*) &naturalVibrato, (juce::Component*) &midiTarget,
                                (juce::Component*) &octaveSync, (juce::Component*) &keyboard, (juce::Component*) &rangeButton,
                                (juce::Component*) &vibratoButton })
        addAndMakeVisible (c);
    addChildComponent (vibrato);
    rangeButton.setClickingTogglesState (true);
    rangeButton.onClick = [this] { keyboard.setFullRange (rangeButton.getToggleState()); };
    vibratoButton.setClickingTogglesState (true);
    vibratoButton.setColour (juce::TextButton::buttonOnColourId, Colours::cyan);
    vibratoButton.onClick = [this] { vibrato.setVisible (vibratoButton.getToggleState()); resized(); };
}

void AutoModeView::paint (juce::Graphics& g)
{
    g.setColour (Colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 10.0f);
}

void AutoModeView::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto keys = r.removeFromBottom (juce::jmax (56, r.getHeight() / 8));
    auto keyCtl = r.removeFromBottom (32);
    if (vibrato.isVisible()) vibrato.setBounds (r.removeFromBottom (112).reduced (0, 4));
    auto knobs = r.removeFromBottom (juce::jlimit (150, 230, r.getHeight() * 2 / 5));
    visualizer.setBounds (r.reduced (0, 4));

    // large Retune Speed in the centre, flanked by Flex-Tune / Humanize and Transpose / Throat Length
    const int side = knobs.getWidth() / 8;
    auto left = knobs.removeFromLeft (side * 2), right = knobs.removeFromRight (side * 2);
    const int small = juce::jmin (side, (int) (knobs.getHeight() * 0.72f));
    auto place = [small] (LabeledKnob& k, juce::Rectangle<int> col) { k.setBounds (col.withSizeKeepingCentre (small, small + 34)); };
    place (flex, left.removeFromLeft (side));
    place (humanize, left);
    place (transpose, right.removeFromLeft (side));
    place (throat, right);
    retune.setBounds (knobs.withSizeKeepingCentre (juce::jmin (knobs.getWidth(), knobs.getHeight() + 10), knobs.getHeight()));

    const int bw = 110;
    rangeButton.setBounds (keyCtl.removeFromLeft (bw).reduced (2, 4));
    octaveSync.setBounds (keyCtl.removeFromLeft (bw + 10).reduced (2, 4));
    midiTarget.setBounds (keyCtl.removeFromLeft (bw + 10).reduced (2, 4));
    vibratoButton.setBounds (keyCtl.removeFromRight (bw).reduced (2, 4));
    naturalVibrato.setBounds (keyCtl.removeFromRight (bw + 10).reduced (2, 4));
    formant.setBounds (keyCtl.removeFromRight (bw + 10).reduced (2, 4));
    keyboard.setBounds (keys);
}
} // namespace omni::at
