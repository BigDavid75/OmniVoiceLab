#include "GraphModeView.h"

namespace omni::at
{
GraphModeView::GraphModeView (OmniVoiceProcessor& p) : proc (p), editor (p)
{
    addAndMakeVisible (editor);
    for (auto* b : { &trackPitch, &makeNotes, &clear, &selectTool_, &lineTool, &curveTool, &noteTool, &undo, &redo,
                     &zoomInX, &zoomOutX, &zoomInY, &zoomOutY, &followButton, &fitButton })
        addAndMakeVisible (b);

    trackPitch.setClickingTogglesState (true);
    trackPitch.setColour (juce::TextButton::buttonOnColourId, Colours::red);
    trackPitch.onClick = [this] { proc.setTrackPitch (trackPitch.getToggleState()); };
    makeNotes.onClick = [this] {
        const int n = proc.makeGraphNotes();
        status.setText (juce::String (n) + " notes created", juce::dontSendNotification);
        editor.showCaptured();
    };
    clear.onClick = [this] { proc.clearGraph(); status.setText ("Graph cleared (notes/curves undoable)", juce::dontSendNotification); };

    for (auto* b : { &selectTool_, &lineTool, &curveTool, &noteTool })
    {
        b->setRadioGroupId (101);
        b->setClickingTogglesState (true);
    }
    selectTool_.onClick = [this] { selectTool (GraphEditorComponent::Tool::Select); };
    lineTool.onClick = [this] { selectTool (GraphEditorComponent::Tool::Line); };
    curveTool.onClick = [this] { selectTool (GraphEditorComponent::Tool::Curve); };
    noteTool.onClick = [this] { selectTool (GraphEditorComponent::Tool::Note); };
    selectTool_.setToggleState (true, juce::dontSendNotification);

    undo.onClick = [this] { proc.getGraphUndo().undo(); proc.graphEdited(); editor.repaint(); };
    redo.onClick = [this] { proc.getGraphUndo().redo(); proc.graphEdited(); editor.repaint(); };
    zoomInX.onClick = [this] { editor.zoomTime (0.7f); };
    zoomOutX.onClick = [this] { editor.zoomTime (1.4f); };
    zoomInY.onClick = [this] { editor.zoomPitch (0.75f); };
    zoomOutY.onClick = [this] { editor.zoomPitch (1.33f); };
    fitButton.onClick = [this] { editor.showCaptured(); };
    followButton.setClickingTogglesState (true);
    followButton.setToggleState (true, juce::dontSendNotification);
    followButton.onClick = [this] { editor.setFollow (followButton.getToggleState()); };

    for (auto* s : { &graphRetune, &transpose })
    {
        s->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, true, 64, 18);
        addAndMakeVisible (s);
    }
    retuneAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "tune_graphRetune", graphRetune);
    transposeAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "tune_pitch", transpose);
    graphRetune.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (Map::retuneMs ((float) v))) + " ms"; };
    transpose.textFromValueFunction = [] (double v) { const int st = juce::roundToInt (v); return (st > 0 ? "+" : "") + juce::String (st) + " st"; };
    graphRetune.updateText();
    transpose.updateText();
    for (auto* l : { &retuneLabel, &transposeLabel, &status })
    {
        l->setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
        l->setColour (juce::Label::textColourId, Colours::dim);
        addAndMakeVisible (l);
    }
    startTimerHz (10);
}

void GraphModeView::selectTool (GraphEditorComponent::Tool t) { editor.setTool (t); }

void GraphModeView::timerCallback()
{
    trackPitch.setToggleState (proc.isTrackingPitch(), juce::dontSendNotification);
    undo.setEnabled (proc.getGraphUndo().canUndo());
    redo.setEnabled (proc.getGraphUndo().canRedo());
    const auto& tl = proc.getTimeline();
    if (proc.isTrackingPitch() && ! tl.isPlaying.load())
        status.setText ("Track Pitch armed - start DAW playback", juce::dontSendNotification);
    else if (proc.isTrackingPitch())
        status.setText ("Tracking pitch...  " + juce::String (tl.positionSeconds.load(), 1) + " s", juce::dontSendNotification);
}

void GraphModeView::paint (juce::Graphics& g)
{
    g.setColour (Colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 10.0f);
}

void GraphModeView::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto strip = r.removeFromBottom (36);
    auto bar = r.removeFromLeft (118);
    r.removeFromLeft (8);
    editor.setBounds (r);

    auto row = [&bar] (int h) { auto x = bar.removeFromTop (h); bar.removeFromTop (5); return x; };
    trackPitch.setBounds (row (36));
    makeNotes.setBounds (row (32));
    bar.removeFromTop (8);
    selectTool_.setBounds (row (28));
    lineTool.setBounds (row (28));
    curveTool.setBounds (row (28));
    noteTool.setBounds (row (28));
    bar.removeFromTop (8);
    auto ur = row (28);
    undo.setBounds (ur.removeFromLeft (ur.getWidth() / 2).reduced (0, 0).withTrimmedRight (2));
    redo.setBounds (ur.withTrimmedLeft (2));
    auto zx = row (26);
    zoomOutX.setBounds (zx.removeFromLeft (zx.getWidth() / 2).withTrimmedRight (2));
    zoomInX.setBounds (zx.withTrimmedLeft (2));
    auto zy = row (26);
    zoomOutY.setBounds (zy.removeFromLeft (zy.getWidth() / 2).withTrimmedRight (2));
    zoomInY.setBounds (zy.withTrimmedLeft (2));
    auto fr = row (26);
    followButton.setBounds (fr.removeFromLeft (fr.getWidth() * 3 / 5).withTrimmedRight (2));
    fitButton.setBounds (fr.withTrimmedLeft (2));
    clear.setBounds (bar.removeFromBottom (26));

    strip.removeFromLeft (126);
    retuneLabel.setBounds (strip.removeFromLeft (104));
    graphRetune.setBounds (strip.removeFromLeft (220).reduced (0, 6));
    strip.removeFromLeft (20);
    transposeLabel.setBounds (strip.removeFromLeft (84));
    transpose.setBounds (strip.removeFromLeft (220).reduced (0, 6));
    status.setBounds (strip.reduced (12, 0));
}
} // namespace omni::at
