#pragma once
#include "Biquad.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace omni
{
//==============================================================================
/** YIN monophonic pitch detector, running on a decimated (~24 kHz) copy of the signal. */
class PitchDetector
{
public:
    void prepare (double sampleRate)
    {
        decim = sampleRate > 64000.0 ? 4 : 2;
        asr = sampleRate / decim;
        maxTau = (int) (asr / 70.0);
        minTau = (int) (asr / 1000.0);
        ring.assign ((size_t) (kWindow + maxTau + 2), 0.0f);
        frame.assign (ring.size(), 0.0f);
        diff.assign ((size_t) maxTau + 2, 0.0f);
        lp.reset();
        lp.setLowPass (sampleRate, std::min (4000.0, asr * 0.45));
        writePos = decimCount = hopCount = 0;
    }

    /** Push one input sample. Returns true when a fresh estimate is available in `hz`. */
    bool push (float x) noexcept
    {
        const float f = lp.process (x);
        if (++decimCount < decim) return false;
        decimCount = 0;
        ring[(size_t) writePos] = f;
        writePos = (writePos + 1) % (int) ring.size();
        if (++hopCount < kHop) return false;
        hopCount = 0;
        hz = analyse();
        return true;
    }

    float hz = 0.0f;
    float analysisRate() const noexcept { return (float) (asr / kHop); }

private:
    static constexpr int kWindow = 512;
    static constexpr int kHop = 128;

    float analyse() noexcept
    {
        const int size = (int) ring.size();
        for (int i = 0; i < size; ++i) frame[(size_t) i] = ring[(size_t) ((writePos + i) % size)];

        double energy = 0;
        for (int i = 0; i < kWindow; ++i) energy += frame[(size_t) i] * frame[(size_t) i];
        if (std::sqrt (energy / kWindow) < 0.004) return 0.0f;

        diff[0] = 1.0f;
        double running = 0;
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            double d = 0;
            const float* a = frame.data();
            const float* b = frame.data() + tau;
            for (int j = 0; j < kWindow; ++j) { const float t = a[j] - b[j]; d += t * t; }
            running += d;
            diff[(size_t) tau] = running > 0 ? (float) (d * tau / running) : 1.0f; // CMND
        }

        int best = -1;
        for (int tau = std::max (2, minTau); tau < maxTau; ++tau)
        {
            if (diff[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < maxTau && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0) return 0.0f;

        const float s0 = diff[(size_t) best - 1], s1 = diff[(size_t) best], s2 = diff[(size_t) best + 1];
        const float denom = s0 - 2 * s1 + s2;
        const float shift = std::abs (denom) > 1e-9f ? 0.5f * (s0 - s2) / denom : 0.0f;
        return (float) (asr / (best + shift));
    }

    double asr = 24000.0;
    int decim = 2, maxTau = 300, minTau = 24, writePos = 0, decimCount = 0, hopCount = 0;
    std::vector<float> ring, frame, diff;
    Biquad lp;
};

//==============================================================================
/** Two-tap granular delay-line pitch shifter with sin² crossfades and pitch-adaptive grain size. */
class PitchShifter
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        buffer.assign (1 << 15, 0.0f);
        mask = (int) buffer.size() - 1;
        w = 0;
        phase = 0.0;
        grain = grainTarget = sr * 0.03;
        ratio.prepare (sr, 4.0, 1.0f);
        engage.prepare (sr, 25.0, 0.0f);
    }

    void setRatio (float r) noexcept { ratio.target = r; engage.target = std::abs (r - 1.0f) > 0.0006f ? 1.0f : 0.0f; }
    void setPeriodHint (float hz) noexcept
    {
        // ~2.5 periods per grain, 18..45 ms
        grainTarget = hz > 0 ? std::clamp (2.5 * sr / hz, sr * 0.018, sr * 0.045) : sr * 0.03;
    }

    float process (float x) noexcept
    {
        buffer[(size_t) w] = x;
        const float r = ratio.next();
        const float e = engage.next();
        grain += (grainTarget - grain) * 0.0005;

        float out = x;
        if (e > 0.0005f)
        {
            phase += (1.0 - r) / grain;
            phase -= std::floor (phase);
            const double p2 = phase + 0.5 - std::floor (phase + 0.5);
            const float s = tap (phase) * win (phase) + tap (p2) * win (p2);
            out = s * e + x * (1.0f - e);
        }
        w = (w + 1) & mask;
        return out;
    }

private:
    static float win (double p) noexcept { const double s = std::sin (3.14159265358979 * p); return (float) (s * s); }
    float tap (double p) const noexcept
    {
        const double d = 2.0 + p * grain;
        double rp = (double) w - d;
        while (rp < 0) rp += (double) buffer.size();
        const int i0 = (int) rp;
        const float frac = (float) (rp - i0);
        return buffer[(size_t) (i0 & mask)] + frac * (buffer[(size_t) ((i0 + 1) & mask)] - buffer[(size_t) (i0 & mask)]);
    }

    double sr = 44100.0, phase = 0.0, grain = 1000.0, grainTarget = 1000.0;
    std::vector<float> buffer;
    int mask = 0, w = 0;
    Smooth ratio, engage;
};

//==============================================================================
/** Pitch point published to the UI for the pitch-tracking graph. */
struct PitchPoint { float raw = 0, out = 0, target = 0; };

/** Lock-free single-producer ring of pitch points (audio thread -> UI timer). */
struct PitchRing
{
    static constexpr int N = 1024;
    std::array<PitchPoint, N> data {};
    std::atomic<int> written { 0 };
    void push (const PitchPoint& p) noexcept
    {
        const int i = written.load (std::memory_order_relaxed);
        data[(size_t) (i % N)] = p;
        written.store (i + 1, std::memory_order_release);
    }
};

//==============================================================================
/** Auto-Tune: detect, quantise to key/scale with retune speed + flex-tune, then shift. */
class PitchEngine
{
public:
    struct Params
    {
        bool on;
        float speed, flex;
        bool vibrato;
        int key, scale, transpose;
        float rangeShift; // semitones requested by Metamorph Range Matching
    };

    static constexpr int kScales[7][12] = {
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },   // Chromatic
        { 0, 2, 4, 5, 7, 9, 11, -1 },               // Major
        { 0, 2, 3, 5, 7, 8, 10, -1 },               // Minor
        { 0, 2, 3, 5, 7, 8, 11, -1 },               // Harmonic minor
        { 0, 2, 4, 7, 9, -1 },                      // Pentatonic
        { 0, 3, 5, 6, 7, 10, -1 },                  // Blues
        { 0, 2, 3, 5, 7, 9, 10, -1 },               // Dorian
    };

    void prepare (double sampleRate)
    {
        detector.prepare (sampleRate);
        shifter.prepare (sampleRate);
        corr = base = avgMidi = 64.0f;
        voicedHold = 0;
    }

    static bool inScale (int pc, int scale) noexcept
    {
        const auto& s = kScales[std::clamp (scale, 0, 6)];
        for (int i = 0; i < 12 && (i == 0 || s[i] > 0); ++i)
            if (s[i] == pc) return true;
        return false;
    }

    static int quantise (float midi, int key, int scale) noexcept
    {
        const int b = (int) std::floor (midi);
        int best = b;
        float bestD = 1e9f;
        for (int n = b - 6; n <= b + 6; ++n)
        {
            const int pc = ((n - key) % 12 + 12) % 12;
            if (! inScale (pc, scale)) continue;
            const float d = std::abs (midi - (float) n);
            if (d < bestD) { bestD = d; best = n; }
        }
        return best;
    }

    void process (float* x, int n, const Params& p, PitchRing& ring)
    {
        for (int i = 0; i < n; ++i)
        {
            if (detector.push (x[i]))
                update (p, ring);
            x[i] = shifter.process (x[i]);
        }
    }

    float getAverageMidi() const noexcept { return avgMidi; }
    float getRaw() const noexcept { return lastRaw; }

private:
    void update (const Params& p, PitchRing& ring) noexcept
    {
        const float dt = 1.0f / detector.analysisRate();
        const float hz = detector.hz;
        const bool voiced = hz > 60.0f && hz < 1100.0f;
        voicedHold = voiced ? 3 : std::max (0, voicedHold - 1);

        PitchPoint pt;
        float shift = (p.on ? (float) p.transpose : 0.0f) + p.rangeShift;

        if (voiced)
        {
            const float raw = 69.0f + 12.0f * std::log2 (hz / 440.0f);
            lastRaw = raw;
            if (std::abs (raw - base) > 1.5f) base = raw; // new note: jump
            base += (raw - base) * (1.0f - std::exp (-dt / 0.09f)); // remove vibrato from the base
            const float vib = raw - base;
            avgMidi += (raw - avgMidi) * (1.0f - std::exp (-dt / 4.0f));

            const int target = quantise (base, p.key, p.scale);
            pt.raw = raw;
            pt.target = (float) target + (p.on ? (float) p.transpose : 0.0f);

            if (p.on)
            {
                const float allowed = p.flex * 0.5f;
                const float dev = base - (float) target;
                const float desired = (float) target + std::clamp (dev * p.flex, -allowed, allowed);
                const float tau = 0.0008f + p.speed * p.speed * 0.4f;
                if (std::abs (desired - corr) > 7.0f) corr = desired;
                corr += (desired - corr) * (1.0f - std::exp (-dt / tau));
                const float outMidi = corr + (p.vibrato ? vib : vib * p.speed * 0.5f) + (float) p.transpose;
                shift = outMidi - raw + p.rangeShift;
                pt.out = outMidi;
            }
            else
            {
                corr = raw;
                pt.out = raw;
            }
            shifter.setPeriodHint (hz);
        }
        else if (voicedHold > 0)
        {
            return; // short dropouts: hold the previous correction
        }
        else
        {
            shifter.setPeriodHint (0.0f);
        }

        shifter.setRatio (std::pow (2.0f, std::clamp (shift, -24.0f, 24.0f) / 12.0f));
        ring.push (pt);
    }

    PitchDetector detector;
    PitchShifter shifter;
    float corr = 64, base = 64, avgMidi = 64, lastRaw = 0;
    int voicedHold = 0;
};
} // namespace omni
