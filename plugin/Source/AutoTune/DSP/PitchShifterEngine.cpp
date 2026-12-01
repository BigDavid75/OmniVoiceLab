#include "PitchShifterEngine.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <cmath>

namespace omni::at
{
//==============================================================================
// TD-PSOLA
//==============================================================================
void PsolaShifter::prepare (double sampleRate)
{
    sr = sampleRate;
    input.assign (kSize, 0.0f);
    lowpassed.assign (kSize, 0.0f);
    acc.assign (kSize, 0.0f);
    weight.assign (kSize, 0.0f);
    marks.assign (kMarks, 0);
    markFilter.setLowPass (sr, 900.0, 0.7071);
    ratioSmooth.prepare (sr, 3.0, 1.0f);
    engage.prepare (sr, 15.0, 0.0f);
    reset();
}

void PsolaShifter::reset()
{
    std::fill (input.begin(), input.end(), 0.0f);
    std::fill (lowpassed.begin(), lowpassed.end(), 0.0f);
    std::fill (acc.begin(), acc.end(), 0.0f);
    std::fill (weight.begin(), weight.end(), 0.0f);
    markFilter.reset();
    markCount = markHead = 0;
    w = lastMark = nextSynth = 0;
    period = 0.0f;
}

void PsolaShifter::trackMarks (float T) noexcept
{
    const auto pushMark = [this] (int64_t m) {
        marks[(size_t) markHead] = m;
        markHead = (markHead + 1) % kMarks;
        markCount = juce::jmin (markCount + 1, kMarks);
        lastMark = m;
    };

    if (T <= 0.0f) // unvoiced: evenly spaced 5 ms epochs
    {
        const int64_t hopU = (int64_t) (sr * 0.005);
        if (w - lastMark >= hopU) pushMark (lastMark + hopU > w - 4 * hopU ? lastMark + hopU : w - hopU);
        return;
    }
    const int64_t lo = lastMark + (int64_t) (0.75f * T), hi = lastMark + (int64_t) (1.25f * T);
    if (w - lastMark > (int64_t) (3.0f * T)) // lost track (onset / gap): restart from the last period
    {
        int64_t best = w - (int64_t) T;
        float bestV = -1e9f;
        for (int64_t i = w - (int64_t) T; i < w; ++i)
        {
            const float v = lowpassed[(size_t) (i & kMask)];
            if (v > bestV) { bestV = v; best = i; }
        }
        pushMark (best);
        return;
    }
    if (w < hi) return; // search window not complete yet
    int64_t best = lo;
    float bestV = -1e9f;
    for (int64_t i = lo; i <= hi; ++i)
    {
        const float v = lowpassed[(size_t) (i & kMask)];
        if (v > bestV) { bestV = v; best = i; }
    }
    pushMark (best);
}

int64_t PsolaShifter::latestUsableMark (float halfLen, float readSpeed) const noexcept
{
    // newest epoch whose grain (centre +- halfLen * readSpeed) is fully inside the written input
    const int64_t need = (int64_t) std::ceil (halfLen * readSpeed) + 2;
    for (int k = 1; k <= markCount; ++k)
    {
        const int64_t m = marks[(size_t) ((markHead - k + kMarks) % kMarks)];
        if (m + need <= w) return m;
    }
    return -1;
}

void PsolaShifter::addGrain (int64_t synthCentre, int64_t analysisCentre, float halfLen, float readSpeed) noexcept
{
    const int L = juce::jmax (8, (int) halfLen);
    for (int j = -L; j < L; ++j)
    {
        const float win = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) j / (float) L);
        const double pos = (double) analysisCentre + (double) j * readSpeed;
        const auto i0 = (int64_t) std::floor (pos);
        const float frac = (float) (pos - (double) i0);
        const float a = input[(size_t) (i0 & kMask)], b = input[(size_t) ((i0 + 1) & kMask)];
        const auto o = (size_t) ((synthCentre + j) & kMask);
        acc[o] += (a + frac * (b - a)) * win;
        weight[o] += win;
    }
}

void PsolaShifter::process (const float* in, float* out, int n, const ShiftControl& c) noexcept
{
    ratioSmooth.target = juce::jlimit (0.25f, 4.0f, c.ratio);
    // grain read speed s compresses (s > 1) or stretches (s < 1) each period: formants scale by s.
    // Formant correction keeps the envelope (s = formant factor only); without it formants follow the pitch.
    const float readSpeed = c.formantCorrection ? juce::jlimit (0.25f, 4.0f, c.formantFactor)
                                                : juce::jlimit (0.25f, 4.0f, c.ratio * c.formantFactor);
    const bool needsShift = std::abs (c.ratio - 1.0f) > 0.0006f || std::abs (readSpeed - 1.0f) > 0.001f;
    engage.target = needsShift ? 1.0f : 0.0f;
    if (c.periodSamples > 0) period = period <= 0 ? c.periodSamples : period + 0.2f * (c.periodSamples - period);
    else period = 0.0f;
    const float T = period > 0 ? juce::jlimit ((float) (sr / 2200.0), (float) (sr / 35.0), period) : 0.0f;
    const float grainHalf = T > 0 ? T : (float) (sr * 0.005);

    for (int s = 0; s < n; ++s)
    {
        const float x = in[s];
        input[(size_t) (w & kMask)] = x;
        lowpassed[(size_t) (w & kMask)] = markFilter.process (x);
        trackMarks (T);

        const int64_t r = w - kLatency; // output read position
        const float rt = ratioSmooth.next();
        const float e = engage.next();

        if (e > 0.0005f)
        {
            // schedule every synthesis grain whose window starts before the next output sample
            int guard = 0;
            while (nextSynth - (int64_t) grainHalf <= r + 1 && guard++ < 8)
            {
                if (nextSynth < r - (int64_t) grainHalf) nextSynth = r + 1; // resync after silence / mode change
                const int64_t m = latestUsableMark (grainHalf, readSpeed);
                if (m < 0) { nextSynth += (int64_t) grainHalf; continue; }
                addGrain (nextSynth + (int64_t) grainHalf, m, grainHalf, readSpeed);
                const float hopOut = T > 0 ? T / rt : grainHalf; // unvoiced: keep analysis spacing
                nextSynth += juce::jmax ((int64_t) 1, (int64_t) std::lround (hopOut));
            }
        }
        else
            nextSynth = r + 1;

        const auto ri = (size_t) (r & kMask);
        const float wsum = weight[ri];
        const float wet = wsum > 1e-4f ? acc[ri] / juce::jmax (wsum, 0.6f) : 0.0f;
        acc[ri] = 0.0f;
        weight[ri] = 0.0f;
        const float dry = input[ri];
        out[s] = wet * e + dry * (1.0f - e);
        ++w;
    }
}

//==============================================================================
// Signalsmith Stretch
//==============================================================================
StretchShifter::StretchShifter() = default;
StretchShifter::~StretchShifter() = default;

void StretchShifter::prepare (double sampleRate, int)
{
    sr = sampleRate;
    if (! stretch) stretch = std::make_unique<signalsmith::stretch::SignalsmithStretch<float, void>>();
    // 60 ms analysis block / 15 ms interval: enough resolution for low voices at a usable latency
    stretch->configure (1, (int) (sampleRate * 0.06), (int) (sampleRate * 0.015));
    reset();
}

void StretchShifter::reset()
{
    if (stretch) stretch->reset();
}

int StretchShifter::latencySamples() const
{
    return stretch ? stretch->inputLatency() + stretch->outputLatency() : 0;
}

void StretchShifter::process (const float* in, float* out, int n, const ShiftControl& c) noexcept
{
    stretch->setTransposeFactor (juce::jlimit (0.25f, 4.0f, c.ratio), 0.0f);
    if (c.formantCorrection)
        stretch->setFormantFactor (juce::jlimit (0.25f, 4.0f, c.formantFactor), true); // keep (or scale) the envelope
    else
        stretch->setFormantFactor (juce::jlimit (0.25f, 4.0f, c.formantFactor), false); // envelope follows pitch
    stretch->setFormantBase (c.f0Hz > 0 ? (float) (c.f0Hz / sr) : 0.0f);
    const float* inputs[1] = { in };
    float* outputs[1] = { out };
    stretch->process (inputs, n, outputs, n);
}

//==============================================================================
// Dual engine
//==============================================================================
void PitchShifterEngine::prepare (double sampleRate, int block)
{
    maxBlock = juce::jmax (32, block);
    psola.prepare (sampleRate);
    hq.prepare (sampleRate, maxBlock);
    dry.assign ((size_t) maxBlock, 0.0f);
    outA.assign ((size_t) maxBlock, 0.0f);
    outB.assign ((size_t) maxBlock, 0.0f);
    hqRunning = wantHQ;
    hqWarmup = 0;
    hqMix = wantHQ ? 1.0f : 0.0f;
    mixStep = (float) (1.0 / (sampleRate * 0.02)); // 20 ms crossfade
}

void PitchShifterEngine::reset()
{
    psola.reset();
    hq.reset();
}

int PitchShifterEngine::latencySamples (bool highQuality) const
{
    return highQuality ? hq.latencySamples() : PsolaShifter::kLatency;
}

void PitchShifterEngine::process (float* io, int n, const ShiftControl& c) noexcept
{
    jassert (n <= maxBlock);
    n = juce::jmin (n, maxBlock);
    std::copy (io, io + n, dry.begin());

    psola.process (dry.data(), outA.data(), n, c);

    if (wantHQ && ! hqRunning) // start the Stretch engine and let it fill its latency first
    {
        hq.reset();
        hqRunning = true;
        hqWarmup = hq.latencySamples();
    }
    if (hqRunning) hq.process (dry.data(), outB.data(), n, c);
    if (hqWarmup > 0) hqWarmup -= n;

    const float target = (wantHQ && hqWarmup <= 0) ? 1.0f : 0.0f;
    if (std::abs (hqMix - target) < 1.0e-6f)
    {
        std::copy_n (hqMix > 0.5f ? outB.data() : outA.data(), n, io);
        if (! wantHQ && hqMix < 1.0e-6f) hqRunning = false;
        return;
    }
    for (int i = 0; i < n; ++i)
    {
        hqMix = target > hqMix ? juce::jmin (target, hqMix + mixStep) : juce::jmax (target, hqMix - mixStep);
        const float a = std::cos (hqMix * juce::MathConstants<float>::halfPi);
        const float b = std::sin (hqMix * juce::MathConstants<float>::halfPi);
        io[i] = outA[(size_t) i] * a * a + outB[(size_t) i] * b * b;
    }
}
} // namespace omni::at
