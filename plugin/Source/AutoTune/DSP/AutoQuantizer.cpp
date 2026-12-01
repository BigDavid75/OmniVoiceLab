#include "AutoQuantizer.h"
#include <cmath>

namespace omni::at
{
int AutoQuantizer::nearestTarget (float midi, const QuantizerSettings& s, bool& bypass) noexcept
{
    bypass = false;
    const uint16_t scaleMask = Scales::mask (s.scale);
    const int base = (int) std::floor (midi);
    int best = -1;
    float bestDist = 1e9f;
    for (int n = base - 12; n <= base + 12; ++n)
    {
        if (n < 0 || n > 127) continue;
        const int pc = ((n - s.key) % 12 + 12) % 12;
        bool allowed;
        NoteState state;
        if (s.midiTarget && s.heldNotes != nullptr && s.heldNotes->any())
        {
            // MIDI target notes: only the held pitch classes are valid targets
            bool held = false;
            for (int k = n % 12; k < 128 && ! held; k += 12) held = s.heldNotes->test ((size_t) k);
            allowed = held;
            state = NoteState::On;
        }
        else
        {
            allowed = (scaleMask >> pc) & 1u;
            state = s.octaveSync || s.keyboard == nullptr ? s.pitchClassStates[(size_t) (n % 12)] : s.keyboard->get (n);
            if (state == NoteState::Remove) allowed = false;
        }
        if (! allowed) continue;
        const float d = std::abs (midi - (float) n);
        if (d < bestDist)
        {
            bestDist = d;
            best = n;
            bypass = state == NoteState::Bypass;
        }
    }
    return best;
}

AutoQuantizer::Result AutoQuantizer::process (float rawMidi, float dt, const QuantizerSettings& s) noexcept
{
    // The correction is modelled as an OFFSET (target - input) that is smoothed at the Retune Speed and
    // applied to the live input: note changes glide in, and drift inside a held note is also corrected at
    // the retune rate (which Humanize can slow down) instead of being removed instantly.
    Result r;
    const bool classic = s.style == Style::Classic;
    gap = 0.0f;

    // vibrato-free base pitch (~90 ms smoothing); a jump of more than 1.5 st restarts it
    if (base <= 0 || std::abs (rawMidi - base) > 1.5f) base = rawMidi;
    base += (rawMidi - base) * (1.0f - std::exp (-dt / 0.09f));
    const float vib = rawMidi - base;
    const float source = classic ? rawMidi : base; // Classic corrects the raw curve (vibrato included)

    bool bypass = false;
    const int target = nearestTarget (source, s, bypass);
    if (target != lastTarget) { lastTarget = target; noteAge = 0.0f; }
    else noteAge += dt;
    r.noteAge = noteAge;
    r.target = target >= 0 ? (float) target : 0.0f;

    if (target < 0 || bypass)
    {
        offset = 0.0f;
        r.outMidi = rawMidi;
        r.bypassed = true;
        return r;
    }

    if (classic)
    {
        // Auto-Tune 5 style: phase-locked constant-rate slew (Retune Speed = ms per semitone; 0 = instant snap).
        const float need = (float) target - rawMidi;
        const float step = s.retuneMs <= 0.5f ? 1e6f : dt * 1000.0f / s.retuneMs;
        offset += juce::jlimit (-step, step, need - offset);
        r.outMidi = rawMidi + offset;
        return r;
    }

    // Modern. Flex-Tune: expression within +- flex * 50 cents of the note is left alone.
    const float zone = s.flex * 0.5f;
    const float desired = (float) target + juce::jlimit (-zone, zone, source - (float) target);
    const float need = desired - source;

    // Humanize: after 150 ms on the same note the retune time grows (up to 7x), short syllables stay fast
    const float sustain = juce::jlimit (0.0f, 1.0f, (noteAge - 0.15f) / 0.35f);
    const float retune = s.retuneMs * (1.0f + 6.0f * s.humanize * sustain);
    const float tau = juce::jmax (0.0005f, retune * 0.001f / 3.0f); // ~95% settled after `retune` ms
    offset += (need - offset) * (retune <= 0.5f ? 1.0f : 1.0f - std::exp (-dt / tau));

    r.outMidi = source + offset + (s.naturalVibrato ? vib : 0.0f);
    return r;
}

void AutoQuantizer::unvoiced (float dt) noexcept
{
    gap += dt;
    if (gap > 0.1f) { offset = 0.0f; base = 0.0f; lastTarget = -1; } // a real pause: start the next phrase fresh
}

float AutoQuantizer::glide (float rawMidi, float target, float retuneMs, float dt) noexcept
{
    gap = 0.0f;
    const float need = target - rawMidi;
    if (std::abs (need - offset) > 12.0f) offset = need;
    const float tau = juce::jmax (0.0005f, retuneMs * 0.001f / 3.0f);
    offset += (need - offset) * (retuneMs <= 0.5f ? 1.0f : 1.0f - std::exp (-dt / tau));
    base = rawMidi;
    lastTarget = -1;
    return rawMidi + offset;
}
} // namespace omni::at
