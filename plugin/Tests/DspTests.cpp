// Offline checks for the native DSP: run with `ctest` or the OmniVoiceTests executable.
#include "PluginProcessor.h"
#include "ai_engine/F0Extractor.h"
#include "ai_engine/OnnxRuntimeLoader.h"
#include <cstdio>
#include "AutoTune/DSP/AutoQuantizer.h"
#include "AutoTune/DSP/VibratoLFO.h"
#include "AutoTune/DSP/PitchDetector.h"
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
        OmniVoiceProcessor p;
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
            OmniVoiceProcessor p;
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
        OmniVoiceProcessor p;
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
        OmniVoiceProcessor q;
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
