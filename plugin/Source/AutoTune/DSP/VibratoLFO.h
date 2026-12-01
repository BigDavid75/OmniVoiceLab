#pragma once
#include <juce_core/juce_core.h>

namespace omni::at
{
/** Synthetic vibrato: LFO applied to pitch (cents), formants and amplitude after a delay + onset ramp. */
class VibratoLFO
{
public:
    struct Settings { float rateHz = 5.5f, pitchCents = 0.0f, formantVar = 0.0f, ampVar = 0.0f, delayMs = 200.0f, onsetMs = 200.0f; };
    struct Output { float cents = 0.0f, formantFactor = 1.0f, gain = 1.0f; };

    void reset() noexcept { phase = 0.0; }
    Output process (float noteAgeSeconds, bool voiced, float dt, const Settings& s) noexcept;

private:
    double phase = 0.0;
    float depthEnv = 0.0f;
};
} // namespace omni::at
