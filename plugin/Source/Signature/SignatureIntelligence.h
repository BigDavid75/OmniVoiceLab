#pragma once
#include "VocalAnalyzer.h"
#include <map>
#include <set>

namespace omni::sig
{
/** A production direction as numeric dimensions ("tone.brightness", "layers.dbl", "space.reverb", ...)
    plus a few categorical choices. Profiles, descriptors and reference audio all write into this. */
struct ProductionTarget
{
    std::map<juce::String, float> num;
    juce::String tuningStyle = "Modern", satMode = "Tape", delayDiv = "1/8";
    bool naturalVibrato = true, pingPong = true;
    juce::StringArray insertOrder { "eq", "comp", "sat" };
    juce::StringArray characteristics, techniques, sources;

    float get (const juce::String& k, float fallback = 0.0f) const { auto it = num.find (k); return it != num.end() ? it->second : fallback; }
    void set (const juce::String& k, float v) { num[k] = v; }
    juce::var toVar() const;
    static ProductionTarget fromVar (const juce::var& v);
};

/** One profile of the library (artist / genre / song / reference / descriptive). */
struct SignatureProfile
{
    juce::String id, name, kind, genre, reference;
    juce::StringArray aliases, characteristics, techniques, basedOn;
    juce::var targets;
};

struct DescriptorDef
{
    juce::String id, kind, scope;
    juce::StringArray aliases;
    std::map<juce::String, float> deltas;
};

/** Loads the built-in library (shared/signature_profiles.json) plus user JSON files from the Profiles folder. */
class ProfileLibrary
{
public:
    void loadBuiltIn (const juce::String& json);
    int loadUserFolder (const juce::File& dir);
    static juce::File userProfilesFolder();

    const std::vector<SignatureProfile>& profiles() const noexcept { return all; }
    const std::vector<DescriptorDef>& descriptors() const noexcept { return descs; }
    const SignatureProfile* find (const juce::String& id) const;
    /** Fully resolved target for a profile: defaults <- basedOn profiles <- own targets. */
    ProductionTarget resolve (const juce::String& id) const;
    ProductionTarget defaults() const;

private:
    void addProfiles (const juce::var& list);
    void addDescriptors (const juce::var& list);
    static void overlay (ProductionTarget& t, const juce::var& targets);
    juce::var defaultTargets;
    std::vector<SignatureProfile> all;
    std::vector<DescriptorDef> descs;
};

/** Result of reading a natural-language request. */
struct Interpretation
{
    struct Ref { juce::String id, name, kind, matched; };
    struct Desc { juce::String id, matched, scope; float intensity = 1.0f; };
    std::vector<Ref> references;
    std::vector<Desc> descriptors;
    juce::StringArray unknownReferences;   // "sound like X" where X is not in the library
    bool cloneRequest = false;             // asked to sound *exactly* like / clone a voice
    juce::String text;
    juce::var toVar() const;
    bool empty() const { return references.empty() && descriptors.empty(); }
};

class Interpreter
{
public:
    explicit Interpreter (const ProfileLibrary& l) : lib (l) {}
    Interpretation interpret (const juce::String& request) const;

    /** Builds a target from matched references (or the library defaults when none). */
    ProductionTarget buildTarget (const Interpretation& in) const;
    /** Applies descriptor deltas; returns the dimensions that changed. */
    std::set<juce::String> applyDescriptors (ProductionTarget& t, const Interpretation& in) const;

private:
    const ProfileLibrary& lib;
};

/** A concrete chain: plug-in parameter values (same units as the UI's setParam: 0..1 floats, choice
    index, bool 0/1, int value), insert order and the reasoning behind each decision. */
struct ChainSpec
{
    std::map<juce::String, float> params;
    juce::String order = "eq,comp,sat";
    juce::StringArray rationale;
    float loudnessTarget = -16.0f;
    juce::var toVar() const;
};

class ChainGenerator
{
public:
    struct Context { double bpm = 120.0; };

    /** Full chain for a target, adapted to the measured source (and optional reference) analysis. */
    static ChainSpec generate (const ProductionTarget& t, const VocalAnalysis& src, const VocalAnalysis* ref, const Context& ctx);

    /** Follow-up edit: regenerate only the parameter groups affected by `changedDims`, keeping every other
        current value (including the user's own tweaks). */
    static ChainSpec modify (const ProductionTarget& t, const std::set<juce::String>& changedDims, const VocalAnalysis& src,
                             const VocalAnalysis* ref, const Context& ctx, const std::map<juce::String, float>& current,
                             const juce::String& currentOrder);

    /** Parameter groups a dimension drives (tone, dynamics, saturation, tuning, layers, layerTone, space, output, order). */
    static std::set<juce::String> groupsFor (const std::set<juce::String>& dims);
    static std::set<juce::String> groupsOfParam (const juce::String& id);

    /** Moves a target toward a reference recording (tonal balance, dynamics, space, width, loudness). */
    static void matchReference (ProductionTarget& t, const VocalAnalysis& src, const VocalAnalysis& ref, juce::StringArray& notes);

    /** Tonal-balance target per band (dB relative to the full spectrum) for a production target. */
    static std::array<float, 7> bandTargets (const ProductionTarget& t);

    static constexpr float kNeutralBands[7] = { -35.0f, -14.0f, -6.0f, -2.5f, -10.0f, -18.0f, -28.0f };
};
} // namespace omni::sig
