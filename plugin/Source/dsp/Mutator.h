#pragma once
#include "Biquad.h"
#include <cmath>

namespace omni
{
/** Ring modulator -> waveshaper -> "shift" filter, with wet/dry Amount. */
class Mutator
{
public:
    enum Mode { mutation = 0, android = 1, monster = 2 };
    struct Params { bool on; float ring; int mode; float shift, amount; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        filter.reset();
        phase = 0.0;
        wet.prepare (sr, 20.0, 0.0f);
        dry.prepare (sr, 20.0, 1.0f);
        depth.prepare (sr, 20.0, 1.0f);
        lastShift = -1.0f;
        lastMode = -1;
    }

    float carrierHz = 200.0f;

    void process (float* x, int n, const Params& p)
    {
        const bool mon = p.mode == monster;
        carrierHz = expMap (p.ring, mon ? 8.0f : 30.0f, mon ? 220.0f : 2000.0f);
        if (changed (p.shift, lastShift) || p.mode != lastMode)
        {
            if (mon) filter.setLowPass (sr, expMap (p.shift, 250.0f, 3000.0f), 1.4);
            else if (p.mode == android) filter.setBandPass (sr, expMap (p.shift, 300.0f, 6000.0f), 0.9);
            else filter.setPeak (sr, expMap (p.shift, 300.0f, 6000.0f), 1.4, 9.0);
            lastShift = p.shift;
            lastMode = p.mode;
        }
        wet.target = p.on ? p.amount * (mon ? 1.3f : 1.0f) : 0.0f;
        dry.target = p.on ? 1.0f - p.amount * 0.9f : 1.0f;
        depth.target = mon ? 0.55f : 1.0f;
        const double inc = carrierHz / sr;

        for (int i = 0; i < n; ++i)
        {
            const float in = x[i];
            phase += inc;
            phase -= std::floor (phase);
            float car;
            if (p.mode == android) car = phase < 0.5 ? 1.0f : -1.0f;
            else if (mon) car = (float) (phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase);
            else car = (float) std::sin (6.283185307179586 * phase);
            const float d = depth.next();
            float y = in * ((1.0f - d) + d * car);
            y = shape (y, p.mode);
            y = filter.process (y) * 0.8f;
            x[i] = y * wet.next() + in * dry.next();
        }
    }

private:
    static float shape (float v, int mode) noexcept
    {
        if (mode == android) return std::round (std::tanh (v * 2.0f) * 10.0f) / 10.0f; // bit-crush staircase
        if (mode == monster) return std::tanh (v * 8.0f) * 0.8f + std::sin (std::clamp (v, -1.0f, 1.0f) * 9.0f) * 0.12f;
        return std::tanh (v * 2.2f);
    }

    double sr = 44100.0, phase = 0.0;
    Biquad filter;
    Smooth wet, dry, depth;
    float lastShift = -1.0f;
    int lastMode = -1;
};
} // namespace omni
