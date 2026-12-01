#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cmath>

namespace omni::at
{
enum class Mode { Auto = 0, Graph = 1 };
enum class Quality { LowLatency = 0, HighQuality = 1 };
enum class Style { Modern = 0, Classic = 1 };
enum class InputType { Soprano = 0, AltoTenor = 1, LowMale = 2, Instrument = 3 };
enum class NoteState : int { On = 0, Bypass = 1, Remove = 2 };

inline constexpr int kKeyboardLow = 30;  // 78-note keyboard: MIDI 30 (F#1) .. 107 (B7)
inline constexpr int kKeyboardNotes = 78;

/** Value mappings shared by DSP and UI (all APVTS floats are stored normalised 0..1). */
struct Map
{
    static float retuneMs (float v) noexcept { return 400.0f * v * v; }          // 0..400 ms, fine control near 0
    static float retuneNorm (float ms) noexcept { return std::sqrt (juce::jlimit (0.0f, 400.0f, ms) / 400.0f); }
    static float throat (float v) noexcept { return 0.5f * std::pow (4.0f, v); }  // 50%..200%, 0.5 -> 100%
    static float vibRateHz (float v) noexcept { return 1.0f + 9.0f * v; }        // 1..10 Hz
    static float vibCents (float v) noexcept { return 100.0f * v; }              // 0..100 cents
    static float vibMs (float v) noexcept { return 1000.0f * v; }                // 0..1000 ms
};

/** Cached raw APVTS pointers for every Auto-Tune parameter (resolved once; lock-free reads). */
struct AutoTuneParameters
{
    std::atomic<float>* on = nullptr, *speed = nullptr, *flex = nullptr, *naturalVibrato = nullptr, *key = nullptr,
                       *scale = nullptr, *transpose = nullptr, *mode = nullptr, *quality = nullptr, *style = nullptr,
                       *input = nullptr, *humanize = nullptr, *formant = nullptr, *throat = nullptr, *midi = nullptr,
                       *octaveSync = nullptr, *vibRate = nullptr, *vibDepth = nullptr, *vibFormant = nullptr,
                       *vibAmp = nullptr, *vibDelay = nullptr, *vibOnset = nullptr, *graphRetune = nullptr;
    std::array<std::atomic<float>*, 12> notes {};

    void attach (juce::AudioProcessorValueTreeState& s)
    {
        auto g = [&s] (const char* id) { auto* p = s.getRawParameterValue (id); jassert (p != nullptr); return p; };
        on = g ("tune_on"); speed = g ("tune_speed"); flex = g ("tune_flex"); naturalVibrato = g ("tune_vibrato");
        key = g ("tune_key"); scale = g ("tune_scale"); transpose = g ("tune_pitch"); mode = g ("tune_mode");
        quality = g ("tune_quality"); style = g ("tune_style"); input = g ("tune_input"); humanize = g ("tune_humanize");
        formant = g ("tune_formant"); throat = g ("tune_throat"); midi = g ("tune_midi"); octaveSync = g ("tune_octaveSync");
        vibRate = g ("tune_vibRate"); vibDepth = g ("tune_vibDepth"); vibFormant = g ("tune_vibFormant");
        vibAmp = g ("tune_vibAmp"); vibDelay = g ("tune_vibDelay"); vibOnset = g ("tune_vibOnset");
        graphRetune = g ("tune_graphRetune");
        for (int i = 0; i < 12; ++i) notes[(size_t) i] = g (("tune_note" + juce::String (i)).toRawUTF8());
    }

    static float f (const std::atomic<float>* p) noexcept { return p->load (std::memory_order_relaxed); }
    static bool b (const std::atomic<float>* p) noexcept { return f (p) > 0.5f; }
    static int i (const std::atomic<float>* p) noexcept { return (int) std::lround (f (p)); }

    /** IDs of every Auto-Tune parameter (for A/B snapshots). */
    static juce::StringArray allIds()
    {
        juce::StringArray ids { "tune_on", "tune_speed", "tune_flex", "tune_vibrato", "tune_key", "tune_scale", "tune_pitch",
                                "tune_mode", "tune_quality", "tune_style", "tune_input", "tune_humanize", "tune_formant",
                                "tune_throat", "tune_midi", "tune_octaveSync", "tune_vibRate", "tune_vibDepth",
                                "tune_vibFormant", "tune_vibAmp", "tune_vibDelay", "tune_vibOnset", "tune_graphRetune" };
        for (int n = 0; n < 12; ++n) ids.add ("tune_note" + juce::String (n));
        return ids;
    }
};

/** Per-key states for the 78-note keyboard (used when Octave Sync is off). Written by the UI, read lock-free. */
struct KeyboardState
{
    std::array<std::atomic<int>, kKeyboardNotes> keys {};

    NoteState get (int midi) const noexcept
    {
        const int i = midi - kKeyboardLow;
        return (i >= 0 && i < kKeyboardNotes) ? (NoteState) keys[(size_t) i].load (std::memory_order_relaxed) : NoteState::On;
    }
    void set (int midi, NoteState s) noexcept
    {
        const int i = midi - kKeyboardLow;
        if (i >= 0 && i < kKeyboardNotes) keys[(size_t) i].store ((int) s, std::memory_order_relaxed);
    }
    juce::String toString() const
    {
        juce::String s;
        for (const auto& k : keys) s << juce::String (k.load());
        return s;
    }
    void fromString (const juce::String& s)
    {
        for (int i = 0; i < kKeyboardNotes; ++i)
            keys[(size_t) i].store (i < s.length() ? juce::jlimit (0, 2, (int) (s[i] - '0')) : 0);
    }
};

/** A/B comparison of the complete Auto-Tune parameter set (message thread only). */
class ABState
{
public:
    bool isB() const noexcept { return activeB; }

    /** Saves the live parameters into the active slot, then loads the other one. */
    void toggle (juce::AudioProcessorValueTreeState& s)
    {
        capture (s, activeB ? b : a);
        activeB = ! activeB;
        apply (s, activeB ? b : a);
    }
    void copyActiveToOther (juce::AudioProcessorValueTreeState& s) { capture (s, activeB ? a : b); }

    juce::ValueTree toValueTree() const
    {
        juce::ValueTree t ("AB");
        t.setProperty ("activeB", activeB, nullptr);
        for (auto& [k, v] : a) t.setProperty ("A_" + k, v, nullptr);
        for (auto& [k, v] : b) t.setProperty ("B_" + k, v, nullptr);
        return t;
    }
    void fromValueTree (const juce::ValueTree& t)
    {
        a.clear(); b.clear();
        activeB = t.getProperty ("activeB", false);
        for (int i = 0; i < t.getNumProperties(); ++i)
        {
            const auto name = t.getPropertyName (i).toString();
            const float v = (float) t.getProperty (name);
            if (name.startsWith ("A_")) a[name.substring (2)] = v;
            else if (name.startsWith ("B_")) b[name.substring (2)] = v;
        }
    }

private:
    using Slot = std::map<juce::String, float>;
    static void capture (juce::AudioProcessorValueTreeState& s, Slot& slot)
    {
        for (const auto& id : AutoTuneParameters::allIds())
            if (auto* p = s.getParameter (id)) slot[id] = p->getValue();
    }
    static void apply (juce::AudioProcessorValueTreeState& s, const Slot& slot)
    {
        if (slot.empty()) return; // first switch to an untouched slot keeps the current sound
        for (const auto& [id, v] : slot)
            if (auto* p = s.getParameter (id))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (v);
                p->endChangeGesture();
            }
    }
    Slot a, b;
    bool activeB = false;
};
} // namespace omni::at
