#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include "Params.h"
#include "Telemetry.h"
#include "dsp/VocalPrep.h"
#include "dsp/PitchEngine.h"
#include "AutoTune/DSP/AutoTuneEngine.h"
#include "AutoTune/Graph/GraphTimelineData.h"
#include "AutoTune/Graph/UndoableGraphActions.h"
#include "ai_engine/VoiceConversionEngine.h"
#include "dsp/Mutator.h"
#include "dsp/Choir.h"

class OmniVoiceProcessor : public juce::AudioProcessor,
                           public juce::ChangeBroadcaster // notifies the editor about Metamorph job changes
{
public:
    //==============================================================================
    // Metamorph: offline AI capture -> inference -> WAV workflow
    enum class MorphState : int { Idle = 0, Capturing, Processing, Ready, Error };

    struct MorphStatus
    {
        MorphState state = MorphState::Idle;
        double capturedSeconds = 0, maxSeconds = 0;
        float progress = 0;
        juce::String stage, engine, error;
        juce::File file, modelDirectory;
        bool auditioning = false;
    };

    //==============================================================================
    // Auto-Tune (Auto Mode + Graph Mode). All methods: message thread.
    omni::at::GraphTimelineData& getGraph() noexcept { return graph; }
    juce::UndoManager& getGraphUndo() noexcept { return graphUndo; }
    void graphEdited() noexcept { graphDirty.store (true); }   // any thread: re-render on the next sync
    void syncAutoTune();                                       // drain captures/visualizer, render Graph overrides
    void setTrackPitch (bool armed);
    bool isTrackingPitch() const noexcept { return autoTune.trackPitchArmed.load(); }
    int makeGraphNotes();
    void clearGraph();
    void startAutoDetect() noexcept { autoTune.requestAutoDetect(); }
    bool isAutoDetecting() const noexcept { return autoTune.isAutoDetecting(); }
    void toggleAB() { abState.toggle (apvts); }
    bool isABStateB() const noexcept { return abState.isB(); }
    omni::at::KeyboardState& getKeyboard() noexcept { return keyboard; }
    const omni::at::TimelineTracker& getTimeline() const noexcept { return autoTune.tracker; }
    float getCentsDeviation() const noexcept { return autoTune.lastCents.load(); }
    const std::vector<omni::at::VisPoint>& getVisHistory() const noexcept { return visHistory; }
    int getAutoTuneLatency() const noexcept { return reportedLatency; }

    void startCapture();               // Idle/Ready/Error -> Capturing
    void stopCaptureAndProcess();      // Capturing -> Processing (launches startAIInference)
    void cancelInference();            // Processing -> Idle
    void clearMorphResult();           // Ready/Error -> Idle (deletes the temp WAV)
    void setAuditioning (bool shouldPlay);
    MorphStatus getMorphStatus() const; // message thread
    juce::File getMorphOutputFile() const;

    OmniVoiceProcessor();
    ~OmniVoiceProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; } // Auto-Tune MIDI target notes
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
        std::atomic<float>* morph_sibilance = nullptr;
        std::atomic<float>* morph_transpose = nullptr;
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
    // ---- Auto-Tune module (declaration order matters: the engine references the members above it) ----
    omni::at::AutoTuneParameters atParams;
    omni::at::KeyboardState keyboard;
    omni::at::GraphRenderBuffer graphBuffer;
    omni::at::GraphTimelineData graph;
    juce::UndoManager graphUndo { 4000000, 200 };
    omni::at::ABState abState;
    omni::at::AutoTuneEngine autoTune { atParams, keyboard, graphBuffer };
    std::atomic<bool> graphDirty { true };
    int reportedLatency = -1;
    std::vector<omni::at::VisPoint> visHistory;
    struct AutoTuneController : juce::Timer
    {
        explicit AutoTuneController (OmniVoiceProcessor& o) : owner (o) {}
        void timerCallback() override { owner.syncAutoTune(); }
        OmniVoiceProcessor& owner;
    } autoTuneController { *this };
    void startAIInference();
    void finishInference (juce::Result result, juce::File file, std::vector<float> rendered, juce::String engineDescription);
    juce::File createOutputFile() const;

    omni::ai::VoiceConversionEngine aiEngine; // used only on the worker thread (declared before `worker`)
    class InferenceWorker;
    std::unique_ptr<InferenceWorker> worker;

    std::atomic<MorphState> morphState { MorphState::Idle };
    std::atomic<bool> isCapturing { false };
    juce::AudioBuffer<float> offlineCacheBuffer;   // mono capture at the Metamorph slot (post Auto-Tune)
    std::atomic<int> cacheWritePos { 0 };
    std::atomic<float> inferenceProgress { 0.0f };
    static constexpr double maxCaptureSeconds = 120.0;

    juce::AudioBuffer<float> resultBuffer;         // rendered take for in-plugin audition
    std::atomic<bool> auditioning { false };
    std::atomic<int> auditionPos { 0 };

    juce::CriticalSection morphLock;                // guards the strings/file below (message + worker threads)
    juce::String morphStage, morphEngine, morphError;
    juce::File morphFile;

    struct CaptureWatcher : juce::Timer
    {
        explicit CaptureWatcher (OmniVoiceProcessor& o) : owner (o) {}
        void timerCallback() override;
        OmniVoiceProcessor& owner;
    } captureWatcher { *this };

    JUCE_DECLARE_WEAK_REFERENCEABLE (OmniVoiceProcessor)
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
