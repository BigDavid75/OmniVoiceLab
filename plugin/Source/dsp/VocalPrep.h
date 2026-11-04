#pragma once
#include "Biquad.h"
#include <algorithm>

namespace omni
{
/** Lo-cut, warmth, presence, dynamic de-esser, air shelf and a level-driven noise gate. */
class VocalPrep
{
public:
    struct Params { bool on; float gate, deEss, air, lowCut, presence, warmth; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto* f : { &hpf, &warmth, &presence, &deEss, &air, &sideHp }) f->reset();
        sideHp.setHighPass (sr, 4500.0);
        wet.prepare (sr, 20.0, 1.0f);
        gateGain = 1.0f;
        envFull = envHi = envGate = 0.0f;
        atkGate = (float) std::exp (-1.0 / (sr * 0.001));
        relGate = (float) std::exp (-1.0 / (sr * 0.08));
        envCoeff = (float) std::exp (-1.0 / (sr * 0.005));
        gateOpenCoeff = (float) std::exp (-1.0 / (sr * 0.002));
        gateCloseCoeff = (float) std::exp (-1.0 / (sr * 0.06));
    }

    /** Process one mono block in place. `sub` is a sub-block (<= 64 samples) for control updates. */
    void process (float* x, int n, const Params& p)
    {
        if (changed (p.lowCut, last.lowCut)) hpf.setHighPass (sr, expMap (p.lowCut, 20.0f, 400.0f));
        if (changed (p.warmth, last.warmth)) warmth.setLowShelf (sr, 220.0, -4.0 + p.warmth * 10.0);
        if (changed (p.presence, last.presence)) presence.setPeak (sr, 3200.0, 0.9, -5.0 + p.presence * 11.0);
        if (changed (p.air, last.air)) air.setHighShelf (sr, 10000.0, p.air * 12.0);
        last = p;
        wet.target = p.on ? 1.0f : 0.0f;

        const float threshold = dbToGain (-72.0f + p.gate * 50.0f);

        for (int start = 0; start < n; start += 32)
        {
            const int len = std::min (32, n - start);
            // ---- detectors ----
            for (int i = start; i < start + len; ++i)
            {
                const float s = x[i];
                const float a = std::abs (s);
                envGate = a > envGate ? atkGate * envGate + (1 - atkGate) * a : relGate * envGate + (1 - relGate) * a;
                const float h = sideHp.process (s);
                envFull = envCoeff * envFull + (1 - envCoeff) * s * s;
                envHi = envCoeff * envHi + (1 - envCoeff) * h * h;
            }
            const float ratio = envFull > 1.0e-9f ? envHi / envFull : 0.0f;
            const float target = p.on ? p.deEss * 20.0f * std::clamp ((ratio - 0.12f) * 3.5f, 0.0f, 1.0f) : 0.0f;
            deEssReduction += (target - deEssReduction) * 0.35f;
            deEss.setPeak (sr, 7200.0, 1.6, -deEssReduction - p.deEss * 2.0f);

            const bool open = ! p.on || envGate > threshold * (gateOpen ? 0.7f : 1.0f); // 3 dB hysteresis
            gateOpen = open;

            for (int i = start; i < start + len; ++i)
            {
                const float dry = x[i];
                float y = hpf.process (dry);
                y = warmth.process (y);
                y = presence.process (y);
                y = deEss.process (y);
                y = air.process (y);
                const float gTarget = open ? 1.0f : 0.02f;
                gateGain = gTarget + (gateGain - gTarget) * (open ? gateOpenCoeff : gateCloseCoeff);
                y *= gateGain;
                const float w = wet.next();
                x[i] = y * w + dry * (1.0f - w);
            }
        }
    }

    float getGateOpen() const noexcept { return gateGain; }
    float getDeEssReduction() const noexcept { return deEssReduction; }

private:
    double sr = 44100.0;
    Biquad hpf, warmth, presence, deEss, air, sideHp;
    Params last { true, -1, -1, -1, -1, -1, -1 };
    Smooth wet;
    float envFull = 0, envHi = 0, envGate = 0, envCoeff = 0, atkGate = 0, relGate = 0;
    float gateGain = 1, gateOpenCoeff = 0, gateCloseCoeff = 0, deEssReduction = 0;
    bool gateOpen = true;
};
} // namespace omni
