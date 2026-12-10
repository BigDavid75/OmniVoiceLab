#pragma once
#include "SignatureDSP.h"
#include "../AutoTune/DSP/PitchShifterEngine.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

namespace omni::sig
{
enum InsertSlot { EQ = 0, Comp = 1, Sat = 2, kNumInserts = 3 };
enum Layer { Lead = 0, Double = 1, HarmUp = 2, HarmDown = 3, OctUp = 4, OctDown = 5, Atmos = 6, kNumLayers = 7 };

inline const char* layerKey (int l) noexcept
{
    static const char* keys[kNumLayers] = { "lead", "dbl", "hup", "hdn", "oup", "odn", "atm" };
    return keys[juce::jlimit (0, kNumLayers - 1, l)];
}
inline const char* layerName (int l) noexcept
{
    static const char* names[kNumLayers] = { "Lead", "Double", "Harmony Up", "Harmony Down", "Octave Up", "Octave Down", "Atmos" };
    return names[juce::jlimit (0, kNumLayers - 1, l)];
}
inline const char* insertKey (int s) noexcept
{
    static const char* keys[kNumInserts] = { "eq", "comp", "sat" };
    return keys[juce::jlimit (0, kNumInserts - 1, s)];
}

/** Raw parameter pointers for the whole signature chain (resolved once). */
struct SigParams
{
    std::atomic<float>* on = nullptr;
    std::atomic<float> *eqOn, *eqHpf, *eqLow, *eqMudFreq, *eqMud, *eqResFreq, *eqRes, *eqResQ, *eqPresFreq, *eqPres, *eqAir;
    std::atomic<float> *compOn, *compThresh, *compRatio, *compAttack, *compRelease, *compMakeup;
    std::atomic<float> *satOn, *satMode, *satDrive, *satTone, *satMix;
    std::atomic<float> *dlyOn, *dlyDiv, *dlyFeedback, *dlyTone, *dlyPingPong, *dlyReturn;
    std::atomic<float> *verbOn, *verbSize, *verbDamp, *verbPredelay, *verbTone, *verbReturn;
    std::atomic<float> *width, *out, *hupInterval, *hdnInterval;
    struct LayerP { std::atomic<float> *on, *gain, *pan, *mute, *solo, *tone, *verb, *dly; };
    std::array<LayerP, kNumLayers> layer {};

    void attach (juce::AudioProcessorValueTreeState& s);
};

/** Musical context for generated layers (read by the audio thread each block). */
struct LayerContext
{
    float leadHz = 0.0f;   // current (corrected) lead pitch, 0 = unvoiced
    int key = 0;
    uint16_t scaleMask = 0b111111111111;
    double bpm = 120.0;
};

/** The Artist Signature chain stage.
    processLead():   mono lead inserts (EQ / Compressor / Saturation) in a user-defined order.
    processStereo(): lead bus gain/pan/mute/solo, generated vocal layers, delay + reverb returns, width, output. */
class SignatureChain
{
public:
    void attach (juce::AudioProcessorValueTreeState& s) { p.attach (s); }
    void prepare (double sampleRate, int maxBlock);
    void processLead (float* mono, int n) noexcept;
    void processStereo (const float* leadMono, float* L, float* R, int n, const LayerContext& ctx) noexcept;

    /** Insert order, e.g. {EQ, Comp, Sat}. Any thread. */
    void setOrder (const std::array<int, kNumInserts>& order) noexcept;
    std::array<int, kNumInserts> getOrder() const noexcept;
    static juce::String orderToString (const std::array<int, kNumInserts>& o);
    static bool orderFromString (const juce::String& s, std::array<int, kNumInserts>& out);

    std::atomic<float> compGainReduction { 0.0f };
    std::array<std::atomic<float>, kNumLayers> layerPeak {};

    /** Diatonic interval (in semitones) `steps` scale degrees above (+) or below (-) `midi`. */
    static int diatonicOffset (int midi, int steps, int key, uint16_t mask) noexcept;

private:
    static float f (const std::atomic<float>* a) noexcept { return a->load (std::memory_order_relaxed); }
    static bool b (const std::atomic<float>* a) noexcept { return f (a) > 0.5f; }

    SigParams p;
    double sr = 48000.0;
    int maxBlock = 0;
    std::atomic<int> packedOrder { 0 | (1 << 4) | (2 << 8) };

    SigEQ eq;
    SigCompressor comp;
    SigSaturation sat;
    SigDelay delay;
    SigReverb reverb;

    struct LayerState
    {
        omni::at::PsolaShifter shifter, shifter2; // shifter2: opposite side of the Double pair
        omni::Biquad toneL, toneR;
        omni::Smooth gain, panL, panR;
        std::vector<float> delayLine, delayLine2;
        int dw = 0, dw2 = 0;
        float lastTone = -1.0f;
    };
    std::array<LayerState, kNumLayers> layers;
    omni::Biquad leadToneL, leadToneR;
    float leadLastTone = -1.0f;
    omni::Smooth leadGainL, leadGainR, outGain;
    std::vector<float> dlySend, verbSend, layerBuf, layerBuf2;
    double lfoPhase = 0.0;
};
} // namespace omni::sig
