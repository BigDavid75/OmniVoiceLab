#include "VoiceConversionEngine.h"
#include "F0Extractor.h"
#include "OnnxRuntimeLoader.h"
#include "../dsp/PitchEngine.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <map>

namespace omni::ai
{
struct VoiceConversionEngine::Sessions
{
   #if OMNI_WITH_ONNX
    std::unique_ptr<Ort::Session> encoder;
    std::map<juce::String, std::unique_ptr<Ort::Session>> decoders; // keyed by decoder file path
    std::unique_ptr<Ort::RunOptions> runOptions; // created lazily: Ort objects need the runtime to be loaded
   #endif
    juce::SpinLock runLock;                      // guards runOptions between worker and terminate()
};

#if OMNI_WITH_ONNX
namespace
{
std::unique_ptr<Ort::Session> openSession (const juce::File& f)
{
    Ort::SessionOptions so;
    so.SetIntraOpNumThreads (juce::jmax (1, juce::SystemStats::getNumCpus() - 1));
    so.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
   #if JUCE_WINDOWS
    return std::make_unique<Ort::Session> (OnnxRuntime::get().env(), f.getFullPathName().toWideCharPointer(), so);
   #else
    return std::make_unique<Ort::Session> (OnnxRuntime::get().env(), f.getFullPathName().toRawUTF8(), so);
   #endif
}
} // namespace
#endif

VoiceConversionEngine::VoiceConversionEngine() : sessions (std::make_unique<Sessions>()) {}
VoiceConversionEngine::~VoiceConversionEngine() = default;

void VoiceConversionEngine::refreshModels()
{
    userModelDirectory().createDirectory();
    for (const auto& dir : modelSearchPaths())
    {
        if (! dir.getChildFile ("voices.json").existsAsFile()) continue;
        ModelSet m;
        const auto r = ModelSet::load (dir, m);
        if (r.wasOk())
        {
            if (dir != loadedDir) // new model folder: drop cached sessions
            {
                sessions = std::make_unique<Sessions>();
                loadedDir = dir;
            }
            models = std::move (m);
            modelError = {};
            return;
        }
        modelError = r.getErrorMessage();
    }
    models = {};
    if (modelError.isEmpty()) modelError = "no voices.json in " + userModelDirectory().getFullPathName();
}

bool VoiceConversionEngine::usesNeuralModel() const { return models.isValid() && OnnxRuntime::get().isAvailable(); }

juce::File VoiceConversionEngine::getModelDirectory() const { return models.isValid() ? models.directory : userModelDirectory(); }

juce::String VoiceConversionEngine::describeEngine() const
{
    auto& ort = OnnxRuntime::get();
    if (usesNeuralModel())
        return "AI - ONNX Runtime " + ort.getVersion() + " - " + juce::String ((int) models.voices.size()) + " voice"
               + (models.voices.size() == 1 ? "" : "s") + (models.trained ? "" : " (untrained test graphs)");
    if (! ort.isAvailable()) return "DSP fallback - " + ort.getError();
    return "DSP fallback - " + modelError;
}

void VoiceConversionEngine::terminate()
{
    cancelled.store (true);
    if (sessions == nullptr) return;
   #if OMNI_WITH_ONNX
    const juce::SpinLock::ScopedLockType sl (sessions->runLock);
    if (sessions->runOptions) sessions->runOptions->SetTerminate();
   #endif
}

std::vector<float> VoiceConversionEngine::resample (const std::vector<float>& in, double fromSr, double toSr, size_t outLen)
{
    std::vector<float> out (outLen, 0.0f);
    if (in.empty() || outLen == 0) return out;
    const double ratio = fromSr / toSr; // input samples per output sample
    juce::WindowedSincInterpolator interp;
    // pad the input so the interpolator never reads past the end
    std::vector<float> padded (in);
    padded.resize (in.size() + 64, 0.0f);
    interp.process (ratio, padded.data(), out.data(), (int) outLen, (int) padded.size(), 0);
    return out;
}

juce::Result VoiceConversionEngine::convert (const std::vector<float>& input, double sr, const Settings& s,
                                             std::vector<float>& output, const Progress& progress, const ShouldCancel& cancel)
{
    if (input.size() < (size_t) (sr * 0.1)) return juce::Result::fail ("Capture is too short (need at least 0.1 s)");
    cancelled.store (false);
    const int modelIndex = juce::jlimit (0, kNumVocalModels - 1, s.voiceIndex);

    // ---- 1. sibilance pass 1 ----
    progress (0.02f, "Separating sibilance");
    const auto bands = SibilanceSplitter::analyse (input, sr);
    if (cancel()) return juce::Result::fail ("Cancelled");

    // ---- 2. 16 kHz + F0 ----
    progress (0.06f, "Tracking pitch");
    const size_t n16 = (size_t) std::ceil ((double) input.size() * ModelConfig::encoderSampleRate / sr);
    const auto x16k = resample (bands.low, sr, ModelConfig::encoderSampleRate, n16);
    const int frames = (int) ((n16 + ModelConfig::f0Hop - 1) / ModelConfig::f0Hop);
    auto f0 = F0Extractor::extract (x16k, frames, cancel);
    if (f0.empty()) return juce::Result::fail ("Cancelled");

    const bool neural = usesNeuralModel();
    const VoiceEntry* voice = neural ? &models.voiceFor (s.voiceName, modelIndex) : nullptr;
    const float centre = voice ? voice->centerMidi : kVocalModels[modelIndex].centerMidi;
    float semis = (float) s.transposeSemis;
    if (s.rangeMatching) semis += juce::jlimit (-24.0f, 24.0f, 12.0f * std::round ((centre - F0Extractor::medianMidi (f0)) / 12.0f));
    const float factor = std::pow (2.0f, semis / 12.0f);
    for (auto& v : f0)
        if (v > 0) v = juce::jlimit (ModelConfig::f0Min, ModelConfig::f0Max, v * factor);

    // ---- 3. conversion ----
    std::vector<float> wet;
    if (neural)
    {
        std::vector<float> out48;
        const auto r = runNeural (x16k, f0, *voice, out48, progress, cancel);
        if (r.failed()) return r;
        progress (0.92f, "Resampling");
        wet = resample (out48, ModelConfig::outputSampleRate, sr, input.size());
    }
    else
    {
        progress (0.3f, "Rendering (DSP fallback)");
        renderDsp (bands.low, sr, modelIndex, semis, wet);
        if (cancel()) return juce::Result::fail ("Cancelled");
    }

    // ---- 4. sibilance pass 2 + wet/dry ----
    progress (0.96f, "Restoring sibilance");
    SibilanceSplitter::remix (wet, sr, bands, s.sibilance);
    output.resize (input.size());
    for (size_t i = 0; i < input.size(); ++i)
        output[i] = juce::jlimit (-1.0f, 1.0f, wet[i] * s.amount + input[i] * (1.0f - s.amount));
    progress (1.0f, "Done");
    return juce::Result::ok();
}

juce::Result VoiceConversionEngine::runNeural (const std::vector<float>& x16k, const std::vector<float>& f0, const VoiceEntry& voice,
                                               std::vector<float>& out48, const Progress& progress, const ShouldCancel& cancel)
{
#if ! OMNI_WITH_ONNX
    juce::ignoreUnused (x16k, f0, voice, out48, progress, cancel);
    return juce::Result::fail ("built without ONNX Runtime");
#else
    try
    {
        if (! sessions->encoder)
        {
            progress (0.1f, "Loading content encoder");
            sessions->encoder = openSession (models.encoder);
        }
        const auto decKey = voice.decoder.getFullPathName();
        if (sessions->decoders.find (decKey) == sessions->decoders.end())
        {
            progress (0.12f, "Loading voice decoder");
            sessions->decoders[decKey] = openSession (voice.decoder);
        }
        {
            const juce::SpinLock::ScopedLockType sl (sessions->runLock);
            if (! sessions->runOptions) sessions->runOptions = std::make_unique<Ort::RunOptions>();
            sessions->runOptions->UnsetTerminate();
            if (cancelled.load()) sessions->runOptions->SetTerminate();
        }
        auto& enc = *sessions->encoder;
        auto& dec = *sessions->decoders[decKey];
        auto mem = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);

        const int totalFrames = (int) f0.size();
        constexpr int chunkFrames = 1200; // 12 s
        constexpr int overlapFrames = 100; // 1 s crossfade
        constexpr int alignPad = ModelConfig::encoderWindow / 2 - ModelConfig::f0Hop / 2; // 120: centres unit frames on F0 frames
        out48.assign ((size_t) totalFrames * ModelConfig::outputHop, 0.0f);

        std::vector<float> embed (voice.embedding);
        for (int start = 0; start < totalFrames; start += chunkFrames - overlapFrames)
        {
            if (cancel()) return juce::Result::fail ("Cancelled");
            const int end = std::min (totalFrames, start + chunkFrames);
            const int T = end - start;
            const int t50 = (T + 1) / 2;

            // --- encoder input: [alignPad zeros][chunk audio][zero tail] ---
            const int need = (t50 - 1) * ModelConfig::encoderHop + ModelConfig::encoderWindow;
            std::vector<float> audio ((size_t) need, 0.0f);
            for (int i = 0; i < need - alignPad; ++i)
            {
                const size_t k = (size_t) start * ModelConfig::f0Hop + (size_t) i;
                if (k < x16k.size()) audio[(size_t) (i + alignPad)] = x16k[k];
            }
            const std::array<int64_t, 2> audioShape { 1, (int64_t) need };
            auto audioT = Ort::Value::CreateTensor<float> (mem, audio.data(), audio.size(), audioShape.data(), 2);
            const char* encIn[] = { "audio_16k" };
            const char* encOut[] = { "units" };
            auto unitsOut = enc.Run (*sessions->runOptions, encIn, &audioT, 1, encOut, 1);
            const auto ushape = unitsOut[0].GetTensorTypeAndShapeInfo().GetShape();
            if (ushape.size() != 3 || ushape[2] != ModelConfig::unitDim) return juce::Result::fail ("content encoder returned an unexpected shape");
            const int got50 = (int) ushape[1];
            const float* u = unitsOut[0].GetTensorData<float>();

            // --- x2 nearest upsample to the decoder frame rate, F0 slice ---
            std::vector<float> units ((size_t) T * ModelConfig::unitDim);
            for (int t = 0; t < T; ++t)
            {
                const int src = std::min (got50 - 1, t / 2);
                std::copy_n (u + (size_t) src * ModelConfig::unitDim, ModelConfig::unitDim, units.data() + (size_t) t * ModelConfig::unitDim);
            }
            std::vector<float> f0c (f0.begin() + start, f0.begin() + end);

            const std::array<int64_t, 3> unitShape { 1, T, ModelConfig::unitDim };
            const std::array<int64_t, 2> f0Shape { 1, T };
            const std::array<int64_t, 2> spkShape { 1, ModelConfig::spkDim };
            std::array<Ort::Value, 3> decIn { Ort::Value::CreateTensor<float> (mem, units.data(), units.size(), unitShape.data(), 3),
                                              Ort::Value::CreateTensor<float> (mem, f0c.data(), f0c.size(), f0Shape.data(), 2),
                                              Ort::Value::CreateTensor<float> (mem, embed.data(), embed.size(), spkShape.data(), 2) };
            const char* decInNames[] = { "units", "f0", "spk_embed" };
            const char* decOut[] = { "audio" };
            auto audioOut = dec.Run (*sessions->runOptions, decInNames, decIn.data(), 3, decOut, 1);
            const float* y = audioOut[0].GetTensorData<float>();
            const auto ylen = (int64_t) audioOut[0].GetTensorTypeAndShapeInfo().GetElementCount();

            // --- overlap-add with linear crossfade over the overlap region ---
            const size_t base = (size_t) start * ModelConfig::outputHop;
            const int fadeLen = start > 0 ? overlapFrames * ModelConfig::outputHop : 0;
            for (int64_t i = 0; i < ylen && base + (size_t) i < out48.size(); ++i)
            {
                if (i < fadeLen)
                {
                    const float g = (float) i / (float) fadeLen;
                    out48[base + (size_t) i] = out48[base + (size_t) i] * (1.0f - g) + y[i] * g;
                }
                else
                    out48[base + (size_t) i] = y[i];
            }

            progress (0.15f + 0.75f * (float) end / (float) totalFrames, "Transforming");
            if (end == totalFrames) break;
        }
        return juce::Result::ok();
    }
    catch (const Ort::Exception& e)
    {
        if (cancel() || cancelled.load()) return juce::Result::fail ("Cancelled");
        const juce::SpinLock::ScopedLockType sl (sessions->runLock);
        sessions->encoder.reset(); // force a clean reload next time
        sessions->decoders.clear();
        return juce::Result::fail (juce::String ("ONNX Runtime: ") + e.what());
    }
#endif
}

void VoiceConversionEngine::renderDsp (const std::vector<float>& in, double sr, int modelIndex, float semis, std::vector<float>& out)
{
    const auto& m = kVocalModels[modelIndex];
    omni::PitchShifter shifter;
    shifter.prepare (sr);
    shifter.setRatio (std::pow (2.0f, semis / 12.0f));
    omni::Biquad formants[3], body, bright;
    static constexpr float baseHz[3] = { 700.0f, 1220.0f, 2600.0f };
    static constexpr float gains[3] = { 7.0f, 6.0f, 5.0f };
    for (int i = 0; i < 3; ++i) formants[i].setPeak (sr, baseHz[i] * m.formant, 2.2, gains[i]);
    body.setLowShelf (sr, 260.0, m.body);
    bright.setHighShelf (sr, 5000.0, m.bright);

    // The granular shifter's taps sit ~half a grain (default 30 ms) behind the input; render that much
    // extra tail and drop it from the front so the result lines up with the original (and its sibilance).
    const bool shifting = std::abs (semis) > 0.01f;
    const int delay = shifting ? (int) std::round (sr * 0.015) + 2 : 0;
    for (int i = 0; i < (int) (sr * 0.1); ++i) shifter.process (0.0f); // let ratio/engage smoothers settle
    out.assign (in.size(), 0.0f);
    for (size_t i = 0; i < in.size() + (size_t) delay; ++i)
    {
        float y = shifter.process (i < in.size() ? in[i] : 0.0f);
        y = body.process (y);
        for (auto& f : formants) y = f.process (y);
        y = bright.process (y);
        if (i >= (size_t) delay) out[i - (size_t) delay] = y;
    }
}
} // namespace omni::ai
