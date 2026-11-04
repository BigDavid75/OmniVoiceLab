#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "Params.h"
#include "Telemetry.h"
#include "dsp/VocalPrep.h"
#include "dsp/PitchEngine.h"
#include "dsp/Metamorph.h"
#include "dsp/Mutator.h"
#include "dsp/Choir.h"

class OmniVoiceProcessor : public juce::AudioProcessor
{
public:
    OmniVoiceProcessor();
    ~OmniVoiceProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }

    /** UI-only state (preset name, macro pad positions, choir voice layout) as a JSON string. */
    juce::String getUiState() const;
    void setUiState (const juce::String& json);

    juce::AudioProcessorValueTreeState apvts;
    omni::Telemetry telemetry;
    omni::PitchRing pitchRing;
    omni::VoiceField voices;
    juce::AudioProcessLoadMeasurer loadMeasurer;

private:
    /** Raw parameter pointers, resolved once (no string lookups on the audio thread). */
    struct Raw
    {
        std::atomic<float>* bypass = nullptr;
        std::atomic<float>* input = nullptr;
        std::atomic<float>* output = nullptr;
        std::atomic<float>* prep_on = nullptr;
        std::atomic<float>* prep_gate = nullptr;
        std::atomic<float>* prep_deEss = nullptr;
        std::atomic<float>* prep_air = nullptr;
        std::atomic<float>* prep_lowCut = nullptr;
        std::atomic<float>* prep_presence = nullptr;
        std::atomic<float>* prep_warmth = nullptr;
        std::atomic<float>* tune_on = nullptr;
        std::atomic<float>* tune_speed = nullptr;
        std::atomic<float>* tune_flex = nullptr;
        std::atomic<float>* tune_vibrato = nullptr;
        std::atomic<float>* tune_key = nullptr;
        std::atomic<float>* tune_scale = nullptr;
        std::atomic<float>* tune_pitch = nullptr;
        std::atomic<float>* morph_on = nullptr;
        std::atomic<float>* morph_model = nullptr;
        std::atomic<float>* morph_amount = nullptr;
        std::atomic<float>* morph_rangeMatching = nullptr;
        std::atomic<float>* morph_transforming = nullptr;
        std::atomic<float>* mut_on = nullptr;
        std::atomic<float>* mut_ring = nullptr;
        std::atomic<float>* mut_mode = nullptr;
        std::atomic<float>* mut_shift = nullptr;
        std::atomic<float>* mut_amount = nullptr;
        std::atomic<float>* choir_on = nullptr;
        std::atomic<float>* choir_spread = nullptr;
        std::atomic<float>* choir_depth = nullptr;
        std::atomic<float>* choir_detune = nullptr;
        std::atomic<float>* choir_humanize = nullptr;
        std::atomic<float>* choir_mix = nullptr;
    } raw;
    static float v (const std::atomic<float>* a) noexcept { return a->load (std::memory_order_relaxed); }
    static bool b (const std::atomic<float>* a) noexcept { return a->load (std::memory_order_relaxed) > 0.5f; }

    omni::VocalPrep prep;
    omni::PitchEngine pitch;
    omni::Metamorph morph;
    omni::Mutator mutator;
    omni::Choir choir;
    juce::dsp::Limiter<float> limiter;
    omni::Smooth inGain, outGain, bypassMix;

    juce::AudioBuffer<float> mono, work, dryCopy;
    double sr = 44100.0;
    double ownClock = 0.0;

    mutable juce::CriticalSection uiLock;
    juce::String uiState;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniVoiceProcessor)
};
