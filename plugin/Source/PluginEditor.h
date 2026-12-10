#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"
#include "AutoTune/UI/AutoTuneEditorComponent.h"

/** Hosts the React UI (bundled into the binary) in a native WebView and bridges it to the processor:
      UI  -> C++ : "ready", "setParam", "uiState", "openAudioSettings"
      C++ -> UI  : "init", "params", "telemetry"                                              */
class OmniVoiceEditor : public juce::AudioProcessorEditor,      // a juce::Component
                        public juce::DragAndDropContainer,       // external file drag into the DAW timeline
                        private juce::Timer,
                        private juce::ChangeListener
{
public:
    explicit OmniVoiceEditor (OmniVoiceProcessor&);
    ~OmniVoiceEditor() override;

    void resized() override;
    void paint (juce::Graphics& g) override;

    // Native Metamorph dock (below the WebView): Record / Processing... / Drag Me
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint (dockBounds()); }
    void handleMorphCommand (const juce::String& cmd);
    juce::var morphTelemetry();

    juce::Rectangle<int> dockBounds() const;
    juce::Rectangle<int> recordButtonBounds() const;
    juce::Rectangle<int> dragHandleBounds() const;
    juce::Rectangle<int> secondaryButtonBounds() const;
    bool dragStarted = false, hoverDrag = false;

    // Auto-Tune Pro native editor (replaces the rack WebView while open)
    void showAutoTune (bool show);
    std::unique_ptr<omni::at::AutoTuneEditorComponent> autoTuneView;
    juce::WebBrowserComponent::Options makeOptions();
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    void handleReady();
    void handleSetParam (const juce::var& e);
    juce::var paramSnapshot (bool onlyChanged);
    juce::var buildTelemetry();
    juce::var level (const omni::ScopeBuffer& s);
    juce::Array<juce::var> spectrum (const omni::ScopeBuffer& a, const omni::ScopeBuffer* b, std::vector<float>& smooth, float smoothing);

    OmniVoiceProcessor& proc;
    juce::WebBrowserComponent browser;

    std::map<juce::String, float> lastSent;
    std::map<juce::String, double> gestureUntil; // auto-ended host gestures for UI edits
    int lastPitchRead = 0;
    bool uiReady = false;

    juce::dsp::FFT fft { 11 }; // 2048
    juce::dsp::WindowingFunction<float> window { 2048, juce::dsp::WindowingFunction<float>::blackman };
    std::vector<float> fftData = std::vector<float> (4096, 0.0f), tmpA = std::vector<float> (2048), tmpB = std::vector<float> (2048);
    std::vector<float> smoothOut = std::vector<float> (1024, 0.0f), smoothMorph = std::vector<float> (1024, 0.0f);

    juce::ComponentBoundsConstrainer constrainer;

    // Artist Signature Engine bridge
    void handleSignatureCommand (const juce::var& e);
    void chooseFile (const juce::String& title, const juce::String& patterns, bool save, std::function<void (const juce::File&)> done);
    juce::var signatureLive();
    std::unique_ptr<juce::FileChooser> fileChooser;
    uint32_t sentSignatureVersion = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniVoiceEditor)
};
