#include "PluginProcessor.h"
#if ! OMNI_HEADLESS
 #include "PluginEditor.h"
#endif

OmniVoiceProcessor::OmniVoiceProcessor (Role r)
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "OmniVoiceLab", omni::createLayout()),
      role (r)
{
    raw.bypass = apvts.getRawParameterValue ("bypass");
    raw.input = apvts.getRawParameterValue ("input");
    raw.output = apvts.getRawParameterValue ("output");
    raw.prep_on = apvts.getRawParameterValue ("prep_on");
    raw.prep_gate = apvts.getRawParameterValue ("prep_gate");
    raw.prep_deEss = apvts.getRawParameterValue ("prep_deEss");
    raw.prep_air = apvts.getRawParameterValue ("prep_air");
    raw.prep_lowCut = apvts.getRawParameterValue ("prep_lowCut");
    raw.prep_presence = apvts.getRawParameterValue ("prep_presence");
    raw.prep_warmth = apvts.getRawParameterValue ("prep_warmth");
    raw.tune_on = apvts.getRawParameterValue ("tune_on");
    raw.tune_speed = apvts.getRawParameterValue ("tune_speed");
    raw.tune_flex = apvts.getRawParameterValue ("tune_flex");
    raw.tune_vibrato = apvts.getRawParameterValue ("tune_vibrato");
    raw.tune_key = apvts.getRawParameterValue ("tune_key");
    raw.tune_scale = apvts.getRawParameterValue ("tune_scale");
    raw.tune_pitch = apvts.getRawParameterValue ("tune_pitch");
    raw.morph_on = apvts.getRawParameterValue ("morph_on");
    raw.morph_model = apvts.getRawParameterValue ("morph_model");
    raw.morph_amount = apvts.getRawParameterValue ("morph_amount");
    raw.morph_rangeMatching = apvts.getRawParameterValue ("morph_rangeMatching");
    raw.morph_transforming = apvts.getRawParameterValue ("morph_transforming");
    raw.morph_sibilance = apvts.getRawParameterValue ("morph_sibilance");
    raw.morph_transpose = apvts.getRawParameterValue ("morph_transpose");
    atParams.attach (apvts);
    signature.attach (apvts);
    if (role == Role::Plugin)
    {
        autoTuneController.startTimerHz (30);
        session = std::make_unique<omni::sig::SignatureSession> (*this);
    }
    raw.mut_on = apvts.getRawParameterValue ("mut_on");
    raw.mut_ring = apvts.getRawParameterValue ("mut_ring");
    raw.mut_mode = apvts.getRawParameterValue ("mut_mode");
    raw.mut_shift = apvts.getRawParameterValue ("mut_shift");
    raw.mut_amount = apvts.getRawParameterValue ("mut_amount");
    raw.choir_on = apvts.getRawParameterValue ("choir_on");
    raw.choir_spread = apvts.getRawParameterValue ("choir_spread");
    raw.choir_depth = apvts.getRawParameterValue ("choir_depth");
    raw.choir_detune = apvts.getRawParameterValue ("choir_detune");
    raw.choir_humanize = apvts.getRawParameterValue ("choir_humanize");
    raw.choir_mix = apvts.getRawParameterValue ("choir_mix");
}

OmniVoiceProcessor::~OmniVoiceProcessor()
{
    captureWatcher.stopTimer();
    autoTuneController.stopTimer();
    session.reset();
    worker.reset(); // terminates ONNX Runtime and joins the inference thread
}

bool OmniVoiceProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    const bool inOk = in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
    const bool outOk = out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
    return inOk && outOk;
}

void OmniVoiceProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    const int n = juce::jmax (1, samplesPerBlock);
    mono.setSize (1, n);
    work.setSize (2, n);
    dryCopy.setSize (2, n);
    prep.prepare (sr);
    autoTune.prepare (sr, n);
    signature.prepare (sr, n);
    reportedLatency = autoTune.latencySamples ((omni::at::Quality) omni::at::AutoTuneParameters::i (atParams.quality));
    setLatencySamples (reportedLatency);
    // Metamorph capture cache (mono, post Auto-Tune). Never reallocated while a take is being captured/processed.
    const int cacheLen = (int) (sr * maxCaptureSeconds);
    if (offlineCacheBuffer.getNumSamples() != cacheLen && morphState.load() != MorphState::Capturing && morphState.load() != MorphState::Processing)
    {
        offlineCacheBuffer.setSize (1, cacheLen, false, true, false);
        cacheWritePos.store (0);
    }
    mutator.prepare (sr);
    choir.prepare (sr);
    limiter.prepare ({ sr, (juce::uint32) n, 2 });
    limiter.setThreshold (-1.0f);
    limiter.setRelease (100.0f);
    inGain.prepare (sr, 30.0, omni::dbToGain (-24.0f + v (raw.input) * 36.0f));
    outGain.prepare (sr, 30.0, omni::dbToGain (-24.0f + v (raw.output) * 30.0f));
    bypassMix.prepare (sr, 30.0, b (raw.bypass) ? 1.0f : 0.0f);
    loadMeasurer.reset (sr, n);
    ownClock = 0.0;
}

void OmniVoiceProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (loadMeasurer, n);
    if (n == 0) return;

    // Hosts may exceed the announced block size: grow without freeing (rare, off the hot path).
    if (n > mono.getNumSamples())
    {
        mono.setSize (1, n, false, false, true);
        work.setSize (2, n, false, false, true);
        dryCopy.setSize (2, n, false, false, true);
    }

    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();

    // ---- input: keep a dry copy for bypass, sum to mono for the vocal chain ----
    float* m = mono.getWritePointer (0);
    for (int ch = 0; ch < 2; ++ch)
        dryCopy.copyFrom (ch, 0, buffer, juce::jmin (ch, juce::jmax (0, numIn - 1)), 0, n);
    if (numIn == 0) dryCopy.clear();
    juce::FloatVectorOperations::copy (m, dryCopy.getReadPointer (0), n);
    if (numIn > 1)
    {
        juce::FloatVectorOperations::add (m, dryCopy.getReadPointer (1), n);
        juce::FloatVectorOperations::multiply (m, 0.5f, n);
    }

    // ---- Artist Signature: capture the raw (pre-chain) stereo input for analysis ----
    if (sigCapturing.load (std::memory_order_acquire))
    {
        const int pos = sigCapturePos.load (std::memory_order_relaxed);
        const int count = juce::jmin (n, sigCapture.getNumSamples() - pos);
        if (count > 0)
        {
            for (int ch = 0; ch < 2; ++ch) sigCapture.copyFrom (ch, pos, dryCopy, ch, 0, count);
            sigCapturePos.store (pos + count, std::memory_order_release);
        }
        if (count < n) sigCapturing.store (false, std::memory_order_release); // buffer full: stop (UI picks it up)
    }

    inGain.target = omni::dbToGain (-24.0f + v (raw.input) * 36.0f);
    for (int i = 0; i < n; ++i) m[i] *= inGain.next();
    telemetry.input.push (m, n);

    // ---- Vocal Prep ----
    telemetry.prepIn.push (m, n);
    prep.process (m, n, { b (raw.prep_on), v (raw.prep_gate), v (raw.prep_deEss), v (raw.prep_air),
                          v (raw.prep_lowCut), v (raw.prep_presence), v (raw.prep_warmth) });
    telemetry.prepOut.push (m, n);
    telemetry.gateOpen.store (prep.getGateOpen());
    telemetry.deEssReduction.store (prep.getDeEssReduction());

    // ---- Auto-Tune (Auto/Graph mode, MIDI target notes, host transport) ----
    autoTune.process (m, n, midi, getPlayHead(), pitchRing);

    // ---- Metamorph: capture the (tuned) vocal into the offline cache; optional audition of the render ----
    if (isCapturing.load (std::memory_order_acquire))
    {
        const int pos = cacheWritePos.load (std::memory_order_relaxed);
        const int count = juce::jmin (n, offlineCacheBuffer.getNumSamples() - pos);
        if (count > 0)
        {
            offlineCacheBuffer.copyFrom (0, pos, m, count);
            cacheWritePos.store (pos + count, std::memory_order_release);
        }
        // a full cache is noticed by captureWatcher on the message thread, which stops and processes the take
    }
    else if (auditioning.load (std::memory_order_acquire) && b (raw.morph_on))
    {
        int pos = auditionPos.load (std::memory_order_relaxed);
        const int len = resultBuffer.getNumSamples();
        const float* r = resultBuffer.getReadPointer (0);
        for (int i = 0; i < n; ++i)
        {
            m[i] = len > 0 ? r[pos] : 0.0f;
            if (++pos >= len) pos = 0; // loop the take
        }
        auditionPos.store (pos, std::memory_order_relaxed);
    }
    telemetry.morph.push (m, n);

    // ---- Mutator ----
    mutator.process (m, n, { b (raw.mut_on), v (raw.mut_ring), (int) v (raw.mut_mode), v (raw.mut_shift), v (raw.mut_amount) });
    telemetry.carrierHz.store (mutator.carrierHz);

    // ---- Artist Signature: lead inserts (EQ / Compressor / Saturation in the generated order) ----
    signature.processLead (m, n);

    // ---- Choir: mono -> stereo ----
    float* L = work.getWritePointer (0);
    float* R = work.getWritePointer (1);
    choir.process (m, L, R, n, { b (raw.choir_on), v (raw.choir_spread), v (raw.choir_depth), v (raw.choir_detune),
                                 v (raw.choir_humanize), v (raw.choir_mix) }, voices);

    // ---- Artist Signature: lead bus, generated vocal layers, delay + reverb, width, output ----
    {
        omni::sig::LayerContext ctx;
        ctx.leadHz = autoTune.getOutputHz();
        ctx.key = omni::at::AutoTuneParameters::i (atParams.key);
        ctx.scaleMask = omni::at::Scales::mask (omni::at::AutoTuneParameters::i (atParams.scale));
        ctx.bpm = autoTune.tracker.tempo.load (std::memory_order_relaxed);
        signature.processStereo (m, L, R, n, ctx);
    }

    // ---- master: output gain, limiter, bypass crossfade ----
    outGain.target = omni::dbToGain (-24.0f + v (raw.output) * 30.0f);
    for (int i = 0; i < n; ++i) { const float g = outGain.next(); L[i] *= g; R[i] *= g; }
    {
        // true peak before the master limiter (which hard-clips at 0 dBFS) - lets the AI refiner see real overs
        float pk = 0.0f;
        for (int i = 0; i < n; ++i) pk = juce::jmax (pk, std::abs (L[i]), std::abs (R[i]));
        preCeilingPeak.store (pk, std::memory_order_relaxed);
    }
    {
        juce::dsp::AudioBlock<float> block (work.getArrayOfWritePointers(), 2, (size_t) n);
        limiter.process (juce::dsp::ProcessContextReplacing<float> (block));
    }
    bypassMix.target = b (raw.bypass) ? 1.0f : 0.0f;
    const float* dl = dryCopy.getReadPointer (0);
    const float* dr = dryCopy.getReadPointer (1);
    for (int i = 0; i < n; ++i)
    {
        const float bm = bypassMix.next();
        L[i] = L[i] * (1.0f - bm) + dl[i] * bm;
        R[i] = R[i] * (1.0f - bm) + dr[i] * bm;
    }

    for (int i = 0; i < n; ++i) { L[i] = juce::jlimit (-1.0f, 1.0f, L[i]); R[i] = juce::jlimit (-1.0f, 1.0f, R[i]); } // final safety ceiling

    // ---- Artist Signature audition: a rendered iteration / the original replaces the output (looped) ----
    if (auto* ab = sigAudition.load())
    {
        sigAuditionInUse.store (ab);
        if (sigAudition.load() == ab) // still current after publishing in-use
        {
            int pos = sigAuditionPos.load (std::memory_order_relaxed);
            const int len = ab->getNumSamples();
            const float* al = ab->getReadPointer (0);
            const float* ar = ab->getReadPointer (juce::jmin (1, ab->getNumChannels() - 1));
            for (int i = 0; i < n && len > 0; ++i)
            {
                L[i] = al[pos];
                R[i] = ar[pos];
                if (++pos >= len) pos = 0;
            }
            sigAuditionPos.store (pos, std::memory_order_relaxed);
        }
        sigAuditionInUse.store (nullptr);
    }

    telemetry.outL.push (L, n);
    telemetry.outR.push (R, n);

    if (numOut >= 2)
    {
        buffer.copyFrom (0, 0, work, 0, 0, n);
        buffer.copyFrom (1, 0, work, 1, 0, n);
        for (int ch = 2; ch < numOut; ++ch) buffer.clear (ch, 0, n);
    }
    else if (numOut == 1)
    {
        buffer.copyFrom (0, 0, work.getReadPointer (0), n, 0.5f);
        buffer.addFrom (0, 0, work.getReadPointer (1), n, 0.5f);
    }

    // ---- transport position for the UI timeline ----
    double pos = ownClock;
    if (auto* ph = getPlayHead())
        if (auto info = ph->getPosition())
            if (auto t = info->getTimeInSeconds()) pos = *t;
    ownClock += n / sr;
    telemetry.positionSec.store ((float) pos);
}

//==============================================================================
juce::String OmniVoiceProcessor::getUiState() const
{
    const juce::ScopedLock sl (uiLock);
    return uiState;
}

void OmniVoiceProcessor::setUiState (const juce::String& json)
{
    {
        const juce::ScopedLock sl (uiLock);
        uiState = json;
    }
    const auto parsed = juce::JSON::parse (json);
    if (auto* arr = parsed["voices"].getArray())
        for (int i = 0; i < juce::jmin (32, arr->size()); ++i)
        {
            voices.x[(size_t) i].store ((float) (double) (*arr)[i]["x"]);
            voices.z[(size_t) i].store ((float) (double) (*arr)[i]["z"]);
        }
}

void OmniVoiceProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("ui", getUiState(), nullptr);
    state.setProperty ("morphFile", getMorphOutputFile().getFullPathName(), nullptr);
    // Auto-Tune: Graph Mode document (captured contour + notes + curves, base64 blobs), keyboard, A/B
    {
        const juce::ScopedLock sl (graph.lock);
        state.appendChild (graph.toValueTree(), nullptr);
    }
    state.setProperty ("atKeyboard", keyboard.toString(), nullptr);
    if (session) state.appendChild (session->toValueTree(), nullptr);
    else state.setProperty ("sigOrder", getSignatureOrder(), nullptr);
    state.appendChild (abState.toValueTree(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void OmniVoiceProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.hasType (apvts.state.getType()))
        {
            setUiState (tree.getProperty ("ui").toString());
            tree.removeProperty ("ui", nullptr);
            // restore the last Metamorph render if its temp file still exists (so it can be dragged again)
            const juce::File f (tree.getProperty ("morphFile").toString());
            tree.removeProperty ("morphFile", nullptr);
            if (f.existsAsFile() && morphState.load() == MorphState::Idle)
            {
                const juce::ScopedLock sl (morphLock);
                morphFile = f;
                morphStage = "Restored previous render";
                morphState.store (MorphState::Ready);
            }
            // Auto-Tune Graph Mode document, 78-key states and A/B slots
            if (auto g = tree.getChildWithName ("AutoTuneGraph"); g.isValid())
            {
                {
                    const juce::ScopedLock sl (graph.lock);
                    graph.fromValueTree (g);
                }
                tree.removeChild (g, nullptr);
            }
            if (auto ab = tree.getChildWithName ("AB"); ab.isValid())
            {
                abState.fromValueTree (ab);
                tree.removeChild (ab, nullptr);
            }
            keyboard.fromString (tree.getProperty ("atKeyboard").toString());
            tree.removeProperty ("atKeyboard", nullptr);
            if (auto sg = tree.getChildWithName ("Signature"); sg.isValid())
            {
                if (session) session->fromValueTree (sg);
                else setSignatureOrder (sg.getProperty ("order").toString());
                tree.removeChild (sg, nullptr);
            }
            graphUndo.clearUndoHistory();
            graphEdited();
            apvts.replaceState (tree);
        }
    }
}

//==============================================================================
// Auto-Tune housekeeping (message thread)
//==============================================================================
void OmniVoiceProcessor::syncAutoTune()
{
    // Track Pitch captures -> Graph document
    {
        const juce::ScopedLock sl (graph.lock);
        autoTune.tracker.popCaptures ([this] (const omni::at::CapturePoint& c) { graph.addCapture (c); });
    }
    // visualizer history
    autoTune.popVisPoints ([this] (const omni::at::VisPoint& v) { visHistory.push_back (v); });
    if (visHistory.size() > 900) visHistory.erase (visHistory.begin(), visHistory.begin() + (long) (visHistory.size() - 600));

    // re-render the Graph Mode override and hand it to the audio thread (wait-free triple buffer)
    if (graphDirty.exchange (false))
    {
        const juce::ScopedLock sl (graph.lock);
        graph.render (graphBuffer.backBuffer());
        graphBuffer.publish();
    }

    // Auto-Detect Input Range result -> Input Type parameter
    const int detected = autoTune.takeAutoDetectResult();
    if (detected >= 0)
        if (auto* prm = apvts.getParameter ("tune_input"))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 ((float) detected));
            prm->endChangeGesture();
        }

    // Low Latency <-> High Quality changes the reported latency
    const int lat = autoTune.latencySamples ((omni::at::Quality) omni::at::AutoTuneParameters::i (atParams.quality));
    if (lat != reportedLatency)
    {
        reportedLatency = lat;
        setLatencySamples (lat);
    }
}

void OmniVoiceProcessor::setSignatureOrder (const juce::String& order)
{
    std::array<int, omni::sig::kNumInserts> o {};
    if (omni::sig::SignatureChain::orderFromString (order, o)) signature.setOrder (o);
}

void OmniVoiceProcessor::setSignatureAudition (const juce::AudioBuffer<float>* buffer)
{
    const auto* old = sigAudition.exchange (buffer);
    sigAuditionPos.store (0);
    // wait (briefly, message thread) until the audio thread has finished the block that may still read `old`
    if (old != nullptr)
        for (int i = 0; i < 500 && sigAuditionInUse.load() == old; ++i)
            juce::Thread::sleep (1);
}

void OmniVoiceProcessor::startSignatureCapture()
{
    const int len = (int) (juce::jmax (44100.0, sr) * kSigCaptureSeconds);
    if (sigCapture.getNumSamples() != len) sigCapture.setSize (2, len); // allocated here, never on the audio thread
    sigCapturePos.store (0);
    sigCapturing.store (true, std::memory_order_release);
}

juce::AudioBuffer<float> OmniVoiceProcessor::stopSignatureCapture()
{
    sigCapturing.store (false, std::memory_order_release);
    juce::Thread::sleep (5); // let a block in flight finish writing
    const int len = sigCapturePos.load (std::memory_order_acquire);
    juce::AudioBuffer<float> out (2, juce::jmax (0, len));
    for (int ch = 0; ch < 2 && len > 0; ++ch) out.copyFrom (ch, 0, sigCapture, ch, 0, len);
    return out;
}

void OmniVoiceProcessor::setTrackPitch (bool armed)
{
    autoTune.trackPitchArmed.store (armed);
}

int OmniVoiceProcessor::makeGraphNotes()
{
    syncAutoTune(); // include the newest captures
    std::array<omni::at::NoteState, 12> states {};
    for (int i = 0; i < 12; ++i) states[(size_t) i] = (omni::at::NoteState) omni::at::AutoTuneParameters::i (atParams.notes[(size_t) i]);
    const int key = omni::at::AutoTuneParameters::i (atParams.key), scale = omni::at::AutoTuneParameters::i (atParams.scale);
    int created = 0;
    omni::at::GraphEdits::perform (graphUndo, graph, "Make Notes",
                                   [&] (omni::at::GraphTimelineData& d) { created = d.makeNotes (key, scale, states); },
                                   [this] { graphEdited(); });
    return created;
}

void OmniVoiceProcessor::clearGraph()
{
    omni::at::GraphEdits::perform (graphUndo, graph, "Clear Graph",
                                   [] (omni::at::GraphTimelineData& d) { d.notes().clear(); d.curves().clear(); d.touch(); },
                                   [this] { graphEdited(); });
    const juce::ScopedLock sl (graph.lock);
    graph.clearCapture();
}

#if OMNI_HEADLESS
juce::AudioProcessorEditor* OmniVoiceProcessor::createEditor() { return nullptr; }
#else
juce::AudioProcessorEditor* OmniVoiceProcessor::createEditor() { return new OmniVoiceEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OmniVoiceProcessor(); }
#endif

//==============================================================================
// Metamorph offline AI workflow
//==============================================================================
class OmniVoiceProcessor::InferenceWorker : public juce::Thread
{
public:
    InferenceWorker (OmniVoiceProcessor& p, std::vector<float> audio, double rate, omni::ai::VoiceConversionEngine::Settings s)
        : juce::Thread ("OmniVoice Metamorph Inference"), owner (p), input (std::move (audio)), sampleRate (rate), settings (std::move (s)) {}

    ~InferenceWorker() override
    {
        owner.aiEngine.terminate();
        stopThread (10000);
    }

    void cancel()
    {
        signalThreadShouldExit();
        owner.aiEngine.terminate();
    }

    void run() override
    {
        auto& engine = owner.aiEngine;
        engine.refreshModels();
        const auto engineName = engine.describeEngine();

        std::vector<float> rendered;
        auto result = engine.convert (
            input, sampleRate, settings, rendered,
            [this] (float p, const juce::String& stage) {
                owner.inferenceProgress.store (p);
                const juce::ScopedLock sl (owner.morphLock);
                owner.morphStage = stage;
            },
            [this] { return threadShouldExit(); });

        juce::File file;
        if (result.wasOk() && ! threadShouldExit())
        {
            file = owner.createOutputFile();
            result = writeWav (file, rendered);
        }

        // hand the result to the message thread; the weak reference protects against a deleted processor
        juce::WeakReference<OmniVoiceProcessor> weak (&owner);
        const bool cancelled = threadShouldExit();
        juce::MessageManager::callAsync ([weak, result, file, engineName, cancelled, data = std::move (rendered)]() mutable {
            if (auto* p = weak.get())
                p->finishInference (cancelled ? juce::Result::fail ("Cancelled") : result, file, std::move (data), engineName);
        });
    }

private:
    juce::Result writeWav (const juce::File& file, const std::vector<float>& audio)
    {
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        auto stream = file.createOutputStream();
        if (stream == nullptr) return juce::Result::fail ("Cannot write " + file.getFullPathName());

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 1, 24, {}, 0));
        if (writer == nullptr) return juce::Result::fail ("WAV writer could not be created");
        stream.release(); // the writer owns the stream now

        const float* channels[] = { audio.data() };
        if (! writer->writeFromFloatArrays (channels, 1, (int) audio.size())) return juce::Result::fail ("Writing the WAV failed (disk full?)");
        return juce::Result::ok();
    }

    OmniVoiceProcessor& owner;
    std::vector<float> input;
    double sampleRate;
    omni::ai::VoiceConversionEngine::Settings settings;
};

juce::File OmniVoiceProcessor::createOutputFile() const
{
    const auto modelIdx = juce::jlimit (0, omni::ai::kNumVocalModels - 1, (int) v (raw.morph_model));
    const auto name = juce::String ("Metamorph - ") + omni::ai::kVocalModels[modelIdx].name + " - "
                      + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".wav";
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("OmniVoiceLab").getChildFile (name);
}

void OmniVoiceProcessor::startCapture()
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto s = morphState.load();
    if (s == MorphState::Capturing || s == MorphState::Processing) return;
    if (offlineCacheBuffer.getNumSamples() == 0) offlineCacheBuffer.setSize (1, (int) (juce::jmax (44100.0, sr) * maxCaptureSeconds));
    auditioning.store (false);
    cacheWritePos.store (0);
    inferenceProgress.store (0.0f);
    {
        const juce::ScopedLock sl (morphLock);
        morphError = {};
        morphStage = "Capturing";
    }
    morphState.store (MorphState::Capturing);
    isCapturing.store (true, std::memory_order_release);
    captureWatcher.startTimerHz (10);
    sendChangeMessage();
}

void OmniVoiceProcessor::stopCaptureAndProcess()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (morphState.load() != MorphState::Capturing) return;
    isCapturing.store (false, std::memory_order_release);
    captureWatcher.stopTimer();
    startAIInference();
}

void OmniVoiceProcessor::startAIInference()
{
    JUCE_ASSERT_MESSAGE_THREAD
    const int len = cacheWritePos.load (std::memory_order_acquire);
    if (len < (int) (sr * 0.1))
    {
        const juce::ScopedLock sl (morphLock);
        morphError = "Capture too short - play at least a phrase while capturing";
        morphState.store (MorphState::Error);
        sendChangeMessage();
        return;
    }

    // flatten the cache into a contiguous vector owned by the worker
    std::vector<float> flat ((size_t) len);
    std::copy_n (offlineCacheBuffer.getReadPointer (0), len, flat.begin());

    omni::ai::VoiceConversionEngine::Settings s;
    s.voiceIndex = (int) v (raw.morph_model);
    s.voiceName = omni::ai::kVocalModels[juce::jlimit (0, omni::ai::kNumVocalModels - 1, s.voiceIndex)].name;
    s.amount = b (raw.morph_transforming) ? v (raw.morph_amount) : 0.0f;
    s.rangeMatching = b (raw.morph_rangeMatching);
    s.transposeSemis = (int) v (raw.morph_transpose);
    s.sibilance = v (raw.morph_sibilance);

    worker.reset(); // joins any finished worker
    morphState.store (MorphState::Processing);
    inferenceProgress.store (0.0f);
    worker = std::make_unique<InferenceWorker> (*this, std::move (flat), sr, s);
    worker->startThread (juce::Thread::Priority::low);
    sendChangeMessage();
}

void OmniVoiceProcessor::finishInference (juce::Result result, juce::File file, std::vector<float> rendered, juce::String engineDescription)
{
    JUCE_ASSERT_MESSAGE_THREAD
    {
        const juce::ScopedLock sl (morphLock);
        morphEngine = engineDescription;
        if (result.wasOk())
        {
            morphFile = file;
            morphStage = "Ready - drag the take into your DAW";
            morphError = {};
        }
        else
        {
            morphError = result.getErrorMessage();
            morphStage = {};
        }
    }
    if (result.wasOk())
    {
        // swap in the new take for audition (audio thread only reads it while `auditioning` is true)
        auditioning.store (false);
        resultBuffer.setSize (1, (int) rendered.size());
        resultBuffer.copyFrom (0, 0, rendered.data(), (int) rendered.size());
        auditionPos.store (0);
        morphState.store (MorphState::Ready);
    }
    else
        morphState.store (result.getErrorMessage() == "Cancelled" ? MorphState::Idle : MorphState::Error);
    sendChangeMessage();
}

void OmniVoiceProcessor::cancelInference()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (morphState.load() == MorphState::Capturing)
    {
        isCapturing.store (false);
        captureWatcher.stopTimer();
        morphState.store (MorphState::Idle);
        sendChangeMessage();
        return;
    }
    if (worker != nullptr) worker->cancel(); // finishInference() will move the state to Idle
}

void OmniVoiceProcessor::clearMorphResult()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (morphState.load() == MorphState::Processing || morphState.load() == MorphState::Capturing) return;
    auditioning.store (false);
    {
        const juce::ScopedLock sl (morphLock);
        if (morphFile.getParentDirectory().getFileName() == "OmniVoiceLab") morphFile.deleteFile();
        morphFile = juce::File();
        morphError = {};
        morphStage = {};
    }
    morphState.store (MorphState::Idle);
    sendChangeMessage();
}

void OmniVoiceProcessor::setAuditioning (bool shouldPlay)
{
    if (shouldPlay && (morphState.load() != MorphState::Ready || resultBuffer.getNumSamples() == 0)) return;
    auditionPos.store (0);
    auditioning.store (shouldPlay, std::memory_order_release);
    sendChangeMessage();
}

juce::File OmniVoiceProcessor::getMorphOutputFile() const
{
    const juce::ScopedLock sl (morphLock);
    return morphFile;
}

OmniVoiceProcessor::MorphStatus OmniVoiceProcessor::getMorphStatus() const
{
    MorphStatus st;
    st.state = morphState.load();
    st.maxSeconds = maxCaptureSeconds;
    st.capturedSeconds = sr > 0 ? cacheWritePos.load() / sr : 0.0;
    st.progress = inferenceProgress.load();
    st.auditioning = auditioning.load();
    const juce::ScopedLock sl (morphLock);
    st.stage = morphStage;
    st.engine = morphEngine;
    st.error = morphError;
    st.file = morphFile;
    st.modelDirectory = omni::ai::userModelDirectory();
    return st;
}

void OmniVoiceProcessor::CaptureWatcher::timerCallback()
{
    // auto-stop when the cache is full
    if (owner.morphState.load() == MorphState::Capturing
        && owner.cacheWritePos.load() >= owner.offlineCacheBuffer.getNumSamples())
        owner.stopCaptureAndProcess();
    else
        owner.sendChangeMessage(); // capture time display
}
