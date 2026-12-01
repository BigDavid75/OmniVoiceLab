#pragma once
#include <juce_dsp/juce_dsp.h>
#include "../../dsp/Biquad.h"
#include "../State/AutoTuneParameters.h"
#include <algorithm>
#include <array>
#include <vector>

namespace omni::at
{
/** Hybrid YIN / McLeod (MPM) monophonic pitch tracker.

    The input is band-limited per Input Type, decimated to ~24 kHz and written to a circular buffer.
    Every `hop` decimated samples one FFT cross-correlation r(tau) of the newest window is computed;
    from it both the YIN cumulative-mean-normalised difference d'(tau) = (m(tau) - 2r(tau)) * tau / sum
    and the MPM normalised square difference n(tau) = 2r(tau) / m(tau) are derived (m via prefix sums).
    MPM's key-maximum picks the period, YIN confirms it (rejects octave errors), and a parabolic fit on
    the chosen peak gives sub-cent resolution. All buffers are allocated in prepare(). */
class PitchDetector
{
public:
    struct Range { float minHz, maxHz; };
    static Range rangeFor (InputType t) noexcept
    {
        switch (t)
        {
            case InputType::Soprano:    return { 160.0f, 1400.0f };
            case InputType::AltoTenor:  return { 90.0f, 1000.0f };
            case InputType::LowMale:    return { 50.0f, 500.0f };
            case InputType::Instrument: return { 40.0f, 2000.0f };
        }
        return { 90.0f, 1000.0f };
    }

    struct Estimate
    {
        float hz = 0.0f;         // 0 = unvoiced
        float clarity = 0.0f;    // NSDF peak height 0..1
        float rms = 0.0f;        // window RMS (linear)
    };

    void prepare (double sampleRate);
    void setInputType (InputType t);
    InputType getInputType() const noexcept { return type; }

    /** Pushes one full-rate sample. Returns true when a new estimate is ready (see getEstimate()). */
    bool push (float x) noexcept
    {
        float y = hpf.process (lpf1.process (lpf2.process (x)));
        if (++decimCount < decim) return false;
        decimCount = 0;
        ring[(size_t) writePos] = y;
        writePos = (writePos + 1) & ringMask;
        if (++hopCount < hop) return false;
        hopCount = 0;
        analyse();
        return true;
    }

    const Estimate& getEstimate() const noexcept { return est; }
    /** Seconds between estimates. */
    double updateInterval() const noexcept { return (double) hop * decim / sr; }
    /** Delay (samples, full rate) from the centre of the analysis window to the newest input sample. */
    int latencySamples() const noexcept { return (window / 2) * decim; }

private:
    void analyse() noexcept;
    void configureFilters();

    static constexpr int kFftOrder = 12, kFftSize = 1 << kFftOrder; // 4096 @ ~24 kHz
    double sr = 48000.0, dsr = 24000.0;
    int decim = 2, decimCount = 0, hop = 64, hopCount = 0;
    int window = 667, minTau = 24, maxTau = 267;
    InputType type = InputType::AltoTenor;

    std::vector<float> ring;
    int ringMask = 0, writePos = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> frame, a, bwin, r, nsdf, cmnd, prefix;
    omni::Biquad hpf, lpf1, lpf2;
    Estimate est;
};

/** Listens for ~2 s of voiced input with a wide-range detector and picks the best Input Type. */
class InputRangeAnalyzer
{
public:
    void prepare (double sampleRate)
    {
        detector.prepare (sampleRate);
        detector.setInputType (InputType::Instrument);
        sr = sampleRate;
        active = false;
    }
    void start() noexcept { count = 0; elapsed = 0; active = true; }
    bool isActive() const noexcept { return active; }

    /** Returns >= 0 (an InputType) once a decision is made, -1 otherwise. */
    int push (float x) noexcept
    {
        if (! active) return -1;
        elapsed += 1.0 / sr;
        if (detector.push (x))
        {
            const auto& e = detector.getEstimate();
            if (e.hz > 0 && count < (int) samples.size()) samples[(size_t) count++] = e.hz;
        }
        const double voicedSeconds = count * detector.updateInterval();
        if (voicedSeconds >= 2.0 || elapsed > 10.0)
        {
            active = false;
            return decide();
        }
        return -1;
    }

private:
    int decide() noexcept
    {
        if (count < 10) return (int) InputType::AltoTenor;
        std::sort (samples.begin(), samples.begin() + count);
        const float p10 = samples[(size_t) (count / 10)], p50 = samples[(size_t) (count / 2)], p90 = samples[(size_t) (count * 9 / 10)];
        if (p10 < 45.0f || p90 > 1300.0f || p90 / p10 > 6.0f) return (int) InputType::Instrument; // > 2.5 octaves
        if (p10 < 88.0f || p50 < 140.0f) return (int) InputType::LowMale;
        if (p10 >= 165.0f && p50 > 300.0f) return (int) InputType::Soprano;
        return (int) InputType::AltoTenor;
    }

    PitchDetector detector;
    std::array<float, 2048> samples {};
    int count = 0;
    double elapsed = 0, sr = 48000.0;
    bool active = false;
};
} // namespace omni::at
