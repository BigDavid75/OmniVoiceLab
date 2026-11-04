#include "PluginProcessor.h"
#if ! OMNI_HEADLESS
 #include "PluginEditor.h"
#endif

OmniVoiceProcessor::OmniVoiceProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "OmniVoiceLab", omni::createLayout())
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
    pitch.prepare (sr);
    morph.prepare (sr);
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

void OmniVoiceProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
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

    // ---- Auto-Tune (with Metamorph range matching) ----
    const omni::Metamorph::Params mp { b (raw.morph_on), (int) v (raw.morph_model), v (raw.morph_amount),
                                       b (raw.morph_rangeMatching), b (raw.morph_transforming) };
    const omni::PitchEngine::Params pp { b (raw.tune_on), v (raw.tune_speed), v (raw.tune_flex), b (raw.tune_vibrato),
                                         (int) v (raw.tune_key), (int) v (raw.tune_scale), (int) v (raw.tune_pitch),
                                         omni::Metamorph::rangeShift (mp, pitch.getAverageMidi()) };
    pitch.process (m, n, pp, pitchRing);

    // ---- Metamorph ----
    morph.process (m, n, mp);
    telemetry.morph.push (m, n);

    // ---- Mutator ----
    mutator.process (m, n, { b (raw.mut_on), v (raw.mut_ring), (int) v (raw.mut_mode), v (raw.mut_shift), v (raw.mut_amount) });
    telemetry.carrierHz.store (mutator.carrierHz);

    // ---- Choir: mono -> stereo ----
    float* L = work.getWritePointer (0);
    float* R = work.getWritePointer (1);
    choir.process (m, L, R, n, { b (raw.choir_on), v (raw.choir_spread), v (raw.choir_depth), v (raw.choir_detune),
                                 v (raw.choir_humanize), v (raw.choir_mix) }, voices);

    // ---- master: output gain, limiter, bypass crossfade ----
    outGain.target = omni::dbToGain (-24.0f + v (raw.output) * 30.0f);
    for (int i = 0; i < n; ++i) { const float g = outGain.next(); L[i] *= g; R[i] *= g; }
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
            apvts.replaceState (tree);
        }
    }
}

#if OMNI_HEADLESS
juce::AudioProcessorEditor* OmniVoiceProcessor::createEditor() { return nullptr; }
#else
juce::AudioProcessorEditor* OmniVoiceProcessor::createEditor() { return new OmniVoiceEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OmniVoiceProcessor(); }
#endif
