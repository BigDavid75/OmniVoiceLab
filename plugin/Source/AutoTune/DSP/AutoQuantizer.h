#pragma once
#include "../State/AutoTuneParameters.h"
#include <array>
#include <bitset>
#include <initializer_list>

namespace omni::at
{
constexpr uint16_t scaleBits (std::initializer_list<int> degrees)
{
    uint16_t m = 0;
    for (int d : degrees) m = (uint16_t) (m | (1u << d));
    return m;
}

/** Scale tables (semitone degrees from the root). Order matches the "tune_scale" parameter choices. */
struct Scales
{
    static constexpr int kCount = 9;
    static const char* name (int i) noexcept
    {
        static const char* names[kCount] = { "Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Melodic Minor",
                                             "Dorian", "Mixolydian", "Pentatonic", "Blues" };
        return names[juce::jlimit (0, kCount - 1, i)];
    }
    /** 12-bit mask of the scale's pitch classes relative to the root. */
    static uint16_t mask (int i) noexcept
    {
        static constexpr uint16_t masks[kCount] = {
            0b111111111111,                                  // Chromatic
            scaleBits ({ 0, 2, 4, 5, 7, 9, 11 }),                 // Major
            scaleBits ({ 0, 2, 3, 5, 7, 8, 10 }),                 // Natural minor
            scaleBits ({ 0, 2, 3, 5, 7, 8, 11 }),                 // Harmonic minor
            scaleBits ({ 0, 2, 3, 5, 7, 9, 11 }),                 // Melodic minor (ascending)
            scaleBits ({ 0, 2, 3, 5, 7, 9, 10 }),                 // Dorian
            scaleBits ({ 0, 2, 4, 5, 7, 9, 10 }),                 // Mixolydian
            scaleBits ({ 0, 2, 4, 7, 9 }),                        // Major pentatonic
            scaleBits ({ 0, 3, 5, 6, 7, 10 }),                    // Blues
        };
        return masks[juce::jlimit (0, kCount - 1, i)];
    }
};

/** Everything the quantizer needs for one decision (read from parameters once per block). */
struct QuantizerSettings
{
    float retuneMs = 20.0f;
    float flex = 0.0f;          // 0..1
    float humanize = 0.0f;      // 0..1
    bool naturalVibrato = true;
    Style style = Style::Modern;
    int key = 0, scale = 1;
    bool octaveSync = true;
    std::array<NoteState, 12> pitchClassStates {};
    const KeyboardState* keyboard = nullptr; // used when octaveSync is false
    bool midiTarget = false;
    const std::bitset<128>* heldNotes = nullptr; // valid when midiTarget
};

/** Auto Mode pitch quantizer: decides the corrected output pitch for every detector update. */
class AutoQuantizer
{
public:
    struct Result
    {
        float outMidi = 0.0f;   // corrected pitch (before transpose / synthetic vibrato)
        float target = 0.0f;    // chosen target note (0 = none)
        bool bypassed = false;  // nearest note is set to Bypass (or no allowed note)
        float noteAge = 0.0f;   // seconds since the current target started
    };

    void reset() noexcept { offset = base = gap = 0.0f; lastTarget = -1; noteAge = 0.0f; }

    /** Call on unvoiced detector updates (keeps the correction across short consonants). */
    void unvoiced (float dt) noexcept;

    /** rawMidi: detected pitch incl. vibrato; dt: seconds since the previous update. */
    Result process (float rawMidi, float dt, const QuantizerSettings& s) noexcept;

    /** Nearest allowed note (or -1). Also returns whether that note is in Bypass state. */
    static int nearestTarget (float midi, const QuantizerSettings& s, bool& bypass) noexcept;

    /** Graph-mode helper: exponential glide toward an externally provided target. */
    float glide (float rawMidi, float target, float retuneMs, float dt) noexcept;

private:
    float offset = 0.0f, base = 0.0f, noteAge = 0.0f, gap = 0.0f;
    int lastTarget = -1;
};

} // namespace omni::at
