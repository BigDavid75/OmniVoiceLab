#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <array>
#include <vector>

namespace omni::sig
{
/** Measured description of a recording. Every field is computed from the audio; nothing is estimated
    from metadata or assumed. Fields that cannot be measured (e.g. pitch of an unpitched signal) are
    flagged invalid instead of being filled in. */
struct VocalAnalysis
{
    double sampleRate = 0, durationSec = 0;
    int channels = 0;

    // level & dynamics
    float integratedLufs = -70, loudnessRangeLu = 0, samplePeakDb = -100, rmsDb = -100, crestDb = 0;
    float dynamicRangeDb = 0;      // p95 - p10 of short-term (400 ms) loudness over active audio
    int clippedRuns = 0;           // runs of >= 3 consecutive samples at |x| >= 0.999
    float dcOffset = 0;

    // pitch
    bool pitchValid = false;
    float voicedFraction = 0, f0MedianHz = 0, f0LowHz = 0, f0HighHz = 0; // low/high = 5th/95th percentile
    float pitchSpreadSt = 0;       // p95 - p5 in semitones
    float meanAbsCents = 0;        // mean |deviation| of voiced frames from the nearest semitone (tuning tightness)
    juce::String reg;              // register name
    int keyRoot = -1;              // 0..11, -1 = unknown
    bool keyMinor = false;
    float keyConfidence = 0;       // correlation 0..1

    // tone
    std::array<float, 7> bandDb {};    // relative to total: sub<80, low 80-200, mud 200-500, mid 500-2k, presence 2-5k, sibilance 5-10k, air 10-16k
    float centroidHz = 0, tiltDbPerOct = 0;
    struct Resonance { float hz = 0, prominenceDb = 0; };
    std::vector<Resonance> resonances;  // strongest narrow peaks (150 Hz - 6 kHz), prominence >= 4 dB
    float sibilanceFraction = 0;        // share of time flagged sibilant
    float sibilanceLevelDb = 0;         // 5-10 kHz level during sibilant frames relative to voiced level

    // noise & harmonics
    float noiseFloorDb = -100, snrDb = 0, hnrDb = 0, bandwidthHz = 0;

    // space: median level 100-300 ms after phrase offsets relative to the phrase level (dry ~ -30 dB, wet ~ -12 dB)
    bool tailValid = false;
    float reverbTailDb = 0;

    // stereo
    float correlation = 1, sideToMidDb = -100;

    // recording quality
    int qualityScore = 100;
    juce::StringArray issues;

    // reference classification
    bool looksLikeFullMix = false;

    juce::var toVar() const;
    static juce::String bandName (int i);
};

class VocalAnalyzer
{
public:
    static VocalAnalysis analyse (const juce::AudioBuffer<float>& audio, double sampleRate);

    /** BS.1770-4 integrated loudness (LUFS) with K-weighting and absolute/relative gating. */
    static float integratedLoudness (const juce::AudioBuffer<float>& audio, double sampleRate, float* shortTermP10 = nullptr,
                                     float* shortTermP95 = nullptr);
};
} // namespace omni::sig
