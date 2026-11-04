#pragma once
#include "ModelConfig.h"
#include "SibilanceSplitter.h"
#include <atomic>
#include <functional>
#include <memory>

namespace omni::ai
{
/** Offline vocal transformation: dry vocal (host rate, mono) -> converted vocal (same rate & length).

      1. Sibilance pass 1: zero-phase 5 kHz split, sibilance mask; only the tonal band continues.
      2. Resample to 16 kHz; YIN F0 at 100 fps; F0 shifted by transpose + Range Matching.
      3. ONNX path (when models + runtime are available), in ~12 s chunks with 1 s crossfades:
            content_encoder.onnx(audio_16k) -> units@50fps -> x2 -> voice_decoder.onnx(units, f0, spk_embed) -> 48 kHz
         DSP path otherwise: granular pitch shift + formant/body/brightness EQ for the selected model.
      4. Resample back to the host rate, sibilance pass 2 (re-inject original high band), wet/dry Amount. */
class VoiceConversionEngine
{
public:
    struct Settings
    {
        juce::String voiceName;
        int voiceIndex = 0;
        float amount = 1.0f;       // wet/dry
        bool rangeMatching = true; // shift F0 by octaves toward the voice's centre
        int transposeSemis = 0;
        float sibilance = 0.8f;    // 0 = off, 1 = full original sibilance
    };

    using Progress = std::function<void (float progress01, const juce::String& stage)>;
    using ShouldCancel = std::function<bool()>;

    VoiceConversionEngine();
    ~VoiceConversionEngine();

    /** Scans the model search paths. Cheap; call before each render so newly installed models are picked up. */
    void refreshModels();

    /** "AI - ONNX Runtime 1.20.1 - 6 voices" or why the DSP fallback is active. */
    juce::String describeEngine() const;
    bool usesNeuralModel() const;
    juce::File getModelDirectory() const;

    juce::Result convert (const std::vector<float>& input, double sampleRate, const Settings& settings,
                          std::vector<float>& output, const Progress& progress, const ShouldCancel& cancel);

    /** Aborts a running ONNX Run() from another thread. */
    void terminate();

private:
    juce::Result runNeural (const std::vector<float>& x16k, const std::vector<float>& f0, const VoiceEntry& voice,
                            std::vector<float>& out48k, const Progress& progress, const ShouldCancel& cancel);
    static void renderDsp (const std::vector<float>& in, double sr, int modelIndex, float semis, std::vector<float>& out);
    static std::vector<float> resample (const std::vector<float>& in, double fromSr, double toSr, size_t outLen);

    struct Sessions;
    std::unique_ptr<Sessions> sessions;
    ModelSet models;
    juce::String modelError;
    juce::File loadedDir;
    std::atomic<bool> cancelled { false };
};
} // namespace omni::ai
