#include "AutoTuneEngine.h"
#include <cmath>

namespace omni::at
{
AutoTuneEngine::AutoTuneEngine (AutoTuneParameters& params, KeyboardState& kb, GraphRenderBuffer& graph)
    : p (params), keyboard (kb), graphBuffer (graph) {}

void AutoTuneEngine::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    detector.prepare (sampleRate);
    analyzer.prepare (sampleRate);
    shifter.setHighQuality (AutoTuneParameters::i (p.quality) == (int) Quality::HighQuality);
    shifter.prepare (sampleRate, juce::jmax (32, maxBlock));
    quantizer.reset();
    vibrato.reset();
    tracker.prepare (sampleRate);
    held.reset();
    gain = gainTarget = 1.0f;
    readSettings();
    detector.setInputType ((InputType) AutoTuneParameters::i (p.input));
}

void AutoTuneEngine::readSettings() noexcept
{
    using P = AutoTuneParameters;
    enabled = P::b (p.on);
    mode = (Mode) P::i (p.mode);
    classic = P::i (p.style) == (int) Style::Classic;
    formantCorrection = P::b (p.formant) && ! classic; // Classic disables formant correction
    transpose = (float) P::i (p.transpose);
    throat = Map::throat (P::f (p.throat));
    graphRetuneMs = Map::retuneMs (P::f (p.graphRetune));

    qs.retuneMs = Map::retuneMs (P::f (p.speed));
    qs.flex = classic ? 0.0f : P::f (p.flex);      // Classic disables Flex-Tune
    qs.humanize = classic ? 0.0f : P::f (p.humanize);
    qs.naturalVibrato = P::b (p.naturalVibrato);
    qs.style = classic ? Style::Classic : Style::Modern;
    qs.key = P::i (p.key);
    qs.scale = P::i (p.scale);
    qs.octaveSync = P::b (p.octaveSync);
    for (int i = 0; i < 12; ++i) qs.pitchClassStates[(size_t) i] = (NoteState) P::i (p.notes[(size_t) i]);
    qs.keyboard = &keyboard;
    qs.midiTarget = P::b (p.midi);
    qs.heldNotes = &held;

    vs.rateHz = Map::vibRateHz (P::f (p.vibRate));
    vs.pitchCents = Map::vibCents (P::f (p.vibDepth));
    vs.formantVar = P::f (p.vibFormant);
    vs.ampVar = P::f (p.vibAmp);
    vs.delayMs = Map::vibMs (P::f (p.vibDelay));
    vs.onsetMs = Map::vibMs (P::f (p.vibOnset));

    shifter.setHighQuality (P::i (p.quality) == (int) Quality::HighQuality);
    const auto it = (InputType) P::i (p.input);
    if (it != detector.getInputType()) detector.setInputType (it);
}

void AutoTuneEngine::process (float* io, int n, const juce::MidiBuffer& midi, juce::AudioPlayHead* playHead, omni::PitchRing& webRing) noexcept
{
    ring = &webRing;
    readSettings();
    tracker.update (playHead, n);
    overrideNow = &graphBuffer.acquire();

    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isNoteOn()) held.set ((size_t) m.getNoteNumber());
        else if (m.isNoteOff()) held.reset ((size_t) m.getNoteNumber());
        else if (m.isAllNotesOff() || m.isAllSoundOff()) held.reset();
    }

    if (autoDetectRequest.exchange (false))
    {
        analyzer.start();
        autoDetectRunning.store (true);
    }

    constexpr int kSub = 32; // control rate: detector updates + shifter control every <= 32 samples
    for (int start = 0; start < n; start += kSub)
    {
        const int len = juce::jmin (kSub, n - start);
        for (int i = start; i < start + len; ++i)
        {
            if (analyzer.isActive())
            {
                const int r = analyzer.push (io[i]);
                if (r >= 0) { autoDetectResult.store (r); autoDetectRunning.store (false); }
            }
            if (detector.push (io[i])) onEstimate (i);
        }
        shifter.process (io + start, len, control);
        for (int i = start; i < start + len; ++i)
        {
            gain += (gainTarget - gain) * 0.01f;
            io[i] *= gain;
        }
    }
}

void AutoTuneEngine::onEstimate (int offset) noexcept
{
    const float dt = (float) detector.updateInterval();
    const auto& e = detector.getEstimate();
    const bool voiced = e.hz > 0.0f;
    const float raw = voiced ? 69.0f + 12.0f * std::log2 (e.hz / 440.0f) : 0.0f;
    const int frame = tracker.frameAt (offset, detector.latencySamples());
    const bool playing = tracker.playingNow();

    // ---- Graph Mode: Track Pitch capture onto the DAW timeline ----
    if (trackPitchArmed.load (std::memory_order_relaxed) && playing && frame >= 0 && frame < kMaxFrames)
        tracker.pushCapture ({ frame, raw, e.rms });

    float out = raw, target = 0.0f, noteAge = 0.0f;
    VibratoLFO::Output vib;
    if (voiced && enabled)
    {
        const bool graphFrame = mode == Mode::Graph && playing && frame >= 0 && frame < kMaxFrames
                                && ! std::isnan (overrideNow->target[(size_t) frame]);
        if (graphFrame)
        {
            const float tgt = overrideNow->target[(size_t) frame];
            float rt = overrideNow->retune[(size_t) frame];
            if (std::abs (tgt - graphLastTarget) > 0.5f) { graphLastTarget = tgt; graphNoteAge = 0.0f; }
            else graphNoteAge += dt;
            if (rt <= RenderedOverride::kExactCurve + 0.5f && rt > RenderedOverride::kExactCurve - 0.5f)
                out = quantizer.glide (raw, tgt, 0.0f, dt); // drawn curve: follow exactly
            else
            {
                if (rt < 0.0f) rt = graphRetuneMs;              // note uses the global Graph Retune Speed
                out = quantizer.glide (raw, tgt, rt, dt);
            }
            target = tgt;
            noteAge = graphNoteAge;
        }
        else if (mode == Mode::Graph)
        {
            out = raw; // no edit here: Graph Mode leaves the performance untouched
            quantizer.reset();
        }
        else
        {
            const auto res = quantizer.process (raw, dt, qs);
            out = res.outMidi;
            target = res.target;
            noteAge = res.noteAge;
        }
        vib = vibrato.process (noteAge, true, dt, vs);
        out += vib.cents / 100.0f + transpose;
    }
    else
    {
        quantizer.unvoiced (dt);
        vib = vibrato.process (0.0f, false, dt, vs);
        if (enabled) out = voiced ? raw + transpose : 0.0f;
    }

    const float shiftSemis = enabled ? (voiced ? out - raw : transpose) : 0.0f;
    control.ratio = std::pow (2.0f, juce::jlimit (-24.0f, 24.0f, shiftSemis) / 12.0f);
    control.periodSamples = voiced ? (float) (sr / e.hz) : 0.0f;
    control.f0Hz = voiced ? e.hz : 0.0f;
    control.formantCorrection = formantCorrection;
    control.formantFactor = enabled ? (1.0f / throat) * vib.formantFactor : 1.0f;
    gainTarget = enabled ? vib.gain : 1.0f;
    lastCents.store (voiced && target > 0 ? (raw - target) * 100.0f : 0.0f, std::memory_order_relaxed);
    outputHz = voiced && out > 0 ? 440.0f * std::pow (2.0f, (out - 69.0f) / 12.0f) : 0.0f;

    // ---- telemetry: web pitch graph + native visualizer ----
    const float shownTarget = target > 0 ? target + (enabled ? transpose : 0.0f) : 0.0f;
    ring->push ({ voiced ? raw : 0.0f, voiced ? out : 0.0f, shownTarget });
    int s1, n1, s2, n2;
    visFifo.prepareToWrite (1, s1, n1, s2, n2);
    if (n1 + n2 > 0) visData[(size_t) (n1 > 0 ? s1 : s2)] = { voiced ? raw : 0.0f, voiced ? out : 0.0f, shownTarget };
    visFifo.finishedWrite (n1 + n2);
}
} // namespace omni::at
