#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"

/** Hosts the React UI (bundled into the binary) in a native WebView and bridges it to the processor:
      UI  -> C++ : "ready", "setParam", "uiState", "openAudioSettings"
      C++ -> UI  : "init", "params", "telemetry"                                              */
class OmniVoiceEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit OmniVoiceEditor (OmniVoiceProcessor&);
    ~OmniVoiceEditor() override;

    void resized() override;
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff12151b)); }

private:
    void timerCallback() override;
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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniVoiceEditor)
};
