#pragma once
#include "Biquad.h"
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace omni
{
/** 32 voice positions shared between UI (writer) and audio thread (reader). */
struct VoiceField
{
    std::array<std::atomic<float>, 32> x {}, z {};
    VoiceField()
    {
        // default ensemble riser (matches the UI's defaultVoices())
        for (int r = 0; r < 4; ++r)
        {
            const int count = 8 - (r % 2);
            for (int i = 0; i < 8; ++i)
            {
                const float t = count == 8 ? i / 7.0f : std::min (i, 6) / 6.0f;
                const bool extra = i == 7 && count == 7;
                x[(size_t) (r * 8 + i)] = extra ? 0.0f : (t * 2.0f - 1.0f) * (0.55f + r * 0.12f);
                z[(size_t) (r * 8 + i)] = 0.2f + r * 0.2f + (extra ? 0.1f : 0.0f);
            }
        }
    }
};

/** 8 modulated delay taps (each fed by 4 of the 32 voice nodes) panned across the stereo field. */
class Choir
{
public:
    struct Params { bool on; float spread, depth, detune, humanize, mix; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        buffer.assign (1 << 14, 0.0f);
        mask = (int) buffer.size() - 1;
        w = 0;
        for (int i = 0; i < kTaps; ++i)
        {
            auto& t = taps[(size_t) i];
            t.seed = std::sin (i * 12.9898f) * 0.5f + 0.5f;
            t.lfo = i * 0.13;
            t.lp = 0.0f;
            t.delay.prepare (sr, 60.0, 0.02f * (float) sr);
            t.gain.prepare (sr, 30.0, 0.0f);
            t.panL.prepare (sr, 30.0, 0.7f);
            t.panR.prepare (sr, 30.0, 0.7f);
            t.lpCoeff.prepare (sr, 30.0, 0.5f);
        }
        wet.prepare (sr, 20.0, 0.0f);
        dry.prepare (sr, 20.0, 1.0f);
    }

    /** Mono in -> stereo out (L/R may alias `in` for L). */
    void process (const float* in, float* outL, float* outR, int n, const Params& p, const VoiceField& field)
    {
        for (int i = 0; i < kTaps; ++i)
        {
            auto& t = taps[(size_t) i];
            float x = 0, z = 0;
            for (int k = 0; k < 4; ++k)
            {
                x += field.x[(size_t) (i * 4 + k)].load (std::memory_order_relaxed);
                z += field.z[(size_t) (i * 4 + k)].load (std::memory_order_relaxed);
            }
            x *= 0.25f;
            z *= 0.25f;
            const float zz = z * (0.3f + p.depth * 0.7f);
            const float pan = std::clamp (x * p.spread * 1.15f, -1.0f, 1.0f);
            const float th = (pan + 1.0f) * 0.785398f;
            t.panL.target = std::cos (th);
            t.panR.target = std::sin (th);
            t.delay.target = (0.012f + zz * 0.045f + t.seed * 0.01f * p.humanize) * (float) sr;
            t.modDepth = (0.0004f + p.detune * 0.0045f) * (float) sr;
            t.lfoInc = (0.25 + i * 0.07 + t.seed * p.humanize * 0.9) / sr;
            const float fc = expMap (1.0f - zz, 2500.0f, 16000.0f);
            t.lpCoeff.target = 1.0f - std::exp (-6.2831853f * fc / (float) sr);
            t.gain.target = (0.55f - zz * 0.35f) / 2.2f;
        }
        wet.target = p.on ? p.mix * 0.9f : 0.0f;
        dry.target = p.on ? 1.0f - p.mix * 0.45f : 1.0f;

        for (int s = 0; s < n; ++s)
        {
            const float x = in[s];
            buffer[(size_t) w] = x;
            float l = 0, r = 0;
            for (auto& t : taps)
            {
                t.lfo += t.lfoInc;
                if (t.lfo >= 1.0) t.lfo -= 1.0;
                const float d = t.delay.next() + t.modDepth * (float) std::sin (6.283185307179586 * t.lfo);
                float rp = (float) w - std::max (1.0f, d);
                if (rp < 0) rp += (float) buffer.size();
                const int i0 = (int) rp;
                const float fr = rp - (float) i0;
                const float a = buffer[(size_t) (i0 & mask)], b = buffer[(size_t) ((i0 + 1) & mask)];
                float v = a + fr * (b - a);
                t.lp += t.lpCoeff.next() * (v - t.lp);
                v = t.lp * t.gain.next();
                l += v * t.panL.next();
                r += v * t.panR.next();
            }
            w = (w + 1) & mask;
            const float wg = wet.next(), dg = dry.next();
            outL[s] = x * dg + l * wg;
            outR[s] = x * dg + r * wg;
        }
    }

private:
    static constexpr int kTaps = 8;
    struct Tap
    {
        Smooth delay, gain, panL, panR, lpCoeff;
        double lfo = 0, lfoInc = 0;
        float seed = 0, modDepth = 0, lp = 0;
    };
    double sr = 44100.0;
    std::array<Tap, kTaps> taps;
    std::vector<float> buffer;
    int mask = 0, w = 0;
    Smooth wet, dry;
};
} // namespace omni
