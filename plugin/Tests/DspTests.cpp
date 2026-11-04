// Offline checks for the native DSP: run with `ctest` or the OmniVoiceTests executable.
#include "PluginProcessor.h"
#include "ai_engine/F0Extractor.h"
#include "ai_engine/OnnxRuntimeLoader.h"
#include <cstdio>

namespace
{
int failures = 0;
void check (bool ok, const char* what, double value)
{
    std::printf ("[%s] %-48s %.3f\n", ok ? "PASS" : "FAIL", what, value);
    if (! ok) ++failures;
}

void set (OmniVoiceProcessor& p, const char* id, float value)
{
    auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id));
    jassert (prm != nullptr);
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

/** Autocorrelation pitch estimate (Hz) of a mono signal. */
double estimatePitch (const std::vector<float>& x, double sr)
{
    const int n = 4096, start = (int) x.size() - n - 2000;
    double best = 0; int bestLag = 0;
    for (int lag = (int) (sr / 1000); lag < (int) (sr / 70); ++lag)
    {
        double s = 0, e1 = 0, e2 = 0;
        for (int i = 0; i < n; ++i) { s += x[(size_t) (start + i)] * x[(size_t) (start + i + lag)]; e1 += x[(size_t) (start + i)] * x[(size_t) (start + i)]; e2 += x[(size_t) (start + i + lag)] * x[(size_t) (start + i + lag)]; }
        const double c = s / std::sqrt (e1 * e2 + 1e-12);
        if (c > best) { best = c; bestLag = lag; }
        if (best > 0.9 && c < best - 0.2) break; // first strong peak
    }
    return bestLag > 0 ? sr / bestLag : 0.0;
}

/** Render `seconds` of a harmonic-rich "voice" at hz through the processor; returns mono output. */
std::vector<float> render (OmniVoiceProcessor& p, double hz, double seconds, double sr = 48000.0, int block = 256, double* maxAbs = nullptr, bool* finite = nullptr)
{
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    std::vector<float> out;
    double phase = 0;
    const int total = (int) (seconds * sr);
    double peak = 0; bool ok = true;
    for (int done = 0; done < total; done += block)
    {
        for (int i = 0; i < block; ++i)
        {
            phase += hz / sr;
            float s = 0;
            for (int h = 1; h <= 6; ++h) s += (float) (std::sin (2 * juce::MathConstants<double>::pi * phase * h) / h);
            s *= 0.25f;
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        p.processBlock (buf, midi);
        for (int i = 0; i < block; ++i)
        {
            const float v = 0.5f * (buf.getSample (0, i) + buf.getSample (1, i));
            ok = ok && std::isfinite (v);
            peak = std::max (peak, (double) std::abs (v));
            out.push_back (v);
        }
    }
    if (maxAbs) *maxAbs = peak;
    if (finite) *finite = ok;
    return out;
}

void isolateTune (OmniVoiceProcessor& p)
{
    for (auto id : { "prep_on", "morph_on", "mut_on", "choir_on" }) set (p, id, 0.0f);
    set (p, "tune_on", 1.0f);
    set (p, "input", 0.667f);  // 0 dB
    set (p, "output", 0.8f);   // 0 dB
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 48000.0;

    {
        OmniVoiceProcessor p;
        p.setPlayConfigDetails (2, 2, sr, 256);
        p.prepareToPlay (sr, 256);
        isolateTune (p);
        set (p, "tune_speed", 0.0f);  // hard tune
        set (p, "tune_flex", 0.0f);
        set (p, "tune_scale", 0.0f);  // chromatic
        set (p, "tune_vibrato", 0.0f);
        const double in = 440.0 * std::pow (2.0, 35.0 / 1200.0); // A4 + 35 cents
        auto out = render (p, in, 2.0, sr);
        const double f = estimatePitch (out, sr);
        const double cents = 1200.0 * std::log2 (f / 440.0);
        check (std::abs (cents) < 12.0, "Auto-Tune pulls A4+35c to A4 (cents error)", cents);
    }
    {
        OmniVoiceProcessor p;
        p.setPlayConfigDetails (2, 2, sr, 256);
        p.prepareToPlay (sr, 256);
        isolateTune (p);
        set (p, "tune_speed", 0.0f);
        set (p, "tune_flex", 0.0f);
        set (p, "tune_scale", 1.0f); // C major: G#3 (207.65) must go to G3 or A3
        auto out = render (p, 207.65 * std::pow (2.0, 20.0 / 1200.0), 2.0, sr);
        const double midi = 69 + 12 * std::log2 (estimatePitch (out, sr) / 440.0);
        const double nearest = std::round (midi);
        const int pc = ((int) nearest % 12 + 12) % 12;
        check (std::abs (midi - nearest) < 0.15 && (pc == 7 || pc == 9), "C-major quantise of G#3 lands on G or A (midi)", midi);
    }
    {
        OmniVoiceProcessor p;
        p.setPlayConfigDetails (2, 2, sr, 256);
        p.prepareToPlay (sr, 256);
        isolateTune (p);
        set (p, "tune_pitch", 12.0f); // +1 octave
        set (p, "tune_speed", 0.0f);
        set (p, "tune_scale", 0.0f);
        const double f = estimatePitch (render (p, 220.0, 2.0, sr), sr);
        check (std::abs (1200.0 * std::log2 (f / 440.0)) < 15.0, "Pitch dial +12 st turns A3 into A4 (Hz)", f);
    }
    {
        OmniVoiceProcessor p; // full default patch, every module on
        p.setPlayConfigDetails (2, 2, sr, 512);
        p.prepareToPlay (sr, 512);
        for (int mode = 0; mode < 3; ++mode)
        {
            set (p, "mut_mode", (float) mode);
            double peak = 0; bool finite = true;
            render (p, 196.0, 1.0, sr, 512, &peak, &finite);
            check (finite && peak > 0.01 && peak <= 1.0, mode == 0 ? "Full chain (mutation) output finite, <= 0 dBFS" : mode == 1 ? "Full chain (android) output finite, <= 0 dBFS" : "Full chain (monster) output finite, <= 0 dBFS", peak);
        }
        set (p, "bypass", 1.0f);
        double peak = 0;
        render (p, 196.0, 0.5, sr, 512, &peak);
        check (std::abs (peak - 0.25 * 2.45) < 0.1, "Bypass passes input through (peak)", peak);

        // CPU: time 10 s of audio at 48 kHz
        set (p, "bypass", 0.0f);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        render (p, 196.0, 10.0, sr, 512);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        check (ms < 2500.0, "Realtime factor: ms to process 10 s (all modules)", ms);
    }
    {
        OmniVoiceProcessor a;
        set (a, "prep_air", 0.9f);
        set (a, "morph_model", 3.0f);
        a.setUiState (R"({"preset":"TEST","voices":[{"x":0.5,"z":0.25}]})");
        juce::MemoryBlock mb;
        a.getStateInformation (mb);
        OmniVoiceProcessor b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        const bool ok = std::abs (b.apvts.getRawParameterValue ("prep_air")->load() - 0.9f) < 1e-4f
                        && (int) b.apvts.getRawParameterValue ("morph_model")->load() == 3
                        && b.getUiState().contains ("TEST") && std::abs (b.voices.x[0].load() - 0.5f) < 1e-6f;
        check (ok, "State save/restore round-trip (params + UI state)", ok ? 1 : 0);
    }


    // ================= Metamorph (offline AI pipeline) =================
    {
        // crossover reconstruction + sibilance detection
        std::vector<float> x ((size_t) sr);
        juce::Random rng (1);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = (double) i / sr;
            const bool sibilant = t > 0.5 && t < 0.6; // 100 ms "sss" burst
            x[i] = sibilant ? (rng.nextFloat() * 2 - 1) * 0.3f : (float) (0.3 * std::sin (2 * juce::MathConstants<double>::pi * 220 * t));
        }
        auto bands = omni::ai::SibilanceSplitter::analyse (x, sr);
        double err = 0;
        for (size_t i = 0; i < x.size(); ++i) err = std::max (err, (double) std::abs (bands.low[i] + bands.high[i] - x[i]));
        check (err < 2e-3, "Sibilance split: low + high reconstructs input (max err)", err);
        const float inBurst = bands.mask[(size_t) (0.55 * sr)], inVowel = bands.mask[(size_t) (0.3 * sr)];
        check (inBurst > 0.9f && inVowel < 0.05f, "Sibilance mask: 1 in the noise burst, 0 on the vowel", inBurst - inVowel);
        std::vector<float> ai (x.size(), 0.0f); // "AI" output with no high band at all
        omni::ai::SibilanceSplitter::remix (ai, sr, bands, 1.0f);
        double hfBack = 0, hfOrig = 0;
        for (size_t i = (size_t) (0.52 * sr); i < (size_t) (0.58 * sr); ++i) { hfBack += ai[i] * ai[i]; hfOrig += bands.high[i] * bands.high[i]; }
        check (hfBack > 0.8 * hfOrig, "Sibilance remix restores the original burst (energy ratio)", hfBack / hfOrig);
    }
    {
        // F0 extractor accuracy on a 16 kHz tone
        std::vector<float> x16 (16000);
        for (size_t i = 0; i < x16.size(); ++i) x16[i] = 0.3f * (float) std::sin (2 * juce::MathConstants<double>::pi * 196.0 * (double) i / 16000.0);
        auto f0 = omni::ai::F0Extractor::extract (x16, 100);
        check (std::abs (f0[50] - 196.0f) < 2.0f, "F0 extractor: 196 Hz tone (Hz)", f0[50]);
    }
    {
        // DSP fallback engine: Range Matching moves A3 down an octave for "Gravel Baritone" (centre MIDI 50)
        omni::ai::VoiceConversionEngine eng;
        omni::ai::VoiceConversionEngine::Settings s;
        s.voiceIndex = 2; s.voiceName = "Gravel Baritone"; s.amount = 1.0f; s.rangeMatching = true; s.sibilance = 0.8f;
        std::vector<float> in ((size_t) (2 * sr)), out;
        for (size_t i = 0; i < in.size(); ++i)
        {
            const double ph = 220.0 * (double) i / sr;
            float v = 0;
            for (int h = 1; h <= 6; ++h) v += (float) (std::sin (2 * juce::MathConstants<double>::pi * ph * h) / h);
            in[i] = 0.25f * v;
        }
        const bool hadModels = (eng.refreshModels(), eng.usesNeuralModel());
        if (! hadModels)
        {
            auto r = eng.convert (in, sr, s, out, [] (float, const juce::String&) {}, [] { return false; });
            check (r.wasOk() && out.size() == in.size(), "DSP fallback render: ok, same length", (double) out.size());
            const double f = estimatePitch (out, sr);
            check (std::abs (1200 * std::log2 (f / 110.0)) < 25, "DSP fallback Range Matching A3 -> A2 (Hz)", f);
        }
    }
    {
        // ONNX path, when OMNIVOICE_MODEL_DIR points at exported graphs and the runtime is next to this binary
        auto& ort = omni::ai::OnnxRuntime::get();
        omni::ai::VoiceConversionEngine eng;
        eng.refreshModels();
        if (ort.isAvailable() && eng.usesNeuralModel())
        {
            omni::ai::VoiceConversionEngine::Settings s;
            s.voiceIndex = 0; s.voiceName = "Honeyed Soul"; s.amount = 1.0f;
            std::vector<float> in ((size_t) (14.5 * sr)), out; // > one 12 s chunk: exercises the crossfade
            for (size_t i = 0; i < in.size(); ++i) in[i] = 0.2f * (float) std::sin (2 * juce::MathConstants<double>::pi * 220.0 * (double) i / sr);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            auto r = eng.convert (in, sr, s, out, [] (float, const juce::String&) {}, [] { return false; });
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            bool finite = true;
            for (auto v : out) finite = finite && std::isfinite (v);
            std::printf ("       engine: %s\n", eng.describeEngine().toRawUTF8());
            check (r.wasOk() && finite && out.size() == in.size(), r.wasOk() ? "ONNX encoder+decoder render (ms for 14.5 s)" : r.getErrorMessage().toRawUTF8(), ms);
        }
        else
            std::printf ("[SKIP] ONNX render test (%s)\n", (ort.isAvailable() ? eng.describeEngine() : ort.getError()).toRawUTF8());
    }
    {
        // full processor workflow: capture -> stop -> background inference -> WAV in the temp folder
        OmniVoiceProcessor p;
        p.setPlayConfigDetails (2, 2, sr, 512);
        p.prepareToPlay (sr, 512);
        for (auto id : { "prep_on", "tune_on", "mut_on", "choir_on" }) set (p, id, 0.0f);
        p.startCapture();
        render (p, 220.0, 3.0, sr, 512);
        p.stopCaptureAndProcess();
        auto st = p.getMorphStatus();
        const bool wasProcessing = st.state == OmniVoiceProcessor::MorphState::Processing;
        for (int i = 0; i < 1200 && p.getMorphStatus().state == OmniVoiceProcessor::MorphState::Processing; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        st = p.getMorphStatus();
        std::printf ("       engine: %s | %s\n", st.engine.toRawUTF8(), st.error.toRawUTF8());
        check (wasProcessing && st.state == OmniVoiceProcessor::MorphState::Ready, "Capture -> Processing -> Ready", (double) (int) st.state);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (st.file));
        const double secs = reader ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
        check (reader != nullptr && std::abs (secs - 3.0) < 0.02 && reader->bitsPerSample == 24, "Rendered WAV in temp dir: 24-bit, 3.0 s (s)", secs);
        p.setAuditioning (true);
        double peak = 0;
        render (p, 220.0, 0.2, sr, 512, &peak);
        check (peak > 0.01, "Audition plays the render through the plug-in (peak)", peak);
        p.clearMorphResult();
        check (! st.file.existsAsFile() && p.getMorphStatus().state == OmniVoiceProcessor::MorphState::Idle, "Clear deletes the temp WAV", 1);
    }

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
