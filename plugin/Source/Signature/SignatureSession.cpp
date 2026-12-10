#include "SignatureSession.h"
#include "../PluginProcessor.h"
#include "SharedData.h"

namespace omni::sig
{
namespace
{
constexpr int kMaxIterations = 4;

bool sameParams (const Params& a, const Params& b)
{
    for (const auto& [k, v] : a)
    {
        auto it = b.find (k);
        if (it == b.end() || std::abs (it->second - v) > 1.0e-4f) return false;
    }
    return true;
}

juce::String timeLabel (const juce::Time& t) { return t.formatted ("%H:%M:%S"); }

/** Non-playing host transport that only reports a tempo (for tempo-synced delays in offline renders). */
struct TempoOnlyPlayHead : juce::AudioPlayHead
{
    double bpm = 120.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i;
        i.setBpm (bpm);
        i.setIsPlaying (false);
        return i;
    }
};

std::shared_ptr<juce::AudioBuffer<float>> asStereo (const juce::AudioBuffer<float>& b)
{
    auto out = std::make_shared<juce::AudioBuffer<float>> (2, b.getNumSamples());
    for (int c = 0; c < 2; ++c) out->copyFrom (c, 0, b, juce::jmin (c, b.getNumChannels() - 1), 0, b.getNumSamples());
    return out;
}

juce::Result readAudioFile (const juce::File& f, juce::AudioBuffer<float>& out, double& rate, double maxSeconds = 600.0)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return juce::Result::fail ("Unsupported or unreadable audio file: " + f.getFileName());
    const auto len = (int) std::min<juce::int64> (r->lengthInSamples, (juce::int64) (maxSeconds * r->sampleRate));
    out.setSize ((int) juce::jlimit (1u, 2u, r->numChannels), len);
    r->read (&out, 0, len, 0, true, out.getNumChannels() > 1);
    rate = r->sampleRate;
    return juce::Result::ok();
}
} // namespace

//==============================================================================
juce::var Snapshot::toVar (bool withParams) const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("label", label);
    o->setProperty ("time", time.toMilliseconds());
    o->setProperty ("order", order);
    if (withParams)
    {
        auto* p = new juce::DynamicObject();
        for (auto& [k, v] : params) p->setProperty (k, v);
        o->setProperty ("params", juce::var (p));
    }
    return juce::var (o);
}

Snapshot Snapshot::fromVar (const juce::var& v)
{
    Snapshot s;
    s.label = v["label"].toString();
    s.time = juce::Time ((juce::int64) v["time"]);
    s.order = v["order"].toString();
    if (auto* p = v["params"].getDynamicObject())
        for (auto& kv : p->getProperties()) s.params[kv.name.toString()] = (float) (double) kv.value;
    return s;
}

juce::var Iteration::toVar (int index) const
{
    auto* o = new juce::DynamicObject();
    auto r1 = [] (float v) { return std::round (v * 10.0f) / 10.0f; };
    o->setProperty ("index", index);
    o->setProperty ("lufs", r1 (analysis.integratedLufs));
    o->setProperty ("peakDb", r1 (juce::jmax (analysis.samplePeakDb, preCeilingPeakDb)));
    o->setProperty ("crestDb", r1 (analysis.crestDb));
    o->setProperty ("presenceDb", r1 (analysis.bandDb[4]));
    o->setProperty ("mudDb", r1 (analysis.bandDb[2]));
    o->setProperty ("airDb", r1 (analysis.bandDb[6]));
    o->setProperty ("sibilanceDb", r1 (analysis.sibilanceLevelDb));
    o->setProperty ("tailDb", analysis.tailValid ? juce::var (r1 (analysis.reverbTailDb)) : juce::var());
    o->setProperty ("correlation", std::round (analysis.correlation * 100.0f) / 100.0f);
    o->setProperty ("monoLossLu", r1 (monoLossLu));
    o->setProperty ("compGrDb", r1 (compGrDb));
    juce::Array<juce::var> is;
    for (const auto& i : issues)
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("name", i.name);
        x->setProperty ("detail", i.detail);
        x->setProperty ("fix", i.fix);
        is.add (juce::var (x));
    }
    o->setProperty ("issues", is);
    return juce::var (o);
}

//==============================================================================
OfflineRenderer::Result OfflineRenderer::render (const juce::AudioBuffer<float>& src, double sr, const Params& params,
                                                 const juce::String& order, double bpm, const std::function<bool()>& cancelled, float tailSeconds)
{
    Result res;
    constexpr int block = 512;
    // Heap-allocated: the processor is ~280 KB, too large for a worker thread stack on Windows (1 MB default).
    auto pOwner = std::make_unique<OmniVoiceProcessor> (OmniVoiceProcessor::Role::OfflineRender);
    auto& p = *pOwner;
    p.setPlayConfigDetails (2, 2, sr, block);
    for (const auto& [id, v] : params)
        if (auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id)))
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    p.setSignatureOrder (order);
    TempoOnlyPlayHead ph;
    ph.bpm = bpm;
    p.setPlayHead (&ph);
    p.prepareToPlay (sr, block);

    const int len = src.getNumSamples(), total = len + (int) (tailSeconds * sr);
    res.audio = std::make_shared<juce::AudioBuffer<float>> (2, total);
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    double grSum = 0;
    int grCount = 0;
    float peakAll = 0.0f;
    for (int pos = 0; pos < total; pos += block)
    {
        if (cancelled && (pos & 0xffff) < block && cancelled()) { res.audio.reset(); return res; }
        const int n = juce::jmin (block, total - pos);
        buf.clear();
        for (int c = 0; c < 2; ++c)
            if (pos < len) buf.copyFrom (c, 0, src, juce::jmin (c, src.getNumChannels() - 1), pos, juce::jmin (n, len - pos));
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
        p.processBlock (view, midi);
        for (int c = 0; c < 2; ++c) res.audio->copyFrom (c, pos, view, c, 0, n);
        peakAll = juce::jmax (peakAll, p.getPreCeilingPeak());
        const float gr = p.getSignatureChain().compGainReduction.load();
        if (pos < len && gr > 0.01f) { grSum += gr; ++grCount; }
    }
    p.setPlayHead (nullptr);
    res.avgCompGrDb = grCount > 0 ? (float) (grSum / grCount) : 0.0f;
    // estimated output peak before the master limiter's 0 dBFS clipper (transients pass its 2 ms attack + make-up)
    res.preCeilingPeakDb = 20.0f * std::log10 (peakAll + 1e-9f) + OmniVoiceProcessor::kMasterLimiterMakeupDb;
    return res;
}

//==============================================================================
std::vector<Iteration::Issue> Refiner::evaluate (const VocalAnalysis& in, const Iteration& it, const ProductionTarget& t,
                                                 float loudnessTarget, Params& next, const std::set<juce::String>& allowedGroups)
{
    const Params original = next;
    std::vector<Iteration::Issue> issues;
    const auto& out = it.analysis;
    const auto target = ChainGenerator::bandTargets (t);
    auto get = [&] (const char* id, float d) { auto f = next.find (id); return f != next.end() ? f->second : d; };
    auto put = [&] (const char* id, float v) { next[id] = juce::jlimit (0.0f, 1.0f, v); };
    auto add = [&] (const juce::String& n, const juce::String& d, const juce::String& f) { issues.push_back ({ n, d, f }); };

    // ---- over-compression ----
    if (it.compGrDb > 12.0f || (out.crestDb < 7.0f && get ("sig_compOn", 0) > 0.5f))
    {
        put ("sig_compThresh", get ("sig_compThresh", 0.6f) + 3.0f / 48.0f);
        put ("sig_compRatio", get ("sig_compRatio", 0.3f) - 0.06f);
        add ("Excessive compression", juce::String::formatted ("average gain reduction %.1f dB, crest factor %.1f dB", it.compGrDb, out.crestDb),
             "threshold +3 dB, lower ratio");
    }
    // ---- harshness (presence band above target) ----
    if (out.bandDb[4] - target[4] > 3.0f)
    {
        const float ex = out.bandDb[4] - target[4];
        put ("sig_eqPres", get ("sig_eqPres", 0.5f) - ex * 0.7f / 24.0f);
        add ("Harshness", juce::String::formatted ("2-5 kHz sits %.1f dB above the target balance", ex), juce::String::formatted ("presence %.1f dB", -ex * 0.7f));
    }
    // ---- sibilance ----
    if (const float limit = juce::jmax (in.sibilanceLevelDb + 1.0f, -6.0f); out.sibilanceLevelDb > limit)
    {
        // the Vocal Prep de-esser sits before the Signature EQ, so boosted air must also come down
        const float cut = juce::jlimit (1.5f, 6.0f, (out.sibilanceLevelDb - limit) * 0.8f);
        put ("prep_deEss", get ("prep_deEss", 0.4f) + 0.15f);
        put ("sig_eqAir", get ("sig_eqAir", 0.5f) - cut / 24.0f);
        add ("Excessive sibilance", juce::String::formatted ("sibilants %.1f dB (input %.1f dB, limit %.1f dB)", out.sibilanceLevelDb, in.sibilanceLevelDb, limit),
             juce::String::formatted ("de-esser +15 %%, air -%.1f dB", cut));
    }
    // ---- mud ----
    if (out.bandDb[2] - target[2] > 2.5f)
    {
        const float ex = out.bandDb[2] - target[2];
        put ("sig_eqMud", get ("sig_eqMud", 0.5f) - ex * 0.7f / 24.0f);
        add ("Muddy low mids", juce::String::formatted ("200-500 Hz %.1f dB above target", ex), juce::String::formatted ("low-mid cut %.1f dB more", ex * 0.7f));
    }
    // ---- unresolved resonance ----
    if (get ("sig_eqRes", 0) > 0.0f)
    {
        const float notchHz = Map::resHz (get ("sig_eqResFreq", 0.5f));
        for (const auto& r : out.resonances)
            if (std::abs (r.hz / notchHz - 1.0f) < 0.06f && r.prominenceDb > 5.0f)
            {
                put ("sig_eqRes", get ("sig_eqRes", 0) + 3.0f / 15.0f);
                add ("Unwanted resonance", juce::String::formatted ("%.0f Hz still %.1f dB prominent", r.hz, r.prominenceDb), "notch 3 dB deeper");
                break;
            }
    }
    // ---- excessive reverb ----
    if (out.tailValid && get ("sig_verbOn", 0) > 0.5f)
    {
        const float allowed = -30.0f + 22.0f * t.get ("space.reverb", 0.3f) + 4.0f;
        if (out.reverbTailDb > allowed)
        {
            // proportional: bring the tail level down by the measured excess (echo tails count too)
            const float factor = juce::jlimit (0.4f, 0.85f, std::pow (10.0f, (allowed - out.reverbTailDb) / 20.0f));
            put ("sig_verbReturn", get ("sig_verbReturn", 0.8f) * factor);
            if (get ("sig_dlyOn", 0) > 0.5f) put ("sig_dlyReturn", get ("sig_dlyReturn", 0.8f) * juce::jmin (0.9f, factor + 0.1f));
            add ("Excessive reverb", juce::String::formatted ("phrase tails %.1f dB (allowed %.1f dB for this style)", out.reverbTailDb, allowed),
                 juce::String::formatted ("reverb return x%.2f", factor));
        }
    }
    // ---- stereo / mono compatibility ----
    if (it.monoLossLu > 3.0f || out.correlation < 0.2f)
    {
        put ("sig_width", get ("sig_width", 0.5f) - 0.15f);
        if (out.correlation < 0.0f) put ("sig_dlyPingPong", 0.0f);
        add ("Stereo compatibility", juce::String::formatted ("mono fold-down loses %.1f LU, correlation %.2f", it.monoLossLu, out.correlation),
             out.correlation < 0.0f ? "width -15 %, ping-pong off" : "width -15 %");
    }
    // ---- excessive pitch correction for a natural target ----
    if (in.pitchValid && out.pitchValid && t.get ("tuning.amount", 0.5f) < 0.45f && in.meanAbsCents > 10.0f && out.meanAbsCents < 3.0f
        && get ("sig_hupOn", 0) < 0.5f && get ("sig_hdnOn", 0) < 0.5f)
    {
        put ("tune_speed", get ("tune_speed", 0.3f) + 0.12f);
        put ("tune_flex", get ("tune_flex", 0.3f) + 0.15f);
        add ("Excessive pitch correction", juce::String::formatted ("output deviation %.1f cents vs %.1f input, style asks for natural tuning", out.meanAbsCents, in.meanAbsCents),
             "slower retune, more Flex-Tune");
    }
    // ---- clipping / peak ceiling, then loudness (never by adding limiting) ----
    float outDb = Map::outDb (get ("sig_out", 0.5f));
    const float truePeak = juce::jmax (out.samplePeakDb, it.preCeilingPeakDb); // the 0 dBFS clipper hides overs: use the estimate
    if (out.clippedRuns > 0 || truePeak > -1.0f)
    {
        const float cut = truePeak + 1.5f;
        outDb -= juce::jmax (1.0f, cut);
        add ("Clipping", juce::String::formatted ("peak %+.1f dBFS before the ceiling, %d clipped run(s)", truePeak, out.clippedRuns), juce::String::formatted ("output %.1f dB", -juce::jmax (1.0f, cut)));
    }
    else if (std::abs (out.integratedLufs - loudnessTarget) > 1.0f)
    {
        float delta = juce::jlimit (-6.0f, 6.0f, loudnessTarget - out.integratedLufs);
        if (delta > 0) delta = juce::jmin (delta, -1.5f - truePeak); // never raise into the -1 dBFS ceiling (0.5 dB margin)
        if (std::abs (delta) > 0.5f)
        {
            outDb += delta;
            add ("Loudness", juce::String::formatted ("%.1f LUFS vs target %.1f LUFS", out.integratedLufs, loudnessTarget),
                 juce::String::formatted ("output %+.1f dB (peak-limited to -1 dBFS, no extra limiting)", delta));
        }
    }
    // Signature output covers +-12 dB; anything beyond moves the input gain (gain staging), never a limiter
    if (outDb < -12.0f || outDb > 12.0f)
    {
        const float rest = outDb < -12.0f ? outDb + 12.0f : outDb - 12.0f;
        const float inDb = -24.0f + 36.0f * get ("input", 0.667f);
        next["input"] = juce::jlimit (0.0f, 1.0f, (juce::jlimit (-24.0f, 12.0f, inDb + rest) + 24.0f) / 36.0f);
        outDb = juce::jlimit (-12.0f, 12.0f, outDb);
    }
    next["sig_out"] = juce::jlimit (0.0f, 1.0f, outDb / 24.0f + 0.5f);

    if (! allowedGroups.empty())
    {
        // revert fixes outside the edit's scope and say so
        bool reverted = false;
        for (auto& [id, v] : next)
        {
            bool ok = false;
            for (const auto& g : ChainGenerator::groupsOfParam (id)) ok = ok || allowedGroups.count (g) > 0;
            if (! ok && original.count (id) && std::abs (original.at (id) - v) > 1.0e-6f) { v = original.at (id); reverted = true; }
        }
        if (reverted)
            for (auto& i : issues)
                if (i.name != "Loudness" && i.name != "Clipping") i.fix = "reported only (outside this follow-up's scope)";
    }
    return issues;
}

//==============================================================================
juce::File PresetManager::folder()
{
   #if JUCE_MAC
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
   #else
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    return base.getChildFile ("Pulse Lab").getChildFile ("OmniVoice Lab").getChildFile ("Signature Presets");
}

juce::File PresetManager::fileFor (const juce::String& id) const { return folder().getChildFile (id + ".ovlpreset"); }

std::vector<PresetManager::Info> PresetManager::list() const
{
    std::vector<Info> out;
    for (const auto& f : folder().findChildFiles (juce::File::findFiles, false, "*.ovlpreset"))
    {
        const auto v = juce::JSON::parse (f);
        if (v["format"].toString() != "omnivoice-signature-preset") continue;
        out.push_back ({ f.getFileNameWithoutExtension(), v["name"].toString(), (bool) v["favorite"], f.getLastModificationTime(), f });
    }
    std::sort (out.begin(), out.end(), [] (const Info& a, const Info& b) {
        if (a.favorite != b.favorite) return a.favorite;
        return a.name.compareIgnoreCase (b.name) < 0;
    });
    return out;
}

juce::Result PresetManager::save (const juce::String& name, const Snapshot& s, const juce::var& aiMeta, const juce::StringArray& userModified, juce::String& idOut)
{
    folder().createDirectory();
    idOut = juce::Uuid().toDashedString().substring (0, 8) + "-" + juce::File::createLegalFileName (name).replaceCharacter (' ', '-').toLowerCase();
    auto* o = new juce::DynamicObject();
    o->setProperty ("format", "omnivoice-signature-preset");
    o->setProperty ("version", 1);
    o->setProperty ("name", name);
    o->setProperty ("favorite", false);
    o->setProperty ("created", juce::Time::getCurrentTime().toISO8601 (true));
    o->setProperty ("rack", s.toVar (true));                  // every module's parameters + insert order
    juce::Array<juce::var> layers;
    for (int l = 0; l < kNumLayers; ++l)
    {
        auto* lo = new juce::DynamicObject();
        lo->setProperty ("layer", layerName (l));
        for (const auto* suffix : { "On", "Gain", "Pan", "Mute", "Solo", "Tone", "Verb", "Dly" })
        {
            const auto id = juce::String ("sig_") + layerKey (l) + suffix;
            if (auto it = s.params.find (id); it != s.params.end()) lo->setProperty (suffix, it->second);
        }
        layers.add (juce::var (lo));
    }
    o->setProperty ("layers", layers);                         // readable vocal-layer summary
    o->setProperty ("ai", aiMeta);                             // prompt, references, target, rationale
    o->setProperty ("userModified", userModified);             // parameters changed by hand after the AI chain
    if (! fileFor (idOut).replaceWithText (juce::JSON::toString (juce::var (o))))
        return juce::Result::fail ("Could not write " + fileFor (idOut).getFullPathName());
    return juce::Result::ok();
}

juce::Result PresetManager::load (const juce::String& id, Snapshot& out, juce::var* aiMeta) const
{
    const auto f = fileFor (id);
    const auto v = juce::JSON::parse (f);
    if (v["format"].toString() != "omnivoice-signature-preset") return juce::Result::fail ("Not an OmniVoice Signature preset: " + f.getFileName());
    out = Snapshot::fromVar (v["rack"]);
    out.label = "Preset: " + v["name"].toString();
    out.time = juce::Time::getCurrentTime();
    if (aiMeta) *aiMeta = v["ai"];
    return juce::Result::ok();
}

static juce::Result editPreset (const juce::File& f, const std::function<void (juce::DynamicObject&)>& edit)
{
    auto v = juce::JSON::parse (f);
    auto* o = v.getDynamicObject();
    if (o == nullptr) return juce::Result::fail ("Preset not found");
    edit (*o);
    return f.replaceWithText (juce::JSON::toString (v)) ? juce::Result::ok() : juce::Result::fail ("Could not write preset");
}

juce::Result PresetManager::rename (const juce::String& id, const juce::String& name)
{
    return editPreset (fileFor (id), [&] (juce::DynamicObject& o) { o.setProperty ("name", name); });
}
juce::Result PresetManager::setFavorite (const juce::String& id, bool fav)
{
    return editPreset (fileFor (id), [&] (juce::DynamicObject& o) { o.setProperty ("favorite", fav); });
}
juce::Result PresetManager::duplicate (const juce::String& id, juce::String& newId)
{
    const auto v = juce::JSON::parse (fileFor (id));
    if (! v.isObject()) return juce::Result::fail ("Preset not found");
    Snapshot s = Snapshot::fromVar (v["rack"]);
    juce::StringArray mods;
    if (auto* a = v["userModified"].getArray()) for (auto& e : *a) mods.add (e.toString());
    return save (v["name"].toString() + " copy", s, v["ai"], mods, newId);
}
juce::Result PresetManager::remove (const juce::String& id)
{
    return fileFor (id).deleteFile() ? juce::Result::ok() : juce::Result::fail ("Could not delete preset");
}
juce::Result PresetManager::exportTo (const juce::String& id, const juce::File& dest) const
{
    return fileFor (id).copyFileTo (dest) ? juce::Result::ok() : juce::Result::fail ("Could not export to " + dest.getFullPathName());
}
juce::Result PresetManager::importFrom (const juce::File& src, juce::String& newId)
{
    const auto v = juce::JSON::parse (src);
    if (v["format"].toString() != "omnivoice-signature-preset") return juce::Result::fail ("Not an OmniVoice Signature preset: " + src.getFileName());
    Snapshot s = Snapshot::fromVar (v["rack"]);
    juce::StringArray mods;
    if (auto* a = v["userModified"].getArray()) for (auto& e : *a) mods.add (e.toString());
    return save (v["name"].toString(), s, v["ai"], mods, newId);
}

//==============================================================================
struct SignatureSession::JobResult
{
    juce::Result result = juce::Result::ok();
    bool followUp = false;
    juce::String prompt;
    std::unique_ptr<VocalAnalysis> sourceAnalysis, referenceAnalysis;
    Interpretation interpretation;
    ProductionTarget target;
    ChainSpec spec;
    std::vector<Iteration> iterations;
    juce::StringArray referenceNotes;
};

class SignatureSession::Job : public juce::Thread
{
public:
    Job (SignatureSession& s) : juce::Thread ("OmniVoice Signature Engine"), session (s) {}
    ~Job() override { stopThread (20000); }

    // inputs (copied on the message thread before start)
    std::shared_ptr<const juce::AudioBuffer<float>> source, reference;
    double sourceRate = 48000.0, referenceRate = 48000.0, bpm = 120.0;
    juce::String prompt;
    bool followUp = false, hasTarget = false;
    ProductionTarget currentTarget;
    Params baseParams;          // live (or pending proposal) parameters the chain starts from
    juce::String baseOrder;
    std::unique_ptr<VocalAnalysis> cachedSource, cachedReference;
    std::atomic<float>* progress = nullptr;
    juce::CriticalSection stageLock;
    juce::String stage;

    void setStage (const juce::String& s, float p)
    {
        { const juce::ScopedLock sl (stageLock); stage = s; }
        progress->store (p);
    }

    void run() override
    {
        auto res = std::make_unique<JobResult>();
        res->followUp = followUp;
        res->prompt = prompt;
        try { work (*res); }
        catch (const std::exception& e) { res->result = juce::Result::fail (e.what()); }
        if (threadShouldExit() && res->result.wasOk()) res->result = juce::Result::fail ("Cancelled");
        juce::WeakReference<SignatureSession> weak (&session);
        auto* raw = res.release();
        juce::MessageManager::callAsync ([weak, raw] {
            std::unique_ptr<JobResult> owned (raw);
            if (auto* s = weak.get()) s->finishJob (std::move (owned));
        });
    }

private:
    std::set<juce::String> allowedGroups;

    void work (JobResult& r)
    {
        const auto& lib = session.library;
        // 1. analyse (measured, cached across follow-ups)
        setStage ("Analysing your recording", 0.05f);
        r.sourceAnalysis = cachedSource ? std::move (cachedSource) : std::make_unique<VocalAnalysis> (VocalAnalyzer::analyse (*source, sourceRate));
        if (threadShouldExit()) return;
        if (reference)
        {
            setStage ("Analysing the reference", 0.15f);
            r.referenceAnalysis = cachedReference ? std::move (cachedReference) : std::make_unique<VocalAnalysis> (VocalAnalyzer::analyse (*reference, referenceRate));
        }
        // 2. interpret + build / update the production target
        setStage ("Interpreting the request", 0.22f);
        Interpreter interp (lib);
        r.interpretation = interp.interpret (prompt);
        const bool newDirection = ! followUp || ! hasTarget || ! r.interpretation.references.empty();
        std::set<juce::String> changedDims;
        allowedGroups.clear();
        ChainGenerator::Context ctx;
        ctx.bpm = bpm;
        if (newDirection)
        {
            r.target = interp.buildTarget (r.interpretation);
            if (r.referenceAnalysis) ChainGenerator::matchReference (r.target, *r.sourceAnalysis, *r.referenceAnalysis, r.referenceNotes);
            interp.applyDescriptors (r.target, r.interpretation);
            r.spec = ChainGenerator::generate (r.target, *r.sourceAnalysis, r.referenceAnalysis.get(), ctx);
            Params full = baseParams;
            for (auto& [k, v] : r.spec.params) full[k] = v;
            r.spec.params = full;
        }
        else
        {
            r.target = currentTarget;
            changedDims = interp.applyDescriptors (r.target, r.interpretation);
            if (changedDims.empty())
            {
                r.result = juce::Result::fail ("I couldn't map that request to a change. Try words like darker, brighter, wider, drier, "
                                               "more/less reverb, more/less tuning, more compression, harmonies, louder.");
                return;
            }
            r.spec = ChainGenerator::modify (r.target, changedDims, *r.sourceAnalysis, r.referenceAnalysis.get(), ctx, baseParams, baseOrder);
            allowedGroups = ChainGenerator::groupsFor (changedDims);
            allowedGroups.insert ("output");
        }

        // 3. render -> evaluate -> refine
        Params params = r.spec.params;
        for (int i = 0; i < kMaxIterations && ! threadShouldExit(); ++i)
        {
            setStage ("Rendering iteration " + juce::String (i + 1), 0.3f + 0.65f * (float) i / kMaxIterations);
            auto rr = OfflineRenderer::render (*source, sourceRate, params, r.spec.order, bpm, [this] { return threadShouldExit(); });
            if (! rr.audio) return;
            Iteration it;
            it.params = params;
            it.order = r.spec.order;
            it.audio = rr.audio;
            it.compGrDb = rr.avgCompGrDb;
            it.preCeilingPeakDb = rr.preCeilingPeakDb;
            setStage ("Evaluating iteration " + juce::String (i + 1), 0.3f + 0.65f * ((float) i + 0.6f) / kMaxIterations);
            it.analysis = VocalAnalyzer::analyse (*rr.audio, sourceRate);
            {
                juce::AudioBuffer<float> mono (2, rr.audio->getNumSamples());
                for (int c = 0; c < 2; ++c)
                {
                    mono.copyFrom (c, 0, rr.audio->getReadPointer (0), mono.getNumSamples(), 0.5f);
                    mono.addFrom (c, 0, rr.audio->getReadPointer (1), mono.getNumSamples(), 0.5f);
                }
                it.monoLossLu = it.analysis.integratedLufs - VocalAnalyzer::integratedLoudness (mono, sourceRate);
            }
            Params next = params;
            it.issues = Refiner::evaluate (*r.sourceAnalysis, it, r.target, r.spec.loudnessTarget, next, allowedGroups);
            const bool done = it.issues.empty() || std::all_of (it.issues.begin(), it.issues.end(),
                                                                 [] (const Iteration::Issue& is) { return is.fix.startsWith ("reported only"); });
            r.iterations.push_back (std::move (it));
            if (done) break;
            params = next;
        }
        r.spec.params = r.iterations.empty() ? params : r.iterations.back().params;
        setStage ("Done", 1.0f);
    }

    SignatureSession& session;
};

//==============================================================================
SignatureSession::SignatureSession (OmniVoiceProcessor& p) : proc (p)
{
    library.loadBuiltIn (juce::String::fromUTF8 (SharedData::signature_profiles_json, SharedData::signature_profiles_jsonSize));
    library.loadUserFolder (ProfileLibrary::userProfilesFolder());
}

SignatureSession::~SignatureSession()
{
    if (job) job->signalThreadShouldExit();
    job.reset();
    releaseAudition();
}

void SignatureSession::say (const juce::String& role, const juce::String& text)
{
    conversation.push_back ({ role, text });
    if (conversation.size() > 60) conversation.erase (conversation.begin());
}

void SignatureSession::releaseAudition()
{
    proc.setSignatureAudition (nullptr);
    auditionWhich = "off";
}

void SignatureSession::setSource (juce::AudioBuffer<float> audio, double rate, const juce::String& name)
{
    releaseAudition();
    auto st = asStereo (audio);
    source = st;
    originalAudition = st;
    sourceRate = rate;
    sourceName = name;
    sourceAnalysis = std::make_unique<VocalAnalysis> (VocalAnalyzer::analyse (*st, rate));
    if (audio.getNumChannels() == 1) sourceAnalysis->channels = 1;
    iterations.clear();
    pending = false;
    say ("engine", juce::String::formatted ("Analysed \"%s\": %.1f s, %.1f LUFS, peak %.1f dBFS, quality %d/100.", name.toRawUTF8(),
                                            sourceAnalysis->durationSec, sourceAnalysis->integratedLufs, sourceAnalysis->samplePeakDb, sourceAnalysis->qualityScore));
    changed();
}

juce::Result SignatureSession::loadSourceFile (const juce::File& f)
{
    juce::AudioBuffer<float> b;
    double rate = 48000.0;
    const auto r = readAudioFile (f, b, rate, 300.0);
    if (r.failed()) return r;
    if (std::abs (rate - proc.getSampleRate()) > 1.0 && proc.getSampleRate() > 0)
    {
        // render and audition at the session rate
        const double ratio = rate / proc.getSampleRate();
        juce::AudioBuffer<float> rs (b.getNumChannels(), (int) (b.getNumSamples() / ratio));
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            juce::WindowedSincInterpolator in;
            in.process (ratio, b.getReadPointer (c), rs.getWritePointer (c), rs.getNumSamples(), b.getNumSamples(), 0);
        }
        b = std::move (rs);
        rate = proc.getSampleRate();
    }
    setSource (std::move (b), rate, f.getFileName());
    return juce::Result::ok();
}

void SignatureSession::setReference (juce::AudioBuffer<float> audio, double rate, const juce::String& name)
{
    releaseAudition();
    reference = asStereo (audio);
    referenceAudition = std::const_pointer_cast<juce::AudioBuffer<float>> (std::static_pointer_cast<const juce::AudioBuffer<float>> (reference));
    referenceRate = rate;
    referenceName = name;
    referenceAnalysis = std::make_unique<VocalAnalysis> (VocalAnalyzer::analyse (audio, rate));
    say ("engine", "Reference \"" + name + "\" analysed" + (referenceAnalysis->looksLikeFullMix ? " (looks like a full mix)." : " (isolated vocal)."));
    changed();
}

juce::Result SignatureSession::loadReferenceFile (const juce::File& f)
{
    juce::AudioBuffer<float> b;
    double rate = 48000.0;
    const auto r = readAudioFile (f, b, rate, 600.0);
    if (r.failed()) return r;
    setReference (std::move (b), rate, f.getFileName());
    return juce::Result::ok();
}

void SignatureSession::clearReference()
{
    releaseAudition();
    reference.reset();
    referenceAudition.reset();
    referenceAnalysis.reset();
    referenceName = {};
    changed();
}

Params SignatureSession::captureLive() const
{
    Params p;
    for (const auto& d : omni::paramDefs())
        p[d.id] = proc.apvts.getRawParameterValue (d.id)->load();
    return p;
}

void SignatureSession::applyParams (const Params& p, const juce::String& order)
{
    for (const auto& [id, v] : p)
        if (auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id)))
        {
            const float n = prm->convertTo0to1 (v);
            if (std::abs (prm->getValue() - n) < 1.0e-6f) continue;
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (n);
            prm->endChangeGesture();
        }
    if (order.isNotEmpty()) proc.setSignatureOrder (order);
}

void SignatureSession::request (const juce::String& prompt, bool followUp)
{
    if (source == nullptr)
    {
        error = "Capture or load a vocal first - the engine needs your actual recording to analyse.";
        say ("engine", error);
        changed();
        return;
    }
    if (job) { job->signalThreadShouldExit(); job.reset(); }
    releaseAudition();
    error = {};
    say ("user", prompt);
    job = std::make_unique<Job> (*this);
    job->source = source;
    job->reference = reference;
    job->sourceRate = sourceRate;
    job->referenceRate = referenceRate;
    job->bpm = proc.getHostTempo();
    job->prompt = prompt;
    job->followUp = followUp;
    job->hasTarget = hasTarget;
    job->currentTarget = target;
    // follow-ups start from the pending proposal (if any), otherwise from the live rack
    job->baseParams = (followUp && pending) ? proposal.params : captureLive();
    job->baseOrder = (followUp && pending) ? proposal.order : proc.getSignatureOrder();
    if (sourceAnalysis) job->cachedSource = std::make_unique<VocalAnalysis> (*sourceAnalysis);
    if (referenceAnalysis) job->cachedReference = std::make_unique<VocalAnalysis> (*referenceAnalysis);
    job->progress = &progress;
    progress.store (0.0f);
    busy = true;
    status = "working";
    job->startThread (juce::Thread::Priority::low); // never competes with the audio thread
    changed();
}

void SignatureSession::cancel()
{
    if (job) job->signalThreadShouldExit();
}

bool SignatureSession::waitForJob (int timeoutMs)
{
   #if JUCE_MODAL_LOOPS_PERMITTED
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (busy && juce::Time::getMillisecondCounter() < end)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    return ! busy;
   #else
    juce::ignoreUnused (timeoutMs);
    return ! busy;
   #endif
}

void SignatureSession::finishJob (std::unique_ptr<JobResult> r)
{
    busy = false;
    if (job) { job->stopThread (1000); job.reset(); }
    if (r->result.failed())
    {
        status = "idle";
        error = r->result.getErrorMessage();
        say ("engine", error);
        changed();
        return;
    }
    if (r->sourceAnalysis) sourceAnalysis = std::move (r->sourceAnalysis);
    if (r->referenceAnalysis) referenceAnalysis = std::move (r->referenceAnalysis);
    interpretation = r->interpretation;
    target = r->target;
    hasTarget = true;
    proposal = r->spec;
    iterations = std::move (r->iterations);
    referenceNotes = r->referenceNotes;
    pending = true;
    needsConfirm = false;
    status = "ready";

    // ---- the engine's reply ----
    juce::StringArray lines;
    if (! interpretation.references.empty())
    {
        juce::StringArray names;
        for (const auto& ref : interpretation.references) names.add (ref.name);
        lines.add ("Production direction: " + names.joinIntoString (" + ") + ".");
        if (! target.characteristics.isEmpty()) lines.add ("Characteristics: " + target.characteristics.joinIntoString ("; ") + ".");
    }
    if (! interpretation.descriptors.empty())
    {
        juce::StringArray ds;
        for (const auto& d : interpretation.descriptors)
            ds.add (d.matched + (d.scope.isNotEmpty() ? " (" + d.scope + ")" : "") + (std::abs (d.intensity - 1.0f) > 0.01f ? juce::String::formatted (" x%.1f", d.intensity) : ""));
        lines.add ("Adjustments: " + ds.joinIntoString (", ") + ".");
    }
    if (! interpretation.unknownReferences.isEmpty())
        lines.add ("Not in the profile library: \"" + interpretation.unknownReferences.joinIntoString ("\", \"")
                   + "\". I did not guess a sound for it - describe it (e.g. dark, wide, heavily tuned) or add a profile.");
    if (interpretation.cloneRequest)
        lines.add ("Note: references are translated into production techniques. Your own voice and identity are preserved - no voice cloning.");
    if (interpretation.empty() && ! r->followUp && reference == nullptr)
        lines.add ("No style terms recognised - built a balanced chain from the analysis of your recording.");
    lines.addArray (referenceNotes);
    if (! iterations.empty())
    {
        int fixes = 0;
        for (const auto& it : iterations) fixes += (int) it.issues.size();
        const auto& last = iterations.back();
        lines.add (juce::String::formatted ("Rendered %d iteration(s), fixed %d issue(s). Final: %.1f LUFS, peak %.1f dBFS, crest %.1f dB.",
                                            (int) iterations.size(), fixes, last.analysis.integratedLufs, last.analysis.samplePeakDb, last.analysis.crestDb));
    }
    lines.add ("Audition the iterations, then Apply to load the chain into the rack (or keep refining).");
    say ("engine", lines.joinIntoString ("\n"));
    changed();
}

SignatureSession::ApplyResult SignatureSession::apply (bool force)
{
    if (! pending) return ApplyResult::NothingToApply;
    const auto live = captureLive();
    const auto liveOrder = proc.getSignatureOrder();
    bool custom;
    if (lastApplied) custom = ! sameParams (live, lastApplied->params) || liveOrder != lastApplied->order;
    else
    {
        custom = false;
        for (const auto& d : omni::paramDefs())
            if (std::abs (live.at (d.id) - d.defaultValue) > 1.0e-4f) { custom = true; break; }
    }
    if (custom && ! force)
    {
        needsConfirm = true;
        changed();
        return ApplyResult::NeedsConfirmation;
    }
    releaseAudition();
    Snapshot before { "Before: " + interpretation.text, juce::Time::getCurrentTime(), live, liveOrder };
    pushHistory (before);
    applyParams (proposal.params, proposal.order);
    Snapshot after { "AI: " + interpretation.text, juce::Time::getCurrentTime(), captureLive(), proc.getSignatureOrder() };
    pushHistory (after);
    beforeLastApply = std::make_unique<Snapshot> (before);
    lastApplied = std::make_unique<Snapshot> (after);
    abShowingBefore = false;
    pending = false;
    needsConfirm = false;
    say ("engine", "Applied to the rack. Every module stays editable; Undo restores the previous chain.");
    changed();
    return ApplyResult::Applied;
}

void SignatureSession::discard()
{
    releaseAudition();
    pending = false;
    needsConfirm = false;
    say ("engine", "Proposal discarded; the rack was not changed.");
    changed();
}

void SignatureSession::pushHistory (const Snapshot& s)
{
    if (historyIndex >= 0 && historyIndex < (int) history.size()
        && sameParams (history[(size_t) historyIndex].params, s.params) && history[(size_t) historyIndex].order == s.order)
        return;
    history.erase (history.begin() + (historyIndex + 1), history.end());
    history.push_back (s);
    if (history.size() > 40) history.erase (history.begin());
    historyIndex = (int) history.size() - 1;
}

bool SignatureSession::undo()
{
    if (historyIndex <= 0) return false;
    --historyIndex;
    applyParams (history[(size_t) historyIndex].params, history[(size_t) historyIndex].order);
    say ("engine", "Undo -> " + history[(size_t) historyIndex].label);
    changed();
    return true;
}

bool SignatureSession::redo()
{
    if (historyIndex + 1 >= (int) history.size()) return false;
    ++historyIndex;
    applyParams (history[(size_t) historyIndex].params, history[(size_t) historyIndex].order);
    say ("engine", "Redo -> " + history[(size_t) historyIndex].label);
    changed();
    return true;
}

bool SignatureSession::restore (int idx)
{
    if (idx < 0 || idx >= (int) history.size()) return false;
    historyIndex = idx;
    applyParams (history[(size_t) idx].params, history[(size_t) idx].order);
    say ("engine", "Restored " + history[(size_t) idx].label + " (" + timeLabel (history[(size_t) idx].time) + ")");
    changed();
    return true;
}

bool SignatureSession::toggleAB()
{
    if (! lastApplied || ! beforeLastApply) return false;
    abShowingBefore = ! abShowingBefore;
    const auto& s = abShowingBefore ? *beforeLastApply : *lastApplied;
    applyParams (s.params, s.order);
    changed();
    return true;
}

void SignatureSession::setOrder (const juce::String& order)
{
    proc.setSignatureOrder (order);
    changed();
}

void SignatureSession::audition (const juce::String& which)
{
    const juce::AudioBuffer<float>* buf = nullptr;
    if (which == "original" && originalAudition) buf = originalAudition.get();
    else if (which == "reference" && referenceAudition) buf = referenceAudition.get();
    else if (which.startsWith ("iter:"))
    {
        const int i = which.fromFirstOccurrenceOf (":", false, false).getIntValue();
        if (i >= 0 && i < (int) iterations.size()) buf = iterations[(size_t) i].audio.get();
    }
    proc.setSignatureAudition (buf);
    auditionWhich = buf ? which : "off";
    changed();
}

juce::StringArray SignatureSession::userModifications() const
{
    juce::StringArray mods;
    if (! lastApplied) return mods;
    const auto live = captureLive();
    for (const auto& [k, v] : live)
        if (auto it = lastApplied->params.find (k); it != lastApplied->params.end() && std::abs (it->second - v) > 1.0e-4f) mods.add (k);
    return mods;
}

juce::Result SignatureSession::savePreset (const juce::String& name)
{
    Snapshot s { name, juce::Time::getCurrentTime(), captureLive(), proc.getSignatureOrder() };
    auto* ai = new juce::DynamicObject();
    ai->setProperty ("prompt", interpretation.text);
    ai->setProperty ("interpretation", interpretation.toVar());
    ai->setProperty ("target", hasTarget ? target.toVar() : juce::var());
    ai->setProperty ("rationale", proposal.rationale);
    juce::String id;
    const auto r = presets.save (name, s, juce::var (ai), userModifications(), id);
    say ("engine", r.wasOk() ? "Saved preset \"" + name + "\"." : r.getErrorMessage());
    changed();
    return r;
}

juce::Result SignatureSession::loadPreset (const juce::String& id)
{
    Snapshot s;
    juce::var ai;
    const auto r = presets.load (id, s, &ai);
    if (r.failed()) { say ("engine", r.getErrorMessage()); changed(); return r; }
    pushHistory ({ "Before preset", juce::Time::getCurrentTime(), captureLive(), proc.getSignatureOrder() });
    applyParams (s.params, s.order);
    pushHistory ({ s.label, juce::Time::getCurrentTime(), captureLive(), proc.getSignatureOrder() });
    if (ai.isObject() && ai["target"].isObject()) { target = ProductionTarget::fromVar (ai["target"]); hasTarget = true; }
    lastApplied = std::make_unique<Snapshot> (history.back());
    say ("engine", "Loaded " + s.label + ".");
    changed();
    return r;
}

//==============================================================================
juce::var SignatureSession::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("status", status);
    {
        juce::String st;
        if (job) { const juce::ScopedLock sl (job->stageLock); st = job->stage; }
        o->setProperty ("stage", st);
    }
    o->setProperty ("progress", progress.load());
    o->setProperty ("error", error);
    if (source)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty ("name", sourceName);
        s->setProperty ("seconds", source->getNumSamples() / sourceRate);
        if (sourceAnalysis) s->setProperty ("analysis", sourceAnalysis->toVar());
        o->setProperty ("source", juce::var (s));
    }
    if (reference)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty ("name", referenceName);
        s->setProperty ("seconds", reference->getNumSamples() / referenceRate);
        if (referenceAnalysis) s->setProperty ("analysis", referenceAnalysis->toVar());
        o->setProperty ("reference", juce::var (s));
    }
    o->setProperty ("interpretation", interpretation.toVar());
    if (hasTarget) o->setProperty ("target", target.toVar());
    o->setProperty ("pending", pending);
    o->setProperty ("needsConfirm", needsConfirm);
    if (pending)
    {
        auto* p = new juce::DynamicObject();
        p->setProperty ("rationale", proposal.rationale);
        p->setProperty ("order", proposal.order);
        p->setProperty ("loudnessTarget", proposal.loudnessTarget);
        auto* params = new juce::DynamicObject();
        for (auto& [k, v] : proposal.params) if (k.startsWith ("sig_") || k.startsWith ("tune_") || k.startsWith ("prep_")) params->setProperty (k, v);
        p->setProperty ("params", juce::var (params));
        o->setProperty ("proposal", juce::var (p));
    }
    juce::Array<juce::var> its;
    for (size_t i = 0; i < iterations.size(); ++i) its.add (iterations[i].toVar ((int) i));
    o->setProperty ("iterations", its);
    juce::Array<juce::var> hist;
    for (const auto& h : history) hist.add (h.toVar (false));
    o->setProperty ("history", hist);
    o->setProperty ("historyIndex", historyIndex);
    o->setProperty ("canAB", lastApplied != nullptr && beforeLastApply != nullptr);
    o->setProperty ("abShowingBefore", abShowingBefore);
    o->setProperty ("audition", auditionWhich);
    o->setProperty ("order", proc.getSignatureOrder());
    o->setProperty ("userModified", userModifications());
    juce::Array<juce::var> conv;
    for (const auto& m : conversation)
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("role", m.role);
        x->setProperty ("text", m.text);
        conv.add (juce::var (x));
    }
    o->setProperty ("conversation", conv);
    juce::Array<juce::var> pl;
    for (const auto& p : presets.list())
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("id", p.id);
        x->setProperty ("name", p.name);
        x->setProperty ("favorite", p.favorite);
        x->setProperty ("modified", p.modified.toMilliseconds());
        pl.add (juce::var (x));
    }
    o->setProperty ("presets", pl);
    juce::Array<juce::var> profiles;
    for (const auto& p : library.profiles())
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("id", p.id);
        x->setProperty ("name", p.name);
        x->setProperty ("kind", p.kind);
        x->setProperty ("genre", p.genre);
        profiles.add (juce::var (x));
    }
    o->setProperty ("library", profiles);
    return juce::var (o);
}

juce::ValueTree SignatureSession::toValueTree() const
{
    juce::ValueTree t ("Signature");
    t.setProperty ("order", proc.getSignatureOrder(), nullptr);
    if (hasTarget) t.setProperty ("target", juce::JSON::toString (target.toVar(), true), nullptr);
    t.setProperty ("prompt", interpretation.text, nullptr);
    juce::Array<juce::var> hist;
    for (const auto& h : history) hist.add (h.toVar (true));
    t.setProperty ("history", juce::JSON::toString (juce::var (hist), true), nullptr);
    t.setProperty ("historyIndex", historyIndex, nullptr);
    if (lastApplied) t.setProperty ("lastApplied", juce::JSON::toString (lastApplied->toVar (true), true), nullptr);
    if (beforeLastApply) t.setProperty ("beforeLastApply", juce::JSON::toString (beforeLastApply->toVar (true), true), nullptr);
    juce::Array<juce::var> conv;
    for (const auto& m : conversation) { auto* x = new juce::DynamicObject(); x->setProperty ("role", m.role); x->setProperty ("text", m.text); conv.add (juce::var (x)); }
    t.setProperty ("conversation", juce::JSON::toString (juce::var (conv), true), nullptr);
    return t;
}

void SignatureSession::fromValueTree (const juce::ValueTree& t)
{
    if (! t.hasType ("Signature")) return;
    if (t.hasProperty ("order")) proc.setSignatureOrder (t.getProperty ("order").toString());
    if (t.hasProperty ("target")) { target = ProductionTarget::fromVar (juce::JSON::parse (t.getProperty ("target").toString())); hasTarget = true; }
    interpretation = {};
    interpretation.text = t.getProperty ("prompt").toString();
    history.clear();
    const auto histVar = juce::JSON::parse (t.getProperty ("history").toString()); // keep the parsed value alive while iterating
    if (auto* a = histVar.getArray()) for (auto& h : *a) history.push_back (Snapshot::fromVar (h));
    historyIndex = juce::jlimit (-1, (int) history.size() - 1, (int) t.getProperty ("historyIndex", (int) history.size() - 1));
    if (t.hasProperty ("lastApplied")) lastApplied = std::make_unique<Snapshot> (Snapshot::fromVar (juce::JSON::parse (t.getProperty ("lastApplied").toString())));
    if (t.hasProperty ("beforeLastApply")) beforeLastApply = std::make_unique<Snapshot> (Snapshot::fromVar (juce::JSON::parse (t.getProperty ("beforeLastApply").toString())));
    conversation.clear();
    const auto convVar = juce::JSON::parse (t.getProperty ("conversation").toString());
    if (auto* a = convVar.getArray())
        for (auto& m : *a) conversation.push_back ({ m["role"].toString(), m["text"].toString() });
    changed();
}
} // namespace omni::sig
