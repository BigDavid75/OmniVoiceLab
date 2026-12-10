// Offline checks for the native DSP: run with `ctest` or the OmniVoiceTests executable.
#include "PluginProcessor.h"
#include "ai_engine/F0Extractor.h"
#include "ai_engine/OnnxRuntimeLoader.h"
#include <cstdio>
#include <exception>
#include "AutoTune/DSP/AutoQuantizer.h"
#include "AutoTune/DSP/VibratoLFO.h"
#include "AutoTune/DSP/PitchDetector.h"
#include "Signature/SignatureSession.h"
#include "SharedData.h"
#include <atomic>
#include <cstdlib>
#include <new>

// ---- real-time safety probe: counts heap allocations made while `countAllocs` is set on this thread ----
static thread_local bool countAllocs = false;
static std::atomic<int> allocCount { 0 };
void* operator new (std::size_t n)
{
    if (countAllocs) allocCount.fetch_add (1);
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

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

/** Host transport for Graph Mode tests. */
struct TestPlayHead : juce::AudioPlayHead
{
    juce::int64 samplePos = 0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setIsPlaying (playing);
        info.setTimeInSamples (samplePos);
        info.setTimeInSeconds ((double) samplePos / 48000.0);
        info.setBpm (120.0);
        info.setPpqPosition ((double) samplePos / 48000.0 * 2.0);
        return info;
    }
};
TestPlayHead* activePlayHead = nullptr;
bool measureAllocs = false;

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
        countAllocs = measureAllocs;
        p.processBlock (buf, midi);
        countAllocs = false;
        if (activePlayHead) activePlayHead->samplePos += block;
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


/** Synthetic sung phrase: a melody in A minor with vowel-like spectral tilt, sibilant bursts, breath noise,
    slight pitch drift (so tuning has work to do) and optional room tail / noise / clipping. */
juce::AudioBuffer<float> makeVocal (double sr, double seconds, float baseMidi, float tiltDb, float noiseDb, float gain, bool clip, float drift = 0.25f, int seed = 3, bool sibilants = true)
{
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (2, n);
    juce::Random rng (seed);
    static constexpr int melody[] = { 0, 3, 5, 7, 5, 3, 0, -2, 0, 3, 7, 5 }; // A C D E D C A G A C E D
    const double noteLen = 0.5;
    double ph = 0;
    float hp = 0, prev = 0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const int k = (int) (t / noteLen);
        const double inNote = t - k * noteLen;
        const float midi = baseMidi + (float) melody[k % 12] + drift * (float) std::sin (k * 1.7) + 0.08f * (float) std::sin (2 * juce::MathConstants<double>::pi * 5.3 * t);
        const double hz = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
        ph += hz / sr;
        float v = 0;
        for (int h = 1; h <= 160; ++h) // full-band harmonic series (up to ~0.45 fs)
        {
            const double f = hz * h;
            if (f > sr * 0.45) break;
            // ~-6 dB/oct source above 500 Hz (speech-like long-term spectrum) plus the requested tilt
            const float amp = (float) std::pow (10.0, (tiltDb * std::log2 (f / 500.0)) / 20.0) / std::sqrt ((float) h) / (f > 500.0 ? (float) std::sqrt (f / 500.0) : 1.0f);
            v += amp * (float) std::sin (2 * juce::MathConstants<double>::pi * ph * h);
        }
        const bool gap = inNote > 0.44;                       // short breath gap between notes
        const float env = gap ? 0.0f : (float) juce::jmin (1.0, inNote / 0.03);
        float x = 0.18f * v * env;
        if (sibilants && k % 3 == 0 && inNote < 0.06)         // sibilant consonant at some note starts
        {
            const float w = rng.nextFloat() * 2 - 1;
            hp = 0.6f * (hp + w - prev);                        // crude high-pass
            prev = w;
            x = 0.12f * hp;
        }
        x += std::pow (10.0f, noiseDb / 20.0f) * (rng.nextFloat() * 2 - 1);
        x *= gain;
        if (clip) x = juce::jlimit (-1.0f, 1.0f, x);
        b.setSample (0, i, x);
        b.setSample (1, i, x);
    }
    return b;
}

double bufferDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    const int n = juce::jmin (a.getNumSamples(), b.getNumSamples());
    double num = 0, den = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < n; ++i)
        {
            const double d = a.getSample (c, i) - b.getSample (c, i);
            num += d * d;
            den += (double) a.getSample (c, i) * a.getSample (c, i);
        }
    return std::sqrt (num / juce::jmax (1e-12, den)); // relative RMS difference
}

/** Renders `src` through a live (plugin-role) processor in 512-sample blocks. */
juce::AudioBuffer<float> processLive (OmniVoiceProcessor& p, const juce::AudioBuffer<float>& src)
{
    juce::AudioBuffer<float> out (2, src.getNumSamples()), blk (2, 512);
    juce::MidiBuffer midi;
    for (int pos = 0; pos < src.getNumSamples(); pos += 512)
    {
        const int n = juce::jmin (512, src.getNumSamples() - pos);
        blk.clear();
        for (int c = 0; c < 2; ++c) blk.copyFrom (c, 0, src, c, pos, n);
        juce::AudioBuffer<float> view (blk.getArrayOfWritePointers(), 2, n);
        countAllocs = measureAllocs;
        p.processBlock (view, midi);
        countAllocs = false;
        for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, view, c, 0, n);
    }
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

static int runAllTests();

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0); // keep partial output if a test crashes (stdout is fully buffered when piped on Windows)
    try
    {
        return runAllTests();
    }
    catch (const std::exception& e)
    {
        std::printf ("\nUNCAUGHT EXCEPTION: %s\n", e.what());
    }
    catch (...)
    {
        std::printf ("\nUNCAUGHT NON-STD EXCEPTION\n");
    }
    return 1;
}

static int runAllTests()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 48000.0;

    {
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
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
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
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
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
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
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner; // full default patch, every module on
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
        render (p, 196.0, 0.2, sr, 512);                 // let the 30 ms bypass crossfade finish
        auto byp = render (p, 196.0, 0.5, sr, 512);
        double maxErr = 0;
        double ph = 0;
        for (size_t i = 0; i < byp.size(); ++i) // the output must be exactly the (phase-restarted) input
        {
            ph += 196.0 / sr;
            float x = 0;
            for (int h = 1; h <= 6; ++h) x += (float) (std::sin (2 * juce::MathConstants<double>::pi * ph * h) / h);
            maxErr = std::max (maxErr, (double) std::abs (byp[i] - 0.25f * x));
        }
        check (maxErr < 5e-3, "Bypass passes input through (max error)", maxErr);

        // CPU: time 10 s of audio at 48 kHz
        set (p, "bypass", 0.0f);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        render (p, 196.0, 10.0, sr, 512);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        // must run well faster than real time even on shared CI runners (0.7x real time = 7 s for 10 s of audio)
        check (ms < 7000.0, "Realtime factor: ms to process 10 s (all modules)", ms);
    }
    {
        auto aOwner = std::make_unique<OmniVoiceProcessor>(); auto& a = *aOwner;
        set (a, "prep_air", 0.9f);
        set (a, "morph_model", 3.0f);
        a.setUiState (R"({"preset":"TEST","voices":[{"x":0.5,"z":0.25}]})");
        juce::MemoryBlock mb;
        a.getStateInformation (mb);
        auto bOwner = std::make_unique<OmniVoiceProcessor>(); auto& b = *bOwner;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        const bool ok = std::abs (b.apvts.getRawParameterValue ("prep_air")->load() - 0.9f) < 1e-4f
                        && (int) b.apvts.getRawParameterValue ("morph_model")->load() == 3
                        && b.getUiState().contains ("TEST") && std::abs (b.voices.x[0].load() - 0.5f) < 1e-6f;
        check (ok, "State save/restore round-trip (params + UI state)", ok ? 1 : 0);
    }



    // ================= Auto-Tune (rebuilt module) =================
    using namespace omni::at;
    auto harmonicTone = [] (double hz, double sampleRate, int count) {
        std::vector<float> x ((size_t) count);
        double ph = 0;
        for (auto& v : x)
        {
            ph += hz / sampleRate;
            float s = 0;
            for (int h = 1; h <= 6; ++h) s += (float) (std::sin (2 * juce::MathConstants<double>::pi * ph * h) / h);
            v = 0.25f * s;
        }
        return x;
    };
    {
        // detector accuracy per Input Type (median of steady-state estimates, in cents)
        struct Case { InputType t; double hz; const char* name; };
        for (const auto& c : { Case { InputType::Soprano, 880.0, "Detector Soprano 880 Hz (cents err)" },
                               Case { InputType::AltoTenor, 220.0, "Detector Alto/Tenor 220 Hz (cents err)" },
                               Case { InputType::LowMale, 82.41, "Detector Low Male 82.41 Hz (cents err)" },
                               Case { InputType::Instrument, 1500.0, "Detector Instrument 1500 Hz (cents err)" } })
        {
            PitchDetector d;
            d.prepare (sr);
            d.setInputType (c.t);
            std::vector<float> est;
            for (float v : harmonicTone (c.hz, sr, (int) sr))
                if (d.push (v) && d.getEstimate().hz > 0) est.push_back (d.getEstimate().hz);
            std::sort (est.begin(), est.end());
            const double med = est.empty() ? 0.0 : est[est.size() / 2];
            const double cents = est.empty() ? 999.0 : 1200.0 * std::log2 (med / c.hz);
            check (std::abs (cents) < 1.0 && est.size() > 100, c.name, cents);
        }
    }
    {
        InputRangeAnalyzer a;
        a.prepare (sr);
        int r1 = -1, r2 = -1;
        a.start();
        for (float v : harmonicTone (523.25, sr, (int) (sr * 3))) if (r1 < 0) r1 = a.push (v);
        a.start();
        for (float v : harmonicTone (98.0, sr, (int) (sr * 3))) if (r2 < 0) r2 = a.push (v);
        check (r1 == (int) InputType::Soprano && r2 == (int) InputType::LowMale, "Auto-Detect: C5 -> Soprano, G2 -> Low Male", r1 * 10 + r2);
    }
    {
        // quantizer behaviours (Retune Speed / Humanize / Flex-Tune / Classic / note states / MIDI)
        const float dt = 0.0027f;
        auto run = [&] (QuantizerSettings qs, float input, float seconds) {
            AutoQuantizer q;
            AutoQuantizer::Result r;
            for (float t = 0; t < seconds; t += dt) r = q.process (input, dt, qs);
            return r;
        };
        QuantizerSettings qs;
        qs.scale = 0;
        qs.naturalVibrato = false;
        qs.retuneMs = 100.0f;
        // Humanize: a sustained A4 that drifts 40 cents sharp after 0.4 s -> the drift is corrected slower
        auto drift = [&] (float humanize) {
            QuantizerSettings h = qs;
            h.humanize = humanize;
            AutoQuantizer q;
            AutoQuantizer::Result r;
            for (float t = 0; t < 0.75f; t += dt) r = q.process (t < 0.4f ? 69.0f : 69.4f, dt, h); // 350 ms after the drift
            return r.outMidi - 69.0f;
        };
        const float fastRes = drift (0.0f), humanRes = drift (1.0f);
        std::printf ("       humanize drift residual: off %.4f st, on %.4f st\n", fastRes, humanRes);
        check (fastRes < 0.01f && humanRes > 0.08f, "Humanize: sustained-note drift corrected slower (residual st)", humanRes);
        qs.humanize = 0.0f;
        qs.flex = 1.0f;
        const auto flexed = run (qs, 69.3f, 0.5f);
        check (std::abs (flexed.outMidi - 69.3f) < 0.01f, "Flex-Tune 100%: 30 cents expression passes", flexed.outMidi);
        qs.flex = 0.0f;
        qs.style = Style::Classic;
        qs.retuneMs = 100.0f;
        const auto classic = run (qs, 69.5f, 0.025f); // constant-rate slew: 1 st per 100 ms -> 0.25 st in 25 ms
        check (std::abs ((69.5f - classic.outMidi) - 0.25f) < 0.04f, "Classic: linear slew 1 st / Retune ms (moved st)", 69.5f - classic.outMidi);
        qs.style = Style::Modern;
        qs.pitchClassStates[9] = NoteState::Remove;   // A removed
        const auto removed = run (qs, 69.1f, 0.3f);
        check (removed.target == 68.0f || removed.target == 70.0f, "Note state Remove: A4 -> G#4/A#4", removed.target);
        qs.pitchClassStates[9] = NoteState::Bypass;
        const auto bypassed = run (qs, 69.3f, 0.3f);
        check (bypassed.bypassed && std::abs (bypassed.outMidi - 69.3f) < 1e-4f, "Note state Bypass: no correction", bypassed.outMidi);
        qs.pitchClassStates[9] = NoteState::On;
        std::bitset<128> heldNotes;
        heldNotes.set (60);
        qs.midiTarget = true;
        qs.heldNotes = &heldNotes;
        const auto midiT = run (qs, 62.2f, 0.3f);
        check (midiT.target == 60.0f, "MIDI target notes: held C4 pulls D4 to C4", midiT.target);
    }
    {
        VibratoLFO lfo;
        VibratoLFO::Settings vs { 5.0f, 50.0f, 0.0f, 0.0f, 100.0f, 100.0f };
        float before = 0, after = 0;
        for (float t = 0; t < 1.0f; t += 0.001f)
        {
            const auto o = lfo.process (t, true, 0.001f, vs);
            if (t < 0.09f) before = std::max (before, std::abs (o.cents));
            if (t > 0.3f) after = std::max (after, std::abs (o.cents));
        }
        check (before < 0.01f && std::abs (after - 50.0f) < 1.0f, "Vibrato: silent during delay, 50 cents after onset", after);
    }
    {
        // High Quality (Signalsmith Stretch) correction + latency report
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
        isolateTune (p);
        set (p, "tune_quality", 1.0f);
        set (p, "tune_speed", 0.0f); set (p, "tune_flex", 0.0f); set (p, "tune_scale", 0.0f); set (p, "tune_vibrato", 0.0f);
        p.setPlayConfigDetails (2, 2, sr, 256);
        p.prepareToPlay (sr, 256);
        const auto out = render (p, 440.0 * std::pow (2.0, 35.0 / 1200.0), 2.5, sr);
        const double cents = 1200.0 * std::log2 (estimatePitch (out, sr) / 440.0);
        check (std::abs (cents) < 12.0, "High Quality mode pulls A4+35c to A4 (cents err)", cents);
        check (p.getLatencySamples() > 1000 && p.getLatencySamples() < 6000, "High Quality reports its latency (samples)", p.getLatencySamples());
    }
    {
        // Throat Length 200% (formant correction on) lowers the spectral envelope, pitch unchanged
        auto centroid = [&] (const std::vector<float>& y) {
            juce::dsp::FFT fft (13);
            std::vector<float> buf (16384, 0.0f);
            const size_t off = y.size() - 8192;
            for (int i = 0; i < 8192; ++i) buf[(size_t) i] = y[off + (size_t) i] * (0.5f - 0.5f * std::cos (2 * juce::MathConstants<float>::pi * i / 8191.0f));
            fft.performFrequencyOnlyForwardTransform (buf.data());
            double num = 0, den = 0;
            for (int k = 1; k < 4096; ++k) { num += k * (double) buf[(size_t) k]; den += buf[(size_t) k]; }
            return num / den * sr / 8192.0;
        };
        auto renderThroat = [&] (float throatNorm) {
            auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
            isolateTune (p);
            set (p, "tune_scale", 0.0f);
            set (p, "tune_throat", throatNorm);
            p.setPlayConfigDetails (2, 2, sr, 256);
            p.prepareToPlay (sr, 256);
            return render (p, 220.0, 1.5, sr);
        };
        const auto normal = renderThroat (0.5f), longThroat = renderThroat (1.0f);
        const double ratio = centroid (longThroat) / centroid (normal);
        const double pitchCents = 1200.0 * std::log2 (estimatePitch (longThroat, sr) / 220.0);
        check (ratio < 0.85 && std::abs (pitchCents) < 15.0, "Throat 200% lowers formant centroid, keeps pitch (ratio)", ratio);
    }
    {
        // Graph Mode end to end: Track Pitch -> Make Notes -> edit -> Graph playback -> undo -> curve -> recall
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
        isolateTune (p);
        set (p, "tune_scale", 1.0f); // C major
        p.setPlayConfigDetails (2, 2, sr, 256);
        p.prepareToPlay (sr, 256);
        TestPlayHead ph;
        p.setPlayHead (&ph);
        activePlayHead = &ph;

        p.setTrackPitch (true);
        render (p, 220.0, 1.0, sr);   // A3
        render (p, 261.63, 1.0, sr);  // C4
        p.setTrackPitch (false);
        p.syncAutoTune();
        auto& g = p.getGraph();
        const float capA = g.detectedAt ((int) (0.5 / kFrameSeconds)), capC = g.detectedAt ((int) (1.5 / kFrameSeconds));
        check (std::abs (capA - 57.0f) < 0.1f && std::abs (capC - 60.0f) < 0.1f, "Track Pitch captures the contour at the playhead (A3 midi)", capA);

        const int made = p.makeGraphNotes();
        bool targetsOk = made == 2 && g.notes().size() == 2 && g.notes()[0].targetMidi == 57.0f && g.notes()[1].targetMidi == 60.0f;
        check (targetsOk, "Make Notes: 2 notes, targets A3 / C4", made);

        // raise the first note to B3 (undoable) and play it back in Graph Mode
        const int firstId = g.notes().empty() ? 0 : g.notes()[0].id;
        omni::at::GraphEdits::perform (p.getGraphUndo(), g, "Move note",
                                       [firstId] (GraphTimelineData& d) { if (auto* n = d.findNote (firstId)) n->targetMidi = 59.0f; },
                                       [&p] { p.graphEdited(); });
        p.syncAutoTune();
        set (p, "tune_mode", 1.0f);
        set (p, "tune_graphRetune", 0.0f);
        auto playSegment = [&] (double hz, double fromSec, double seconds) {
            ph.samplePos = (juce::int64) (fromSec * sr);
            return estimatePitch (render (p, hz, seconds, sr), sr);
        };
        const double graphHz = playSegment (220.0, 0.0, 0.9);
        check (std::abs (1200 * std::log2 (graphHz / 246.94)) < 15, "Graph Mode plays the edited note (A3 -> B3, Hz)", graphHz);
        p.getGraphUndo().undo();
        p.syncAutoTune();
        const double undoneHz = playSegment (220.0, 0.0, 0.9);
        check (std::abs (1200 * std::log2 (undoneHz / 220.0)) < 15, "Undo restores the note (Hz)", undoneHz);

        // a drawn line overrides the note: second note region forced to E4 exactly
        omni::at::GraphEdits::perform (p.getGraphUndo(), g, "Draw line", [] (GraphTimelineData& d) {
            PitchCurve c;
            c.id = d.allocateId();
            c.isLine = true;
            c.points = { { (int) (1.0 / kFrameSeconds), 64.0f }, { (int) (2.0 / kFrameSeconds), 64.0f } };
            d.curves().push_back (c);
            d.touch();
        }, [&p] { p.graphEdited(); });
        p.syncAutoTune();
        const double curveHz = playSegment (261.63, 1.0, 0.9);
        check (std::abs (1200 * std::log2 (curveHz / 329.63)) < 15, "Line tool curve forces exact pitch (E4, Hz)", curveHz);
        // outside any edit Graph Mode leaves the performance untouched
        const double freeHz = playSegment (440.0 * std::pow (2.0, 35.0 / 1200.0), 3.0, 0.9);
        check (std::abs (1200 * std::log2 (freeHz / 440.0) - 35.0) < 10, "Graph Mode outside edits: no correction (cents)", 1200 * std::log2 (freeHz / 440.0));

        // project recall
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        if (auto dump = juce::SystemStats::getEnvironmentVariable ("OMNI_DUMP_STATE", {}); dump.isNotEmpty())
            juce::File (dump).replaceWithText (mb.toBase64Encoding());
        auto qOwner = std::make_unique<OmniVoiceProcessor>(); auto& q = *qOwner;
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        q.syncAutoTune();
        const bool recalled = q.getGraph().notes().size() == 2 && q.getGraph().curves().size() == 1
                              && std::abs (q.getGraph().detectedAt ((int) (0.5 / kFrameSeconds)) - capA) < 1e-5f
                              && (int) q.apvts.getRawParameterValue ("tune_mode")->load() == 1;
        check (recalled, "Graph edits + capture survive get/setStateInformation", recalled ? 1 : 0);

        // real-time safety: no heap allocation inside processBlock (Graph Mode + capture armed, then HQ)
        p.setTrackPitch (true);
        render (p, 220.0, 0.5, sr);              // warm-up
        allocCount.store (0);
        measureAllocs = true;
        render (p, 220.0, 1.0, sr);
        measureAllocs = false;
        const int llAllocs = allocCount.load();
        set (p, "tune_quality", 1.0f);
        render (p, 220.0, 0.5, sr);              // switch + warm-up of the Stretch engine
        allocCount.store (0);
        measureAllocs = true;
        render (p, 220.0, 1.0, sr);
        measureAllocs = false;
        check (llAllocs == 0 && allocCount.load() == 0, "processBlock allocates nothing (LL + HQ, Graph, capture)", llAllocs + allocCount.load());
        activePlayHead = nullptr;
        p.setPlayHead (nullptr);
    }


    // ================= Artist Signature Engine =================
    {
        using namespace omni::sig;
        std::printf ("\n-- Artist Signature Engine --\n");
        const auto male = makeVocal (sr, 6.0, 45.0f, 1.0f, -70.0f, 0.8f, false);             // low male, open/bright
        const auto female = makeVocal (sr, 6.0, 64.0f, -4.0f, -72.0f, 0.8f, false, 0.25f, 7); // high female, darker
        const auto rough = makeVocal (sr, 6.0, 52.0f, -2.0f, -30.0f, 5.0f, true, 0.4f, 11);   // noisy + clipped

        // ---- Vocal Analysis Engine: measured, not assumed ----
        {
            juce::AudioBuffer<float> sine (1, (int) sr * 3);
            for (int i = 0; i < sine.getNumSamples(); ++i) sine.setSample (0, i, 0.1f * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * i / sr));
            const float lufs = VocalAnalyzer::integratedLoudness (sine, sr);
            check (std::abs (lufs - (-23.01f)) < 0.3f, "Analysis: BS.1770 loudness of a -20 dBFS 1 kHz sine (LUFS)", lufs);
        }
        const auto am = VocalAnalyzer::analyse (male, sr), af = VocalAnalyzer::analyse (female, sr), ar = VocalAnalyzer::analyse (rough, sr);
        const float expMale = 440.0f * std::pow (2.0f, (45.0f + 3.0f - 69.0f) / 12.0f); // median of the melody ~ base + 3 st
        check (am.pitchValid && std::abs (am.f0MedianHz / expMale - 1.0f) < 0.08f, "Analysis: male F0 median (Hz)", am.f0MedianHz);
        check (af.pitchValid && af.f0MedianHz > am.f0MedianHz * 2.5f, "Analysis: female register above male (Hz)", af.f0MedianHz);
        const bool keyOk = (am.keyRoot == 9 && am.keyMinor) || (am.keyRoot == 0 && ! am.keyMinor);
        check (keyOk, "Analysis: key of an A-minor melody (A minor / relative C major)", am.keyRoot * 10 + (am.keyMinor ? 1 : 0));
        std::printf ("       SNR clean %.1f dB, rough %.1f dB\n", am.snrDb, ar.snrDb);
        std::printf ("       quality: clean %d [%s] | rough %d [%s]\n", am.qualityScore, am.issues.joinIntoString ("; ").toRawUTF8(),
                     ar.qualityScore, ar.issues.joinIntoString ("; ").toRawUTF8());
        check (ar.clippedRuns > 0 && ar.snrDb < am.snrDb - 15.0f && ar.qualityScore < am.qualityScore,
               "Analysis: noisy/clipped take flagged (quality score)", ar.qualityScore);
        const auto brightNoSib = makeVocal (sr, 6.0, 45.0f, 1.0f, -70.0f, 1.0f, false, 0.25f, 3, false);
        const auto darkNoSib = makeVocal (sr, 6.0, 45.0f, -5.0f, -70.0f, 1.0f, false, 0.25f, 3, false);
        const auto abr = VocalAnalyzer::analyse (brightNoSib, sr), adm = VocalAnalyzer::analyse (darkNoSib, sr);
        check (abr.tiltDbPerOct > adm.tiltDbPerOct + 4.0f, "Analysis: bright vs dark take of the same singer -> spectral tilt (dB/oct)", abr.tiltDbPerOct - adm.tiltDbPerOct);
        check (am.sibilanceFraction > 0.01f, "Analysis: sibilance detected (% of time)", am.sibilanceFraction * 100.0f);
        {
            juce::AudioBuffer<float> inv (male);
            inv.applyGain (1, 0, inv.getNumSamples(), -1.0f);
            check (VocalAnalyzer::analyse (inv, sr).correlation < -0.95f, "Analysis: polarity-inverted stereo -> correlation -1", VocalAnalyzer::analyse (inv, sr).correlation);
        }

        // ---- Artist reference intelligence ----
        ProfileLibrary lib;
        lib.loadBuiltIn (juce::String::fromUTF8 (SharedData::signature_profiles_json, SharedData::signature_profiles_jsonSize));
        Interpreter interp (lib);
        const auto ts = interp.interpret ("Make my vocals sound like Travis Scott.");
        const auto tsT = interp.buildTarget (ts);
        const bool tsOk = ! ts.references.empty() && ts.references[0].id == "travis-scott" && tsT.get ("layers.dbl") > 0.3f
                          && tsT.delayDiv == "1/4D" && tsT.characteristics.contains ("Melodic trap vocal production");
        check (tsOk, "Interpreter: 'sound like Travis Scott' -> melodic-trap production profile", tsOk ? 1 : 0);
        const auto be = interp.buildTarget (interp.interpret ("give me a billie eilish vibe"));
        check (be.get ("space.reverb") < tsT.get ("space.reverb") - 0.2f && be.get ("tuning.amount") < tsT.get ("tuning.amount") - 0.4f,
               "Interpreter: different artists -> different chains (reverb/tuning differ)", tsT.get ("tuning.amount") - be.get ("tuning.amount"));
        const auto unk = interp.interpret ("make me sound like Zorblax Quintet but wider");
        check (unk.unknownReferences.contains ("zorblax quintet") && unk.references.empty() && ! unk.descriptors.empty(),
               "Interpreter: unknown artist reported, not guessed", unk.unknownReferences.size());
        const auto rnb = interp.interpret ("Give me a polished contemporary R&B vocal");
        check (! rnb.references.empty() && rnb.references[0].id == "modern-rnb" && ! rnb.descriptors.empty(), "Interpreter: 'polished contemporary R&B'", (int) rnb.descriptors.size());
        const auto bg = interp.interpret ("Make the background vocals darker");
        check (! bg.descriptors.empty() && bg.descriptors[0].scope == "layers", "Interpreter: scope 'background vocals'", (int) bg.descriptors.size());
        check (interp.interpret ("make me sound exactly like travis scott").cloneRequest, "Interpreter: clone request detected (identity preserved)", 1);

        // ---- analysis drives the chain ----
        {
            ChainGenerator::Context ctx;
            const auto cm = ChainGenerator::generate (tsT, abr, nullptr, ctx), cf = ChainGenerator::generate (tsT, af, nullptr, ctx),
                       cd = ChainGenerator::generate (tsT, adm, nullptr, ctx);
            const float hpfM = omni::sig::Map::hpfHz (cm.params.at ("sig_eqHpf")), hpfF = omni::sig::Map::hpfHz (cf.params.at ("sig_eqHpf"));
            const float airM = omni::sig::Map::bipolarDb (cm.params.at ("sig_eqAir")), airD = omni::sig::Map::bipolarDb (cd.params.at ("sig_eqAir"));
            std::printf ("       air EQ: bright take %+.1f dB, dark take %+.1f dB (measured air %.1f / %.1f dB)\n", airM, airD, abr.bandDb[6], adm.bandDb[6]);
            check (hpfF > hpfM + 15.0f, "Generator: higher voice -> higher high-pass (Hz)", hpfF - hpfM);
            check (airD > airM + 2.0f, "Generator: darker take -> more air lift for the same style (dB)", airD - airM);
        }

        // ---- full session workflow on the live plug-in ----
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
        p.setPlayConfigDetails (2, 2, sr, 512);
        p.prepareToPlay (sr, 512);
        auto& ses = p.getSignatureSession();
        ses.setSource (male, sr, "male test take");
        ses.request ("Make my vocals sound like Travis Scott", false);

        // DAW keeps playing while the engine works off-thread: no allocations, blocks well within budget
        double worstMs = 0;
        std::vector<double> blockMs;
        int blocks = 0;
        allocCount.store (0);
        measureAllocs = true;
        {
            juce::AudioBuffer<float> blk (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; ses.isBusy() && i < 20000; ++i)
            {
                for (int c = 0; c < 2; ++c) blk.copyFrom (c, 0, male, c, (i * 512) % (male.getNumSamples() - 512), 512);
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                countAllocs = true;
                p.processBlock (blk, midi);
                countAllocs = false;
                const double dt = juce::Time::getMillisecondCounterHiRes() - t0;
                if (i >= 4) { worstMs = std::max (worstMs, dt); blockMs.push_back (dt); } // first blocks warm caches
                ++blocks;
                juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
            }
        }
        measureAllocs = false;
        ses.waitForJob (120000);
        std::sort (blockMs.begin(), blockMs.end());
        const double medMs = blockMs.empty() ? 0 : blockMs[blockMs.size() / 2], p99 = blockMs.empty() ? 0 : blockMs[(size_t) (blockMs.size() * 0.99)];
        std::printf ("       %d blocks while the job ran: median %.3f ms, p99 %.3f ms, worst %.3f ms (budget %.2f ms), allocations %d\n",
                     blocks, medMs, p99, worstMs, 512.0 / sr * 1000.0, allocCount.load());
        check (blocks > 20 && p99 < 512.0 / sr * 1000.0 * 0.5 && allocCount.load() == 0,
               "Playback during AI job: no allocations, p99 block time (ms)", p99);

        const auto& its = ses.getIterations();
        const auto& prop = ses.getProposal();
        check (ses.hasPendingProposal() && ! its.empty(), "Session: render -> evaluate -> refine produced iterations", (int) its.size());
        std::printf ("       iterations:");
        for (const auto& it : its)
        {
            std::printf (" [%.1f LUFS, peak %.1f:", it.analysis.integratedLufs, it.analysis.samplePeakDb);
            for (const auto& is : it.issues) std::printf (" %s;", is.name.toRawUTF8());
            std::printf ("]");
        }
        std::printf ("\n");
        const bool realModules = prop.params.at ("sig_dblOn") > 0.5f && prop.params.at ("sig_dlyOn") > 0.5f && prop.params.at ("sig_verbOn") > 0.5f
                                 && prop.params.at ("sig_compOn") > 0.5f && prop.params.at ("sig_satOn") > 0.5f && prop.params.at ("sig_atmOn") > 0.5f;
        check (realModules, "Chain: functional modules selected (EQ, comp, sat, doubles, atmos, delay, reverb)", realModules ? 1 : 0);
        {
            const auto& last = its.back();
            const float target = prop.loudnessTarget;
            const bool loudOk = std::abs (last.analysis.integratedLufs - target) < 1.5f || last.analysis.samplePeakDb > -1.6f;
            check (loudOk && last.analysis.samplePeakDb <= -0.9f && last.analysis.clippedRuns == 0,
                   "Refiner: final render near loudness target without clipping (LUFS)", last.analysis.integratedLufs);
            check (bufferDifference (*ses.getIterations().back().audio, male) > 0.3, "Processed audio genuinely differs from the original (rel. diff)",
                   bufferDifference (*ses.getIterations().back().audio, male));
        }

        // apply (transactional, confirmation for a customised rack)
        if (auto* prm = p.apvts.getParameter ("prep_air")) prm->setValueNotifyingHost (0.9f); // a "custom" rack
        const auto r1 = ses.apply (false);
        const auto r2 = ses.apply (true);
        bool applied = true;
        for (const auto& [id, v] : prop.params)
            if (std::abs (p.apvts.getRawParameterValue (id)->load() - v) > 1e-3f) { applied = false; std::printf ("       mismatch %s\n", id.toRawUTF8()); break; }
        check (r1 == SignatureSession::ApplyResult::NeedsConfirmation && r2 == SignatureSession::ApplyResult::Applied && applied
               && p.getSignatureOrder() == prop.order, "Apply: asks before replacing a custom rack, then sets every parameter", applied ? 1 : 0);

        // live processing with the applied chain matches the engine's own render
        {
            juce::AudioBuffer<float> warm (male);
            processLive (p, warm);
            const auto live = processLive (p, male);
            const float lufsLive = VocalAnalyzer::integratedLoudness (live, sr);
            const float lufsIter = VocalAnalyzer::integratedLoudness (*its.back().audio, sr);
            check (std::abs (lufsLive - lufsIter) < 1.5f, "Parameters reach the native DSP: live = rendered loudness (LU diff)", lufsLive - lufsIter);
        }

        // processing order affects the sound
        {
            Params params = ses.captureLive();
            params["sig_satDrive"] = 0.8f;
            const auto a = OfflineRenderer::render (male, sr, params, "eq,comp,sat", 120.0, {}, 0.0f);
            const auto b = OfflineRenderer::render (male, sr, params, "sat,comp,eq", 120.0, {}, 0.0f);
            check (bufferDifference (*a.audio, *b.audio) > 0.05, "Insert order changes the result (rel. diff)", bufferDifference (*a.audio, *b.audio));
        }

        // layers are independently controllable
        {
            Params params = ses.captureLive();
            const auto base = OfflineRenderer::render (male, sr, params, "eq,comp,sat", 120.0, {}, 0.0f);
            Params muted = params;
            muted["sig_dblMute"] = 1.0f;
            const auto noDbl = OfflineRenderer::render (male, sr, muted, "eq,comp,sat", 120.0, {}, 0.0f);
            Params solo = params;
            solo["sig_dblSolo"] = 1.0f;
            const auto soloDbl = OfflineRenderer::render (male, sr, solo, "eq,comp,sat", 120.0, {}, 0.0f);
            const double dMute = bufferDifference (*base.audio, *noDbl.audio), dSolo = bufferDifference (*base.audio, *soloDbl.audio);
            check (dMute > 0.05 && dSolo > dMute, "Layers: mute and solo of the Double change the mix (rel. diff)", dMute);
        }

        // follow-up instructions modify the current chain (and nothing else)
        auto followUp = [&] (const juce::String& text) {
            const auto before = ses.captureLive();
            ses.request (text, true);
            ses.waitForJob (120000);
            ses.apply (true);
            return std::make_pair (before, ses.captureLive());
        };
        {
            auto [b, a] = followUp ("Make it wider");
            check (a.at ("sig_width") > b.at ("sig_width") + 0.05f && std::abs (a.at ("sig_eqAir") - b.at ("sig_eqAir")) < 1e-4f && std::abs (a.at ("tune_speed") - b.at ("tune_speed")) < 1e-4f,
                   "Follow-up 'make it wider': width up, EQ/tuning untouched", a.at ("sig_width") - b.at ("sig_width"));
        }
        {
            auto [b, a] = followUp ("Reduce the reverb");
            check (a.at ("sig_leadVerb") < b.at ("sig_leadVerb") && std::abs (a.at ("sig_width") - b.at ("sig_width")) < 1e-4f, "Follow-up 'reduce the reverb': sends down, width kept", b.at ("sig_leadVerb") - a.at ("sig_leadVerb"));
        }
        {
            auto [b, a] = followUp ("Give me more tuning");
            check (a.at ("tune_speed") < b.at ("tune_speed") || b.at ("tune_speed") < 0.01f, "Follow-up 'more tuning': faster retune", b.at ("tune_speed") - a.at ("tune_speed"));
        }
        {
            auto [b, a] = followUp ("Make the background vocals darker");
            check (a.at ("sig_dblTone") < b.at ("sig_dblTone") && std::abs (a.at ("sig_eqAir") - b.at ("sig_eqAir")) < 1e-4f && std::abs (a.at ("sig_leadTone") - b.at ("sig_leadTone")) < 1e-4f,
                   "Follow-up 'background vocals darker': layer tone only", b.at ("sig_dblTone") - a.at ("sig_dblTone"));
        }
        {
            auto [b, a] = followUp ("Make the lead vocal drier");
            check (a.at ("sig_leadVerb") < b.at ("sig_leadVerb") && std::abs (a.at ("sig_dblVerb") - b.at ("sig_dblVerb")) < 1e-4f, "Follow-up 'lead vocal drier': lead sends only", b.at ("sig_leadVerb") - a.at ("sig_leadVerb"));
        }

        // A/B and undo
        {
            const auto after = ses.captureLive();
            ses.toggleAB();
            const auto shownBefore = ses.captureLive();
            ses.toggleAB();
            const auto back = ses.captureLive();
            check (std::abs (shownBefore.at ("sig_leadVerb") - after.at ("sig_leadVerb")) > 1e-4f && std::abs (back.at ("sig_leadVerb") - after.at ("sig_leadVerb")) < 1e-4f,
                   "A/B: previous vs current chain toggles exactly", 1);
            ses.undo();
            const auto undone = ses.captureLive();
            ses.redo();
            const auto redone = ses.captureLive();
            check (std::abs (undone.at ("sig_leadVerb") - after.at ("sig_leadVerb")) > 1e-4f && std::abs (redone.at ("sig_leadVerb") - after.at ("sig_leadVerb")) < 1e-4f,
                   "Undo / redo of an AI operation", 1);
        }

        // presets: save / modify / restore / rename / favorite / duplicate / export / import / delete
        {
            const auto saved = ses.captureLive();
            ses.savePreset ("Acceptance Trap");
            juce::String id;
            for (const auto& info : ses.presets.list()) if (info.name == "Acceptance Trap") id = info.id;
            if (auto* prm = p.apvts.getParameter ("sig_width")) prm->setValueNotifyingHost (0.0f);
            ses.loadPreset (id);
            const bool restored = std::abs (ses.captureLive()["sig_width"] - saved.at ("sig_width")) < 1e-4f;
            ses.presets.rename (id, "Acceptance Trap 2");
            ses.presets.setFavorite (id, true);
            juce::String dupId, impId;
            ses.presets.duplicate (id, dupId);
            const auto exportFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("omni_preset_export.ovlpreset");
            const bool exported = ses.presets.exportTo (id, exportFile).wasOk();
            const bool imported = ses.presets.importFrom (exportFile, impId).wasOk();
            bool fav = false;
            for (const auto& info : ses.presets.list()) if (info.id == id) fav = info.favorite && info.name == "Acceptance Trap 2";
            for (const auto& x : { id, dupId, impId }) ses.presets.remove (x);
            exportFile.deleteFile();
            check (restored && fav && exported && imported && ! dupId.isEmpty(), "Presets restore exactly; rename/favorite/duplicate/export/import work", restored ? 1 : 0);
        }

        // session persistence in the DAW project
        {
            juce::MemoryBlock mb;
            p.getStateInformation (mb);
            auto qOwner = std::make_unique<OmniVoiceProcessor>(); auto& q = *qOwner;
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (q.getSignatureOrder() == p.getSignatureOrder() && ! q.getSignatureSession().toVar()["history"].getArray()->isEmpty()
                   && std::abs (q.apvts.getRawParameterValue ("sig_width")->load() - p.apvts.getRawParameterValue ("sig_width")->load()) < 1e-4f,
                   "Session (chain, order, history) survives project save/load", 1);
        }

        // reference audio matching: move the take toward a reference's tonal balance
        {
            auto rOwner = std::make_unique<OmniVoiceProcessor>(); auto& r = *rOwner;
            r.setPlayConfigDetails (2, 2, sr, 512);
            r.prepareToPlay (sr, 512);
            auto& rs = r.getSignatureSession();
            rs.setSource (female, sr, "dark take");
            rs.setReference (male, sr, "bright reference");
            rs.request ("Make my vocals have this kind of production", false);
            rs.waitForJob (120000);
            const auto& out = rs.getIterations().back().analysis;
            const auto refA = VocalAnalyzer::analyse (male, sr);
            const float before = std::abs (af.bandDb[6] - refA.bandDb[6]), after = std::abs (out.bandDb[6] - refA.bandDb[6]);
            check (rs.getTarget().sources.contains ("Reference audio") && after < before - 3.0f, "Reference matching moves air toward the reference (dB closer)", before - after);
        }

        // different recording conditions all produce working chains
        {
            auto rOwner = std::make_unique<OmniVoiceProcessor>(); auto& r = *rOwner;
            r.setPlayConfigDetails (2, 2, sr, 512);
            r.prepareToPlay (sr, 512);
            auto& rs = r.getSignatureSession();
            rs.setSource (rough, sr, "noisy clipped take");
            rs.request ("modern pop, make it upfront", false);
            rs.waitForJob (120000);
            const auto& prop2 = rs.getProposal();
            const auto& last = rs.getIterations().back().analysis;
            std::printf ("       rough take: gate %.2f;", prop2.params.at ("prep_gate"));
            for (const auto& it : rs.getIterations())
            {
                std::printf (" [%.1f LUFS, peak %.1f / pre %.1f:", it.analysis.integratedLufs, it.analysis.samplePeakDb, it.preCeilingPeakDb);
                for (const auto& is : it.issues) std::printf (" %s (%s);", is.name.toRawUTF8(), is.fix.toRawUTF8());
                std::printf ("]");
            }
            std::printf ("\n");
            check (prop2.params.at ("prep_gate") > 0.2f && last.samplePeakDb <= -0.9f, "Noisy/clipped take: gate engaged, output peak under -1 dBFS", last.samplePeakDb);
        }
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
        auto pOwner = std::make_unique<OmniVoiceProcessor>(); auto& p = *pOwner;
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
