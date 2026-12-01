#pragma once
#include <juce_core/juce_core.h>
#include "../../dsp/Biquad.h"
#include <memory>
#include <vector>

namespace signalsmith::stretch { template <typename Sample, class RandomEngine> struct SignalsmithStretch; }

namespace omni::at
{
/** Control values for one sub-block (constant within it). */
struct ShiftControl
{
    float ratio = 1.0f;            // pitch ratio (output / input)
    float periodSamples = 0.0f;    // detected period at the full rate, 0 = unvoiced
    float formantFactor = 1.0f;    // 1 = keep formants; >1 raises, <1 lowers (throat length = 1/formantFactor)
    bool formantCorrection = true; // false: formants move with the pitch (Classic / "chipmunk")
    float f0Hz = 0.0f;             // for Signalsmith's formant analysis
};

//==============================================================================
/** Low-latency TD-PSOLA.

    Analysis: pitch marks (epochs) are placed at the strongest peak of a low-passed copy of the input
    within [0.75 T, 1.25 T] after the previous mark (fixed 5 ms marks when unvoiced).
    Synthesis: two-period Hann grains taken around the most recent complete analysis epoch are
    overlap-added at synthesis marks spaced T / ratio. Grains are resampled by the formant factor
    (formant correction keeps the grain rate, so the spectral envelope is preserved; without it the
    grain is resampled by the pitch ratio). Reported latency is a fixed 64-sample output buffer; as with
    any causal PSOLA, the grain material itself lags the input by roughly one pitch period. */
class PsolaShifter
{
public:
    static constexpr int kLatency = 64;

    void prepare (double sampleRate);
    void reset();
    void process (const float* in, float* out, int n, const ShiftControl& c) noexcept;

private:
    void trackMarks (float periodSamples) noexcept;
    void addGrain (int64_t synthCentre, int64_t analysisCentre, float halfLen, float readSpeed) noexcept;
    int64_t latestUsableMark (float halfLen, float readSpeed) const noexcept;

    double sr = 48000.0;
    static constexpr int kSize = 1 << 15, kMask = kSize - 1, kMarks = 512;
    std::vector<float> input, lowpassed, acc, weight;
    std::vector<int64_t> marks;
    int markCount = 0, markHead = 0;
    int64_t w = 0, lastMark = 0, nextSynth = 0;
    omni::Biquad markFilter;
    omni::Smooth ratioSmooth, engage;
    float period = 0.0f;
};

//==============================================================================
/** High-quality phase-vocoder shifter (Signalsmith Stretch) with spectral-envelope formant handling. */
class StretchShifter
{
public:
    StretchShifter();
    ~StretchShifter();
    void prepare (double sampleRate, int maxBlock);
    void reset();
    int latencySamples() const;
    void process (const float* in, float* out, int n, const ShiftControl& c) noexcept;

private:
    std::unique_ptr<signalsmith::stretch::SignalsmithStretch<float, void>> stretch;
    double sr = 48000.0;
};

//==============================================================================
/** Dual-mode engine: Low Latency (PSOLA) or High Quality (Signalsmith), with a click-free mode switch.
    PSOLA always runs (it is cheap); the Stretch engine runs only in High Quality mode. When switching to
    HQ it is reset and pre-rolled for its latency before the 20 ms crossfade, so no silence is faded in. */
class PitchShifterEngine
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    void setHighQuality (bool highQuality) noexcept { wantHQ = highQuality; }
    bool isHighQuality() const noexcept { return wantHQ; }
    int latencySamples (bool hq) const;
    void process (float* io, int n, const ShiftControl& c) noexcept;

private:
    PsolaShifter psola;
    StretchShifter hq;
    std::vector<float> dry, outA, outB;
    int maxBlock = 0;
    int hqWarmup = 0;      // samples the Stretch engine still needs before it can be faded in
    bool hqRunning = false;
    bool wantHQ = false;
    float hqMix = 0.0f; // 0 = PSOLA, 1 = Stretch
    float mixStep = 0.0f;
};
} // namespace omni::at
