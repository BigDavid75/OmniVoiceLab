#pragma once
#include "CustomLookAndFeel.h"
#include "../../PluginProcessor.h"
#include <set>

namespace omni::at
{
/** Auto-Tune Pro style pitch-vs-time editor synchronised with the DAW playhead.

    Tools: Select (move notes vertically - semitone snap, Shift = free cents; drag edges to trim;
    Delete removes), Line (click-drag a straight pitch ramp), Curve (freehand pitch envelope),
    Note (draw a new Note Object). Wheel scrolls pitch, Shift+wheel scrolls time,
    Ctrl/Cmd+wheel zooms time. Every edit is one juce::UndoManager transaction. */
class GraphEditorComponent : public juce::Component, private juce::Timer
{
public:
    enum class Tool { Select, Line, Curve, Note };

    explicit GraphEditorComponent (OmniVoiceProcessor& p);

    void setTool (Tool t) { tool = t; setMouseCursor (t == Tool::Select ? juce::MouseCursor::NormalCursor : juce::MouseCursor::CrosshairCursor); }
    Tool getTool() const noexcept { return tool; }
    void setFollow (bool f) noexcept { follow = f; }
    void zoomTime (float factor);
    void zoomPitch (float factor);
    void deleteSelection();
    void showCaptured();

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    bool keyPressed (const juce::KeyPress& k) override;

private:
    void timerCallback() override;
    float xOf (double seconds) const noexcept;
    double secondsAt (float x) const noexcept;
    float yOf (float midi) const noexcept;
    float midiAt (float y) const noexcept;
    int frameAt (float x) const noexcept { return (int) std::floor (secondsAt (x) / kFrameSeconds); }
    juce::Rectangle<float> noteRect (const NoteObject& n) const;
    int hitNote (juce::Point<float> p, int& edge) const; // edge: -1 left, 0 body, 1 right
    juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat().withTrimmedLeft ((float) kGutter); }
    void changed();

    static constexpr int kGutter = 56;
    OmniVoiceProcessor& proc;
    GraphTimelineData& data;
    Tool tool = Tool::Select;
    bool follow = true;
    double viewStart = 0.0, viewSeconds = 8.0;
    float midiTop = 76.0f, semis = 24.0f;
    std::set<int> selection;
    uint32_t lastVersion = 0;

    // gesture state
    GraphTimelineData::Edits gestureBefore;
    bool gestureActive = false;
    int dragNote = -1, dragEdge = 0;
    float dragStartMidi = 0.0f;
    std::vector<NoteObject> dragOriginals;
    juce::Point<float> downPos;
    std::vector<CurvePoint> stroke;
    juce::Point<float> lineEnd;
};
} // namespace omni::at
