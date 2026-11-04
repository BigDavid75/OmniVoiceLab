#pragma once
#include "Biquad.h"
#include <cmath>

namespace omni
{
struct VocalModel { const char* name; float formant, bright, body, center; };

inline constexpr VocalModel kModels[] = {
    { "Honeyed Soul", 1.08f, 2.0f, 3.0f, 64.0f },
    { "Silk Falsetto", 1.30f, 5.0f, -3.0f, 72.0f },
    { "Gravel Baritone", 0.78f, -3.0f, 6.0f, 50.0f },
    { "Neon Choirboy", 1.42f, 6.0f, -5.0f, 74.0f },
    { "Velvet Alto", 1.15f, 0.0f, 2.0f, 62.0f },
    { "Synth Siren", 1.22f, 7.0f, -2.0f, 69.0f },
};
inline constexpr int kNumModels = 6;

/** Timbre shifter: formant resonances scaled toward the selected vocal model + body/brightness EQ. */
class Metamorph
{
public:
    struct Params { bool on; int model; float amount; bool rangeMatching, transforming; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& f : formants) f.reset();
        body.reset();
        bright.reset();
        wet.prepare (sr, 20.0, 1.0f);
        lastAmt = -1.0f;
        lastModel = -1;
    }

    /** Semitone shift requested from the pitch engine so the voice sits in the model's range. */
    static float rangeShift (const Params& p, float singerAvgMidi) noexcept
    {
        if (! (p.on && p.transforming && p.rangeMatching)) return 0.0f;
        const auto& m = kModels[std::clamp (p.model, 0, kNumModels - 1)];
        return std::clamp (12.0f * std::round ((m.center - singerAvgMidi) / 12.0f), -12.0f, 12.0f);
    }

    void process (float* x, int n, const Params& p)
    {
        const float amt = p.transforming ? p.amount : 0.0f;
        const int mi = std::clamp (p.model, 0, kNumModels - 1);
        if (changed (amt, lastAmt) || mi != lastModel)
        {
            const auto& m = kModels[mi];
            static constexpr float base[3] = { 700.0f, 1220.0f, 2600.0f };
            static constexpr float gains[3] = { 7.0f, 6.0f, 5.0f };
            for (int i = 0; i < 3; ++i)
                formants[i].setPeak (sr, base[i] * (1.0f + (m.formant - 1.0f) * amt), 2.2, gains[i] * amt);
            body.setLowShelf (sr, 260.0, m.body * amt);
            bright.setHighShelf (sr, 5000.0, m.bright * amt);
            lastAmt = amt;
            lastModel = mi;
        }
        wet.target = p.on ? 1.0f : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float dry = x[i];
            float y = body.process (dry);
            for (auto& f : formants) y = f.process (y);
            y = bright.process (y);
            const float w = wet.next();
            x[i] = y * w + dry * (1.0f - w);
        }
    }

private:
    double sr = 44100.0;
    Biquad formants[3], body, bright;
    Smooth wet;
    float lastAmt = -1.0f;
    int lastModel = -1;
};
} // namespace omni
