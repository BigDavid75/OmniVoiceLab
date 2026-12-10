#pragma once
#include "PitchDetector.h"
#include "PitchShifterEngine.h"
#include "AutoQuantizer.h"
#include "VibratoLFO.h"
#include "../Graph/TimelineTracker.h"
#include "../Graph/GraphRenderBuffer.h"
#include "../../dsp/PitchEngine.h" // PitchRing / PitchPoint (web UI telemetry)
#include <bitset>

namespace omni::at
{
/** One point of the Auto Mode correction visualizer. */
struct VisPoint
{
    float raw = 0.0f, out = 0.0f, target = 0.0f; // MIDI, 0 = unvoiced
};

/** The complete Auto-Tune module (Auto + Graph mode) for one mono voice.
    process() is real-time safe: no allocation, no locks, no system calls. */
class AutoTuneEngine
{
public:
    AutoTuneEngine (AutoTuneParameters& params, KeyboardState& keyboard, GraphRenderBuffer& graph);

    void prepare (double sampleRate, int maxBlock);
    void process (float* io, int n, const juce::MidiBuffer& midi, juce::AudioPlayHead* playHead, omni::PitchRing& webRing) noexcept;

    int latencySamples (Quality q) const { return shifter.latencySamples (q == Quality::HighQuality); }

    // ---- message-thread controls ----
    void requestAutoDetect() noexcept { autoDetectRequest.store (true); autoDetectResult.store (-1); }
    bool isAutoDetecting() const noexcept { return autoDetectRunning.load(); }
    int takeAutoDetectResult() noexcept { return autoDetectResult.exchange (-1); }
    std::atomic<bool> trackPitchArmed { false };

    template <typename Sink>
    int popVisPoints (Sink&& sink)
    {
        int s1, n1, s2, n2;
        visFifo.prepareToRead (visFifo.getNumReady(), s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) sink (visData[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) sink (visData[(size_t) (s2 + i)]);
        visFifo.finishedRead (n1 + n2);
        return n1 + n2;
    }

    TimelineTracker tracker;
    std::atomic<float> lastCents { 0.0f }; // deviation of the input from its target (for the meter)
    /** Corrected output pitch of the lead in Hz (0 = unvoiced). Audio thread. */
    float getOutputHz() const noexcept { return outputHz; }

private:
    void onEstimate (int offset) noexcept;
    void readSettings() noexcept;

    AutoTuneParameters& p;
    KeyboardState& keyboard;
    GraphRenderBuffer& graphBuffer;
    const RenderedOverride* overrideNow = nullptr;

    PitchDetector detector;
    InputRangeAnalyzer analyzer;
    AutoQuantizer quantizer;
    VibratoLFO vibrato;
    PitchShifterEngine shifter;

    QuantizerSettings qs;
    VibratoLFO::Settings vs;
    ShiftControl control;
    std::bitset<128> held;
    double sr = 48000.0;
    bool enabled = true, classic = false, formantCorrection = true;
    Mode mode = Mode::Auto;
    float transpose = 0.0f, throat = 1.0f, graphRetuneMs = 20.0f;
    float outputHz = 0.0f;
    float gain = 1.0f, gainTarget = 1.0f, graphNoteAge = 0.0f, graphLastTarget = 0.0f;
    omni::PitchRing* ring = nullptr;

    std::atomic<bool> autoDetectRequest { false }, autoDetectRunning { false };
    std::atomic<int> autoDetectResult { -1 };

    static constexpr int kVisSize = 4096;
    juce::AbstractFifo visFifo { kVisSize };
    std::array<VisPoint, kVisSize> visData {};
};
} // namespace omni::at
