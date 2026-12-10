#pragma once
#include "SignatureIntelligence.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <juce_data_structures/juce_data_structures.h>
#include <memory>

class OmniVoiceProcessor;

namespace omni::sig
{
using Params = std::map<juce::String, float>; // parameter id -> value in setParam units

/** Complete rack state for history, A/B and presets. */
struct Snapshot
{
    juce::String label;
    juce::Time time;
    Params params;
    juce::String order;
    juce::var toVar (bool withParams) const;
    static Snapshot fromVar (const juce::var& v);
};

/** One render of the refinement loop. */
struct Iteration
{
    struct Issue { juce::String name, detail, fix; };
    Params params;
    juce::String order;
    VocalAnalysis analysis;
    float compGrDb = 0, monoLossLu = 0, preCeilingPeakDb = -100; // true peak before the output safety ceiling
    std::vector<Issue> issues;
    std::shared_ptr<juce::AudioBuffer<float>> audio;
    juce::var toVar (int index) const;
};

/** Offline render of a recording through a private instance of the real plug-in processor. */
struct OfflineRenderer
{
    struct Result { std::shared_ptr<juce::AudioBuffer<float>> audio; float avgCompGrDb = 0, preCeilingPeakDb = -100; };
    static Result render (const juce::AudioBuffer<float>& source, double sampleRate, const Params& params, const juce::String& order,
                          double bpm, const std::function<bool()>& cancelled, float tailSeconds = 1.5f);
};

/** Evaluates a render and adjusts the parameters to fix what it finds (one refinement step). */
struct Refiner
{
    /** `allowedGroups` (empty = all) limits which parameter groups a fix may change: follow-up edits only
        touch what was asked for; problems elsewhere are reported but not changed. */
    static std::vector<Iteration::Issue> evaluate (const VocalAnalysis& in, const Iteration& it, const ProductionTarget& t,
                                                   float loudnessTarget, Params& next, const std::set<juce::String>& allowedGroups = {});
};

/** User presets on disk (JSON, one file each). Message thread only. */
class PresetManager
{
public:
    struct Info { juce::String id, name; bool favorite = false; juce::Time modified; juce::File file; };
    static juce::File folder();
    std::vector<Info> list() const;
    juce::Result save (const juce::String& name, const Snapshot& s, const juce::var& aiMeta, const juce::StringArray& userModified, juce::String& idOut);
    juce::Result load (const juce::String& id, Snapshot& out, juce::var* aiMeta = nullptr) const;
    juce::Result rename (const juce::String& id, const juce::String& name);
    juce::Result setFavorite (const juce::String& id, bool fav);
    juce::Result duplicate (const juce::String& id, juce::String& newId);
    juce::Result remove (const juce::String& id);
    juce::Result exportTo (const juce::String& id, const juce::File& dest) const;
    juce::Result importFrom (const juce::File& src, juce::String& newId);
    juce::File fileFor (const juce::String& id) const;
};

/** The Artist Signature Engine session: sources, analyses, AI jobs, proposals, transactional apply,
    history/undo, A/B, auditions and presets. Lives in the processor; message thread only. */
class SignatureSession : public juce::ChangeBroadcaster
{
public:
    explicit SignatureSession (OmniVoiceProcessor& p);
    ~SignatureSession() override;

    // ---- sources ----
    void setSource (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name);
    juce::Result loadSourceFile (const juce::File& f);
    juce::Result loadReferenceFile (const juce::File& f);
    void setReference (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name);
    void clearReference();
    bool hasSource() const noexcept { return source != nullptr; }

    // ---- AI ----
    /** Generate (followUp = false) or modify the current proposal/chain (followUp = true). */
    void request (const juce::String& prompt, bool followUp);
    void cancel();
    bool isBusy() const noexcept { return job != nullptr && busy; }
    /** Blocks the calling (message) thread until the running job finished and its result was applied
        (used by tests and the headless renderer). */
    bool waitForJob (int timeoutMs);

    // ---- transactions ----
    enum class ApplyResult { Applied, NeedsConfirmation, NothingToApply };
    ApplyResult apply (bool force);
    void discard();
    bool undo();
    bool redo();
    bool toggleAB();
    bool restore (int historyIndex);
    void setOrder (const juce::String& order);

    // ---- audition ----
    /** "off", "original", "reference", "iter:N" (N = 0-based iteration of the current proposal). */
    void audition (const juce::String& which);

    // ---- presets ----
    juce::Result savePreset (const juce::String& name);
    juce::Result loadPreset (const juce::String& id);
    PresetManager presets;

    // ---- state ----
    juce::var toVar() const;
    uint32_t getVersion() const noexcept { return version; }
    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree& t);

    Params captureLive() const;
    void applyParams (const Params& p, const juce::String& order);
    const std::vector<Iteration>& getIterations() const noexcept { return iterations; }
    const Interpretation& getInterpretation() const noexcept { return interpretation; }
    const ProductionTarget& getTarget() const noexcept { return target; }
    const VocalAnalysis* getSourceAnalysis() const noexcept { return sourceAnalysis.get(); }
    const ChainSpec& getProposal() const noexcept { return proposal; }
    bool hasPendingProposal() const noexcept { return pending; }
    const ProfileLibrary& getLibrary() const noexcept { return library; }
    juce::String getStatusText() const { return status; }

private:
    class Job;
    struct JobResult;
    void finishJob (std::unique_ptr<JobResult> r);
    void say (const juce::String& role, const juce::String& text);
    void changed() { ++version; sendChangeMessage(); }
    void pushHistory (const Snapshot& s);
    void releaseAudition();
    juce::StringArray userModifications() const;

    OmniVoiceProcessor& proc;
    ProfileLibrary library;

    std::shared_ptr<const juce::AudioBuffer<float>> source, reference;
    double sourceRate = 48000.0, referenceRate = 48000.0;
    juce::String sourceName, referenceName;
    std::unique_ptr<VocalAnalysis> sourceAnalysis, referenceAnalysis;

    Interpretation interpretation;
    ProductionTarget target;
    bool hasTarget = false;
    ChainSpec proposal;
    std::vector<Iteration> iterations;
    bool pending = false, needsConfirm = false;
    juce::StringArray referenceNotes;

    std::vector<Snapshot> history;
    int historyIndex = -1;
    std::unique_ptr<Snapshot> lastApplied, beforeLastApply;
    bool abShowingBefore = false;

    struct Message { juce::String role, text; };
    std::vector<Message> conversation;
    juce::String status = "idle", stage, auditionWhich = "off", error;

    std::unique_ptr<Job> job;
    bool busy = false;
    std::atomic<float> progress { 0.0f };
    uint32_t version = 1;
    std::shared_ptr<juce::AudioBuffer<float>> originalAudition, referenceAudition;

    JUCE_DECLARE_WEAK_REFERENCEABLE (SignatureSession)
};
} // namespace omni::sig
