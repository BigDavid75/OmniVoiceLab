#pragma once
#include "GraphEditorComponent.h"

namespace omni::at
{
class GraphModeView : public juce::Component, private juce::Timer
{
public:
    explicit GraphModeView (OmniVoiceProcessor& p);
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    void timerCallback() override;
    void selectTool (GraphEditorComponent::Tool t);

    OmniVoiceProcessor& proc;
    GraphEditorComponent editor;
    juce::TextButton trackPitch { "TRACK PITCH" }, makeNotes { "MAKE NOTES" }, clear { "CLEAR" },
                     selectTool_ { "SELECT" }, lineTool { "LINE" }, curveTool { "CURVE" }, noteTool { "NOTE" },
                     undo { "UNDO" }, redo { "REDO" }, zoomInX { "X +" }, zoomOutX { "X -" }, zoomInY { "Y +" }, zoomOutY { "Y -" },
                     followButton { "FOLLOW" }, fitButton { "FIT" };
    juce::Slider graphRetune, transpose;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> retuneAtt, transposeAtt;
    juce::Label retuneLabel { {}, "GRAPH RETUNE" }, transposeLabel { {}, "TRANSPOSE" }, status;
};
} // namespace omni::at
