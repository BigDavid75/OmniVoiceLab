#include "VibratoLFO.h"
#include <cmath>

namespace omni::at
{
VibratoLFO::Output VibratoLFO::process (float noteAge, bool voiced, float dt, const Settings& s) noexcept
{
    Output o;
    phase += (double) s.rateHz * dt;
    phase -= std::floor (phase);
    // delay, then a linear onset ramp; fades out quickly when the voice stops
    float envTarget = 0.0f;
    if (voiced && noteAge * 1000.0f > s.delayMs)
        envTarget = s.onsetMs <= 1.0f ? 1.0f : juce::jlimit (0.0f, 1.0f, (noteAge * 1000.0f - s.delayMs) / s.onsetMs);
    depthEnv = voiced ? envTarget : depthEnv * std::exp (-dt / 0.03f);
    const float lfo = (float) std::sin (juce::MathConstants<double>::twoPi * phase) * depthEnv;
    o.cents = lfo * s.pitchCents;
    o.formantFactor = std::pow (2.0f, lfo * s.formantVar * 3.0f / 12.0f); // formant wobble up to +-3 semitones
    o.gain = 1.0f + 0.5f * s.ampVar * lfo;                                 // tremolo up to +-6 dB-ish
    return o;
}
} // namespace omni::at
