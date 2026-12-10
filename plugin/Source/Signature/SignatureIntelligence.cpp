#include "SignatureIntelligence.h"
#include "SignatureChain.h"
#include "../AutoTune/State/AutoTuneParameters.h"
#include <cmath>

namespace omni::sig
{
namespace
{
const juce::StringArray kLayerKeys { "dbl", "hup", "hdn", "oup", "odn", "atm" };
const juce::StringArray kDivisions { "1/16", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2" };

float lerp (float a, float b, float t) { return a + (b - a) * juce::jlimit (0.0f, 1.0f, t); }

juce::String normalise (const juce::String& s)
{
    juce::String out;
    for (auto c : s.toLowerCase())
        out << ((juce::CharacterFunctions::isLetterOrDigit (c) || c == '&' || c == '-' || c == '\'') ? juce::String::charToString (c) : " ");
    while (out.contains ("  ")) out = out.replace ("  ", " ");
    return " " + out.trim() + " ";
}

/** Finds " phrase " in `text` (already normalised); returns index or -1. Masks the match so shorter
    aliases cannot match the same words again. */
int findAndMask (juce::String& text, const juce::String& phrase)
{
    const auto needle = " " + phrase.toLowerCase().trim() + " ";
    const int idx = text.indexOf (needle);
    if (idx < 0) return -1;
    text = text.substring (0, idx + 1) + juce::String::repeatedString ("#", needle.length() - 2) + text.substring (idx + needle.length() - 1);
    return idx;
}

juce::StringArray wordsBefore (const juce::String& text, int idx, int count)
{
    juce::StringArray w;
    w.addTokens (text.substring (0, juce::jmax (0, idx)), " ", {});
    w.removeEmptyStrings();
    juce::StringArray out;
    for (int i = juce::jmax (0, w.size() - count); i < w.size(); ++i) out.add (w[i]);
    return out;
}
} // namespace

//==============================================================================
juce::var ProductionTarget::toVar() const
{
    auto* o = new juce::DynamicObject();
    auto* n = new juce::DynamicObject();
    for (auto& [k, v] : num) n->setProperty (k, std::round (v * 1000.0f) / 1000.0f);
    o->setProperty ("num", juce::var (n));
    o->setProperty ("tuningStyle", tuningStyle);
    o->setProperty ("satMode", satMode);
    o->setProperty ("delayDiv", delayDiv);
    o->setProperty ("naturalVibrato", naturalVibrato);
    o->setProperty ("pingPong", pingPong);
    o->setProperty ("insertOrder", insertOrder.joinIntoString (","));
    o->setProperty ("characteristics", characteristics);
    o->setProperty ("techniques", techniques);
    o->setProperty ("sources", sources);
    return juce::var (o);
}

ProductionTarget ProductionTarget::fromVar (const juce::var& v)
{
    ProductionTarget t;
    if (auto* n = v["num"].getDynamicObject())
        for (auto& p : n->getProperties()) t.num[p.name.toString()] = (float) (double) p.value;
    t.tuningStyle = v["tuningStyle"].toString();
    t.satMode = v["satMode"].toString();
    t.delayDiv = v["delayDiv"].toString();
    t.naturalVibrato = (bool) v["naturalVibrato"];
    t.pingPong = (bool) v["pingPong"];
    t.insertOrder.clear();
    t.insertOrder.addTokens (v["insertOrder"].toString(), ",", {});
    auto arr = [] (const juce::var& a) { juce::StringArray s; if (auto* x = a.getArray()) for (auto& e : *x) s.add (e.toString()); return s; };
    t.characteristics = arr (v["characteristics"]);
    t.techniques = arr (v["techniques"]);
    t.sources = arr (v["sources"]);
    return t;
}

//==============================================================================
juce::File ProfileLibrary::userProfilesFolder()
{
   #if JUCE_MAC
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
   #else
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    return base.getChildFile ("Pulse Lab").getChildFile ("OmniVoice Lab").getChildFile ("Signature Profiles");
}

void ProfileLibrary::loadBuiltIn (const juce::String& json)
{
    const auto v = juce::JSON::parse (json);
    defaultTargets = v["defaults"];
    addProfiles (v["profiles"]);
    addDescriptors (v["descriptors"]);
}

int ProfileLibrary::loadUserFolder (const juce::File& dir)
{
    int added = 0;
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto v = juce::JSON::parse (f);
        const auto before = all.size();
        if (v["profiles"].isArray()) addProfiles (v["profiles"]);
        else if (v["id"].isString()) { juce::Array<juce::var> one { v }; addProfiles (juce::var (one)); }
        if (v["descriptors"].isArray()) addDescriptors (v["descriptors"]);
        added += (int) (all.size() - before);
    }
    return added;
}

void ProfileLibrary::addProfiles (const juce::var& list)
{
    auto arr = [] (const juce::var& a) { juce::StringArray s; if (auto* x = a.getArray()) for (auto& e : *x) s.add (e.toString()); return s; };
    if (auto* a = list.getArray())
        for (const auto& p : *a)
        {
            SignatureProfile sp;
            sp.id = p["id"].toString();
            if (sp.id.isEmpty()) continue;
            sp.name = p["name"].toString();
            sp.kind = p["kind"].toString();
            sp.genre = p["genre"].toString();
            sp.reference = p["reference"].toString();
            sp.aliases = arr (p["aliases"]);
            sp.characteristics = arr (p["characteristics"]);
            sp.techniques = arr (p["techniques"]);
            sp.basedOn = arr (p["basedOn"]);
            sp.targets = p["targets"];
            all.erase (std::remove_if (all.begin(), all.end(), [&] (const SignatureProfile& x) { return x.id == sp.id; }), all.end());
            all.push_back (std::move (sp));
        }
}

void ProfileLibrary::addDescriptors (const juce::var& list)
{
    if (auto* a = list.getArray())
        for (const auto& d : *a)
        {
            DescriptorDef dd;
            dd.id = d["id"].toString();
            dd.kind = d["kind"].toString();
            dd.scope = d["scope"].toString();
            if (auto* al = d["aliases"].getArray()) for (auto& e : *al) dd.aliases.add (e.toString());
            if (auto* o = d["deltas"].getDynamicObject()) for (auto& p : o->getProperties()) dd.deltas[p.name.toString()] = (float) (double) p.value;
            descs.erase (std::remove_if (descs.begin(), descs.end(), [&] (const DescriptorDef& x) { return x.id == dd.id; }), descs.end());
            descs.push_back (std::move (dd));
        }
}

const SignatureProfile* ProfileLibrary::find (const juce::String& id) const
{
    for (const auto& p : all) if (p.id == id) return &p;
    return nullptr;
}

void ProfileLibrary::overlay (ProductionTarget& t, const juce::var& targets)
{
    auto* o = targets.getDynamicObject();
    if (o == nullptr) return;
    for (auto& sec : o->getProperties())
    {
        const auto section = sec.name.toString();
        if (section == "insertOrder")
        {
            t.insertOrder.clear();
            if (auto* a = sec.value.getArray()) for (auto& e : *a) t.insertOrder.add (e.toString());
            continue;
        }
        if (section == "loudnessLufs") { t.set ("output.loudness", (float) (double) sec.value); continue; }
        auto* so = sec.value.getDynamicObject();
        if (so == nullptr) continue;
        if (section == "layers") // a profile that lists layers defines the complete layer set
            for (auto it = t.num.begin(); it != t.num.end();)
                it = (it->first.startsWith ("layers.") && it->first != "layers.tone" && it->first != "layers.level") ? t.num.erase (it) : std::next (it);
        for (auto& kv : so->getProperties())
        {
            const auto key = section + "." + kv.name.toString();
            const auto& v = kv.value;
            if (v.isArray() && v.size() == 2) { t.set (key + ".lo", (float) (double) v[0]); t.set (key + ".hi", (float) (double) v[1]); }
            else if (v.isBool()) { if (key == "tuning.naturalVibrato") t.naturalVibrato = (bool) v; else if (key == "space.pingPong") t.pingPong = (bool) v; }
            else if (v.isString())
            {
                if (key == "tuning.style") t.tuningStyle = v.toString();
                else if (key == "saturation.mode") t.satMode = v.toString();
                else if (key == "space.delayDiv") t.delayDiv = v.toString();
            }
            else if (v.isDouble() || v.isInt()) t.set (key, (float) (double) v);
        }
    }
}

ProductionTarget ProfileLibrary::defaults() const
{
    ProductionTarget t;
    overlay (t, defaultTargets);
    t.sources.add ("Library defaults");
    return t;
}

ProductionTarget ProfileLibrary::resolve (const juce::String& id) const
{
    ProductionTarget t = defaults();
    t.sources.clear();
    const auto* p = find (id);
    if (p == nullptr) return t;
    for (const auto& base : p->basedOn)
        if (const auto* bp = find (base); bp != nullptr && bp->id != id) overlay (t, bp->targets);
    overlay (t, p->targets);
    // a profile that only points at others (e.g. a song) inherits their descriptions
    t.characteristics = p->characteristics;
    t.techniques = p->techniques;
    for (const auto& base : p->basedOn)
        if (const auto* bp = find (base))
        {
            if (p->characteristics.size() <= 1) t.characteristics.addArray (bp->characteristics);
            if (p->techniques.isEmpty()) t.techniques.addArray (bp->techniques);
        }
    t.characteristics.removeDuplicates (true);
    t.techniques.removeDuplicates (true);
    t.sources.add (p->name);
    return t;
}

//==============================================================================
juce::var Interpretation::toVar() const
{
    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> refs, ds;
    for (const auto& r : references) { auto* x = new juce::DynamicObject(); x->setProperty ("id", r.id); x->setProperty ("name", r.name); x->setProperty ("kind", r.kind); x->setProperty ("matched", r.matched); refs.add (juce::var (x)); }
    for (const auto& d : descriptors) { auto* x = new juce::DynamicObject(); x->setProperty ("id", d.id); x->setProperty ("matched", d.matched); x->setProperty ("scope", d.scope); x->setProperty ("intensity", d.intensity); ds.add (juce::var (x)); }
    o->setProperty ("references", refs);
    o->setProperty ("descriptors", ds);
    o->setProperty ("unknown", unknownReferences);
    o->setProperty ("cloneRequest", cloneRequest);
    return juce::var (o);
}

Interpretation Interpreter::interpret (const juce::String& request) const
{
    Interpretation in;
    in.text = request;
    auto text = normalise (request);
    const auto original = text;

    // ---- references (longest aliases first) ----
    std::vector<std::pair<juce::String, const SignatureProfile*>> aliases;
    for (const auto& p : lib.profiles()) for (const auto& a : p.aliases) aliases.push_back ({ a, &p });
    std::sort (aliases.begin(), aliases.end(), [] (auto& x, auto& y) { return x.first.length() > y.first.length(); });

    // descriptors are matched before genre words so "lo-fi sound" stays a descriptor
    std::vector<std::pair<juce::String, const DescriptorDef*>> dAliases;
    for (const auto& d : lib.descriptors()) for (const auto& a : d.aliases) dAliases.push_back ({ a, &d });
    std::sort (dAliases.begin(), dAliases.end(), [] (auto& x, auto& y) { return x.first.length() > y.first.length(); });

    const juce::StringArray boost { "very", "really", "super", "extremely", "much", "way", "lot", "lots", "heavily", "massively" };
    const juce::StringArray soften { "bit", "slightly", "little", "touch", "subtle", "subtly", "somewhat" };
    const juce::StringArray negate { "less", "not", "reduce", "lower", "decrease", "remove", "without", "no", "fewer" };
    const juce::StringArray leadWords { "lead", "main" };
    const juce::StringArray layerWords { "background", "backing", "bvs", "bv", "layers", "stacks", "harmonies", "doubles", "adlibs", "ad-libs" };

    for (const auto& [alias, d] : dAliases)
    {
        int idx;
        while ((idx = findAndMask (text, alias)) >= 0)
        {
            Interpretation::Desc ds;
            ds.id = d->id;
            ds.matched = alias;
            ds.scope = d->scope;
            const auto prev = wordsBefore (original, idx + 1, 3);
            float k = 1.0f;
            for (const auto& w : prev)
            {
                if (boost.contains (w)) k = 1.5f;
                if (soften.contains (w)) k = 0.5f;
                if (negate.contains (w) && ! alias.startsWith ("less") && ! alias.startsWith ("reduce") && ! alias.startsWith ("no ")) k = -std::abs (k);
            }
            ds.intensity = k;
            if (ds.scope.isEmpty())
            {
                // scope from nearby words: "make the lead brighter", "make the background vocals darker"
                const auto near = wordsBefore (original, idx + 1, 4);
                for (const auto& w : near)
                {
                    if (leadWords.contains (w)) ds.scope = "lead";
                    if (layerWords.contains (w)) ds.scope = "layers";
                }
            }
            in.descriptors.push_back (ds);
        }
    }

    for (const auto& [alias, p] : aliases)
    {
        if (findAndMask (text, alias) >= 0)
        {
            bool dup = false;
            for (const auto& r : in.references) dup = dup || r.id == p->id;
            if (! dup) in.references.push_back ({ p->id, p->name, p->kind, alias });
        }
    }

    // ---- unrecognised references: "sound like X", "in the style of X" ----
    const juce::StringArray cues { "sound like ", "sounds like ", "sounding like ", "style of ", "similar to ", "inspired by ", "vibe of ", "vibes of " };
    const juce::StringArray stop { "but", "and", "with", "please", "on", "for", "while", "though", "except", "more", "less" };
    const juce::StringArray ignore { "this", "that", "it", "the reference", "this reference", "my reference", "the track", "this track", "this song", "a", "the" };
    for (const auto& cue : cues)
    {
        int from = 0;
        while (true)
        {
            const int i = original.indexOf (from, " " + cue);
            if (i < 0) break;
            from = i + cue.length();
            juce::StringArray w;
            w.addTokens (original.substring (i + 1 + cue.length()), " ", {});
            w.removeEmptyStrings();
            juce::StringArray phrase;
            for (const auto& x : w) { if (stop.contains (x) || phrase.size() >= 4) break; phrase.add (x); }
            const auto ph = phrase.joinIntoString (" ").trim();
            if (ph.isEmpty() || ignore.contains (ph) || ph.startsWith ("this ") || ph.startsWith ("my ")) continue;
            // covered by a recognised reference or descriptor?
            const auto masked = normalise (ph);
            bool covered = false;
            for (const auto& r : in.references) covered = covered || masked.contains (" " + r.matched + " ");
            for (const auto& d : in.descriptors) covered = covered || masked.contains (" " + d.matched + " ");
            if (! covered) in.unknownReferences.addIfNotAlreadyThere (ph);
        }
    }

    for (const auto& w : { " exactly like ", " clone ", " identical to ", " his voice ", " her voice ", " their voice ", " same voice " })
        if (original.contains (w)) in.cloneRequest = true;
    return in;
}

ProductionTarget Interpreter::buildTarget (const Interpretation& in) const
{
    if (in.references.empty()) return lib.defaults();
    std::vector<ProductionTarget> ts;
    for (const auto& r : in.references) ts.push_back (lib.resolve (r.id));
    ProductionTarget out = ts.front();
    if (ts.size() > 1)
    {
        std::set<juce::String> keys;
        for (const auto& t : ts) for (auto& [k, v] : t.num) keys.insert (k);
        const auto defaults = lib.defaults();
        for (const auto& k : keys)
        {
            float sum = 0;
            for (const auto& t : ts) sum += t.get (k, k.startsWith ("layers.") ? 0.0f : defaults.get (k, 0.0f));
            out.set (k, sum / (float) ts.size());
        }
        for (size_t i = 1; i < ts.size(); ++i)
        {
            out.characteristics.addArray (ts[i].characteristics);
            out.techniques.addArray (ts[i].techniques);
            out.sources.addArray (ts[i].sources);
        }
        out.characteristics.removeDuplicates (true);
        out.techniques.removeDuplicates (true);
    }
    return out;
}

std::set<juce::String> Interpreter::applyDescriptors (ProductionTarget& t, const Interpretation& in) const
{
    std::set<juce::String> changed;
    auto clampDim = [] (const juce::String& k, float v) {
        if (k == "output.loudness") return juce::jlimit (-24.0f, -10.0f, v);
        if (k.startsWith ("tone.") || k == "layers.tone") return juce::jlimit (-1.0f, 1.0f, v);
        return juce::jlimit (0.0f, 1.0f, v);
    };
    for (const auto& d : in.descriptors)
    {
        const DescriptorDef* def = nullptr;
        for (const auto& x : lib.descriptors()) if (x.id == d.id) def = &x;
        if (def == nullptr) continue;
        for (auto [dim, delta] : def->deltas)
        {
            delta *= d.intensity;
            juce::String key = dim;
            if (d.scope == "layers")
            {
                if (dim.startsWith ("tone.brightness") || dim.startsWith ("tone.air")) key = "layers.tone";
                else if (dim == "space.reverb") key = "layers.wet";
                else if (dim.startsWith ("tone.") || dim.startsWith ("dynamics.") || dim.startsWith ("tuning.")) continue;
            }
            else if (d.scope == "lead")
            {
                if (dim.startsWith ("layers.")) continue;
                if (dim == "space.reverb" || dim == "space.delay") { key = "space.leadDry"; delta = -delta; }
            }
            if (key == "layers.level")
            {
                for (auto& [k, v] : t.num)
                    if (k.startsWith ("layers.") && kLayerKeys.contains (k.fromFirstOccurrenceOf ("layers.", false, false)) && v > 0.0f)
                    {
                        v = juce::jlimit (0.0f, 1.0f, v * (1.0f + delta * 1.5f));
                        changed.insert (k);
                    }
                continue;
            }
            const float base = key == "output.loudness" ? t.get (key, -16.0f) : t.get (key, 0.0f);
            t.set (key, clampDim (key, base + delta));
            changed.insert (key);
        }
    }
    return changed;
}

//==============================================================================
juce::var ChainSpec::toVar() const
{
    auto* o = new juce::DynamicObject();
    auto* p = new juce::DynamicObject();
    for (auto& [k, v] : params) p->setProperty (k, v);
    o->setProperty ("params", juce::var (p));
    o->setProperty ("order", order);
    o->setProperty ("rationale", rationale);
    o->setProperty ("loudnessTarget", loudnessTarget);
    return juce::var (o);
}

std::set<juce::String> ChainGenerator::groupsFor (const std::set<juce::String>& dims)
{
    std::set<juce::String> g;
    for (const auto& d : dims)
    {
        if (d.startsWith ("tone.") || d.startsWith ("bandTarget.")) g.insert ("tone");
        else if (d.startsWith ("dynamics.")) g.insert ("dynamics");
        else if (d.startsWith ("saturation.")) g.insert ("saturation");
        else if (d.startsWith ("tuning.")) g.insert ("tuning");
        else if (d == "layers.tone") g.insert ("layerTone");
        else if (d == "layers.wet") g.insert ("space");
        else if (d.startsWith ("layers.")) g.insert ("layers");
        else if (d.startsWith ("space.")) g.insert ("space");
        else if (d.startsWith ("output.")) g.insert ("output");
        else if (d == "insertOrder") g.insert ("order");
    }
    return g;
}

std::set<juce::String> ChainGenerator::groupsOfParam (const juce::String& id)
{
    if (id.startsWith ("sig_eq") || id == "prep_deEss" || id == "prep_air" || id == "prep_presence" || id == "prep_warmth" || id == "prep_lowCut") return { "tone" };
    if (id == "prep_gate" || id == "prep_on") return { "tone" };
    if (id.startsWith ("sig_comp")) return { "dynamics" };
    if (id.startsWith ("sig_sat")) return { "saturation" };
    if (id.startsWith ("tune_")) return { "tuning" };
    if (id.startsWith ("sig_dly") || id.startsWith ("sig_verb") || id == "sig_width") return { "space" };
    if (id == "sig_out" || id == "input") return { "output" };
    if (id.startsWith ("choir_") || id.startsWith ("mut_")) return { "layers" };
    for (const auto& k : kLayerKeys)
        if (id.startsWith ("sig_" + k))
        {
            if (id.endsWith ("Tone")) return { "layerTone" };
            if (id.endsWith ("Verb") || id.endsWith ("Dly")) return { "space", "layers" };
            return { "layers" };
        }
    if (id.startsWith ("sig_lead"))
    {
        if (id.endsWith ("Verb") || id.endsWith ("Dly")) return { "space" };
        return { "lead" };
    }
    if (id == "sig_on" || id == "sig_hupInterval" || id == "sig_hdnInterval") return { "layers" };
    return {};
}

void ChainGenerator::matchReference (ProductionTarget& t, const VocalAnalysis& src, const VocalAnalysis& ref, juce::StringArray& notes)
{
    t.sources.add ("Reference audio");
    if (ref.looksLikeFullMix)
        notes.add ("The reference looks like a full mix (broadband, weakly monophonic). Its overall tonal balance above 500 Hz, "
                   "width and dynamics are matched. Isolating the reference vocal would need a source-separation model, which is not installed.");
    // tonal balance: explicit band targets (full mix: only bands that vocals dominate)
    for (int b = 0; b < 7; ++b)
    {
        if (ref.looksLikeFullMix && b < 3) continue;
        t.set ("bandTarget." + juce::String (b), ref.bandDb[(size_t) b]);
    }
    notes.add (juce::String::formatted ("Tonal balance: reference presence %.1f dB / air %.1f dB vs. yours %.1f / %.1f dB (relative to total).",
                                        ref.bandDb[4], ref.bandDb[6], src.bandDb[4], src.bandDb[6]));
    // dynamics
    if (! ref.looksLikeFullMix && ref.dynamicRangeDb > 0 && src.dynamicRangeDb > 0)
    {
        const float c = juce::jlimit (0.1f, 0.95f, 0.45f + (src.dynamicRangeDb - ref.dynamicRangeDb) / 20.0f);
        t.set ("dynamics.compression", c);
        notes.add (juce::String::formatted ("Dynamics: reference range %.1f dB vs. yours %.1f dB -> compression %.0f%%.", ref.dynamicRangeDb, src.dynamicRangeDb, c * 100.0f));
    }
    else if (ref.loudnessRangeLu > 0)
    {
        t.set ("dynamics.compression", juce::jlimit (0.2f, 0.9f, 0.9f - ref.loudnessRangeLu / 20.0f));
        notes.add (juce::String::formatted ("Dynamics: reference loudness range %.1f LU.", ref.loudnessRangeLu));
    }
    // width
    if (ref.channels >= 2)
    {
        const float w = juce::jlimit (0.0f, 1.0f, (ref.sideToMidDb + 25.0f) / 20.0f);
        t.set ("space.width", w);
        notes.add (juce::String::formatted ("Stereo: reference side/mid %.1f dB -> width %.0f%%.", ref.sideToMidDb, w * 100.0f));
    }
    // space
    if (ref.tailValid)
    {
        const float r = juce::jlimit (0.0f, 1.0f, (ref.reverbTailDb + 30.0f) / 22.0f);
        t.set ("space.reverb", r);
        notes.add (juce::String::formatted ("Space: reference phrase tails sit %.1f dB below the phrase -> reverb %.0f%%.", ref.reverbTailDb, r * 100.0f));
    }
    // loudness and tuning only from an isolated vocal
    if (! ref.looksLikeFullMix)
    {
        t.set ("output.loudness", juce::jlimit (-24.0f, -10.0f, ref.integratedLufs));
        if (ref.pitchValid)
        {
            const float amt = ref.meanAbsCents < 7.0f ? 0.8f : ref.meanAbsCents > 15.0f ? 0.25f : 0.5f;
            t.set ("tuning.amount", amt);
            notes.add (juce::String::formatted ("Tuning: reference mean deviation %.1f cents -> tuning %.0f%%.", ref.meanAbsCents, amt * 100.0f));
        }
    }
}

std::array<float, 7> ChainGenerator::bandTargets (const ProductionTarget& t)
{
    const float bright = t.get ("tone.brightness"), warm = t.get ("tone.warmth"), airD = t.get ("tone.air"),
                presD = t.get ("tone.presence"), mudCut = t.get ("tone.mudCut", 0.5f);
    std::array<float, 7> target {};
    for (int b = 0; b < 7; ++b) target[(size_t) b] = kNeutralBands[b];
    target[1] += 4.0f * warm - 2.0f * bright;
    target[2] += 2.0f * warm - 4.0f * mudCut;
    target[4] += 3.0f * bright + 4.0f * presD;
    target[5] += 3.0f * bright;
    target[6] += 4.0f * bright + 6.0f * airD;
    for (int b = 0; b < 7; ++b)
        if (t.num.count ("bandTarget." + juce::String (b))) target[(size_t) b] = t.get ("bandTarget." + juce::String (b));
    return target;
}

ChainSpec ChainGenerator::generate (const ProductionTarget& t, const VocalAnalysis& src, const VocalAnalysis* ref, const Context& ctx)
{
    ChainSpec spec;
    auto P = [&] (const juce::String& id, float v) { spec.params[id] = v; };
    auto why = [&] (const juce::String& s) { spec.rationale.add (s); };
    const float bright = t.get ("tone.brightness");
    juce::ignoreUnused (ref);

    // ======================= tuning =======================
    float tuning = t.get ("tuning.amount", 0.5f);
    if (src.pitchValid && src.meanAbsCents < 6.0f && tuning < 0.6f)
    {
        tuning = juce::jmax (0.0f, tuning - 0.15f);
        why (juce::String::formatted ("Tuning: your take is already tight (mean deviation %.1f cents), so correction was eased.", src.meanAbsCents));
    }
    P ("tune_on", tuning > 0.05f ? 1.0f : 0.0f);
    const float ms = lerp (t.get ("tuning.retuneMs.hi", 60), t.get ("tuning.retuneMs.lo", 20), tuning);
    P ("tune_speed", omni::at::Map::retuneNorm (ms));
    P ("tune_flex", lerp (t.get ("tuning.flex.hi", 0.4f), t.get ("tuning.flex.lo", 0.2f), tuning));
    P ("tune_humanize", lerp (t.get ("tuning.humanize.hi", 0.3f), t.get ("tuning.humanize.lo", 0.1f), tuning));
    P ("tune_style", t.tuningStyle == "Classic" ? 1.0f : 0.0f);
    P ("tune_vibrato", t.naturalVibrato ? 1.0f : 0.0f);
    P ("tune_formant", 1.0f);
    P ("tune_throat", 0.5f); // 100 %: the singer's own vocal tract is kept (identity preservation)
    why (juce::String::formatted ("Tuning: %s correction, retune %.0f ms, %s vibrato.", t.tuningStyle.toRawUTF8(), ms, t.naturalVibrato ? "natural" : "flattened"));
    if (src.keyRoot >= 0)
    {
        P ("tune_key", (float) src.keyRoot);
        P ("tune_scale", src.keyMinor ? 2.0f : 1.0f); // Natural Minor / Major
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        why (juce::String::formatted ("Key: %s %s estimated from your pitch distribution (confidence %.0f%%).", names[src.keyRoot],
                                      src.keyMinor ? "minor" : "major", src.keyConfidence * 100.0f));
    }
    else if (src.pitchValid)
    {
        P ("tune_scale", 0.0f);
        why ("Key: not enough tonal evidence to estimate a key; tuning uses the chromatic scale (set the key to correct it).");
    }
    if (src.pitchValid)
    {
        const float med = 69.0f + 12.0f * std::log2 (src.f0MedianHz / 440.0f);
        const int input = src.f0LowHz < 85.0f || med < 50.0f ? 2 : med > 64.0f && src.f0LowHz > 160.0f ? 0 : 1;
        P ("tune_input", (float) input);
        why (juce::String::formatted ("Register: %s, median %.0f Hz (range %.0f-%.0f Hz) -> pitch tracking set for %s.", src.reg.toRawUTF8(),
                                      src.f0MedianHz, src.f0LowHz, src.f0HighHz, input == 0 ? "Soprano" : input == 2 ? "Low Male" : "Alto/Tenor"));
    }

    // ======================= gain staging =======================
    // bring the recording to ~-18 LUFS at the plug-in input so every threshold below works at a known level
    const float trimDb = juce::jlimit (-24.0f, 12.0f, -18.0f - src.integratedLufs);
    const float staged = src.integratedLufs + trimDb;
    P ("input", (trimDb + 24.0f) / 36.0f);
    if (std::abs (trimDb) > 0.5f) why (juce::String::formatted ("Input gain %+.1f dB: your take measures %.1f LUFS, staged to %.1f LUFS before processing.", trimDb, src.integratedLufs, staged));

    // ======================= clean-up (Vocal Prep) =======================
    P ("prep_on", 1.0f);
    P ("prep_lowCut", 0.0f);       // high-pass handled by the Signature EQ
    P ("prep_air", 0.0f);
    P ("prep_presence", Map::invBipolarDb (0.0f, 5.5f));
    P ("prep_warmth", 0.4f);
    {
        const float thr = juce::jlimit (-70.0f, -22.0f, src.noiseFloorDb + trimDb + 8.0f);
        P ("prep_gate", src.snrDb < 40.0f ? (thr + 72.0f) / 50.0f : 0.05f);
        if (src.snrDb < 40.0f) why (juce::String::formatted ("Noise gate at %.0f dBFS: measured noise floor %.0f dBFS after input gain (SNR %.0f dB).", thr, src.noiseFloorDb + trimDb, src.snrDb));
    }

    // ======================= tone (Signature EQ) =======================
    const auto target = bandTargets (t);
    auto corr = [&] (int b, float lo, float hi) { return juce::jlimit (lo, hi, (target[(size_t) b] - src.bandDb[(size_t) b]) * 0.75f); };
    const float lowDb = corr (1, -6.0f, 6.0f), mudDb = corr (2, -9.0f, 3.0f), presDb = corr (4, -6.0f, 6.0f);
    float airDb = corr (6, -6.0f, 8.0f);
    const bool sibilant = src.sibilanceLevelDb > -6.0f || src.sibilanceFraction > 0.08f;
    if (sibilant && airDb > 2.0f)
    {
        airDb = 2.0f;
        why (juce::String::formatted ("Air limited to +2 dB: measured sibilance is already strong (%.1f dB, %.0f%% of the time).", src.sibilanceLevelDb, src.sibilanceFraction * 100.0f));
    }
    float hpf = src.pitchValid ? juce::jlimit (60.0f, 160.0f, src.f0LowHz * 0.7f) : 80.0f;
    if (src.bandDb[0] > -15.0f) hpf = juce::jmin (180.0f, hpf + 20.0f);
    P ("sig_eqOn", 1.0f);
    P ("sig_eqHpf", Map::inv (hpf, 20.0f, 300.0f));
    P ("sig_eqLow", Map::invBipolarDb (lowDb, 9.0f));
    P ("sig_eqMudFreq", Map::inv (300.0f, 150.0f, 800.0f));
    P ("sig_eqMud", Map::invBipolarDb (mudDb));
    P ("sig_eqPresFreq", Map::inv (bright < -0.2f ? 2500.0f : 3200.0f, 1500.0f, 6000.0f));
    P ("sig_eqPres", Map::invBipolarDb (presDb));
    P ("sig_eqAir", Map::invBipolarDb (airDb));
    why (juce::String::formatted ("EQ: high-pass %.0f Hz; low %+.1f dB, low-mid (300 Hz) %+.1f dB, presence %+.1f dB, air %+.1f dB "
                                  "(measured low-mid %.1f dB, presence %.1f dB, air %.1f dB relative to the full spectrum).",
                                  hpf, lowDb, mudDb, presDb, airDb, src.bandDb[2], src.bandDb[4], src.bandDb[6]));
    if (! src.resonances.empty())
    {
        const auto& r = src.resonances.front();
        const float cut = juce::jmin (9.0f, r.prominenceDb * 0.8f);
        P ("sig_eqResFreq", Map::inv (juce::jlimit (150.0f, 6000.0f, r.hz), 150.0f, 6000.0f));
        P ("sig_eqRes", cut / 15.0f);
        P ("sig_eqResQ", Map::inv (6.0f, 1.0f, 12.0f));
        why (juce::String::formatted ("Resonance notch: -%.1f dB at %.0f Hz (narrow peak %.1f dB above the surrounding spectrum).", cut, r.hz, r.prominenceDb));
    }
    else
        P ("sig_eqRes", 0.0f);
    {
        const float deEss = juce::jlimit (0.15f, 0.9f, (src.sibilanceLevelDb + 14.0f) / 14.0f + (airDb > 3.0f ? 0.15f : 0.0f));
        P ("prep_deEss", deEss);
        why (juce::String::formatted ("De-esser %.0f%%: measured sibilance %.1f dB relative to the voice.", deEss * 100.0f, src.sibilanceLevelDb));
    }

    // ======================= dynamics =======================
    float c = t.get ("dynamics.compression", 0.55f);
    if (src.dynamicRangeDb > 20.0f) c = juce::jmin (1.0f, c + 0.1f);
    if (src.dynamicRangeDb > 0 && src.dynamicRangeDb < 8.0f) c = juce::jmax (0.0f, c - 0.15f);
    {
        const float thr = juce::jlimit (-48.0f, -3.0f, staged + 3.0f - (4.0f + 14.0f * c));
        const float ratio = lerp (t.get ("dynamics.ratio.lo", 2.5f), t.get ("dynamics.ratio.hi", 4.0f), c);
        const float att = 0.5f * (t.get ("dynamics.attackMs.lo", 8) + t.get ("dynamics.attackMs.hi", 20));
        const float rel = 0.5f * (t.get ("dynamics.releaseMs.lo", 80) + t.get ("dynamics.releaseMs.hi", 180));
        const float makeup = juce::jlimit (0.0f, 12.0f, 0.5f * (4.0f + 14.0f * c) * (1.0f - 1.0f / ratio));
        P ("sig_compOn", c > 0.05f ? 1.0f : 0.0f);
        P ("sig_compThresh", (thr + 48.0f) / 48.0f);
        P ("sig_compRatio", std::log (ratio) / std::log (20.0f));
        P ("sig_compAttack", Map::inv (att, 0.1f, 100.0f));
        P ("sig_compRelease", Map::inv (rel, 10.0f, 1000.0f));
        P ("sig_compMakeup", makeup / 24.0f);
        why (juce::String::formatted ("Compressor: %.1f:1 at %.0f dBFS, attack %.0f ms, release %.0f ms, makeup %.1f dB "
                                      "(staged level %.1f LUFS, dynamic range %.1f dB).", ratio, thr, att, rel, makeup, staged, src.dynamicRangeDb));
    }

    // ======================= saturation =======================
    {
        const float a = t.get ("saturation.amount", 0.15f);
        P ("sig_satOn", a > 0.05f ? 1.0f : 0.0f);
        P ("sig_satMode", t.satMode == "Tube" ? 1.0f : 0.0f);
        P ("sig_satDrive", (6.0f + 18.0f * a) / 36.0f);
        P ("sig_satMix", juce::jlimit (0.0f, 1.0f, 0.4f + 0.6f * a));
        P ("sig_satTone", juce::jlimit (0.0f, 1.0f, 0.5f + 0.15f * bright));
        if (a > 0.05f) why (juce::String::formatted ("Saturation: %s, drive %.0f dB, mix %.0f%%.", t.satMode.toRawUTF8(), 6.0f + 18.0f * a, (0.4f + 0.6f * a) * 100.0f));
    }

    // ======================= layers =======================
    P ("sig_on", 1.0f);
    P ("sig_leadOn", 1.0f);
    P ("sig_leadGain", 0.75f);
    P ("sig_leadPan", 0.5f);
    P ("sig_leadMute", 0.0f);
    P ("sig_leadSolo", 0.0f);
    P ("sig_leadTone", 1.0f);
    const float layerTone = juce::jlimit (0.2f, 1.0f, 0.82f + 0.15f * t.get ("layers.tone"));
    static const std::map<juce::String, float> pans { { "dbl", 0.85f }, { "hup", -0.55f }, { "hdn", 0.55f }, { "oup", -0.35f }, { "odn", 0.35f }, { "atm", 0.0f } };
    const bool harmonyOk = src.pitchValid && src.voicedFraction > 0.3f;
    juce::StringArray made, skipped;
    for (const auto& k : kLayerKeys)
    {
        float level = t.get ("layers." + k);
        juce::String reason;
        if (level > 0.05f && (k == "hup" || k == "hdn") && ! harmonyOk) reason = "no stable pitch to harmonise";
        if (level > 0.05f && k == "odn" && src.pitchValid && src.f0LowHz < 85.0f) reason = "octave down would fall below 43 Hz for your lowest notes";
        if (level > 0.05f && k == "oup" && src.pitchValid && src.f0HighHz > 650.0f) reason = "octave up would exceed 1.3 kHz for your highest notes";
        if (reason.isNotEmpty()) { skipped.add (k + " (" + reason + ")"); level = 0.0f; }
        const bool on = level > 0.05f;
        P ("sig_" + k + "On", on ? 1.0f : 0.0f);
        P ("sig_" + k + "Gain", Map::invLayerDb (on ? -20.0f + 16.0f * level : -20.0f));
        P ("sig_" + k + "Pan", (pans.at (k) + 1.0f) * 0.5f);
        P ("sig_" + k + "Mute", 0.0f);
        P ("sig_" + k + "Solo", 0.0f);
        P ("sig_" + k + "Tone", k == "atm" ? layerTone * 0.85f : layerTone);
        if (on) made.add (juce::String (layerName ((int) kLayerKeys.indexOf (k) + 1)) + juce::String::formatted (" %.0f dB", -20.0f + 16.0f * level));
    }
    P ("sig_hupInterval", 0.0f); // diatonic 3rd above
    P ("sig_hdnInterval", 0.0f); // diatonic 3rd below
    if (! made.isEmpty()) why ("Generated layers (pitch-shifted from your lead, formants preserved): " + made.joinIntoString (", ") + ".");
    if (! skipped.isEmpty()) why ("Layers not created: " + skipped.joinIntoString ("; ") + ".");
    {
        const float choir = t.get ("layers.choir");
        P ("choir_on", choir > 0.05f ? 1.0f : 0.0f);
        if (choir > 0.05f) { P ("choir_mix", juce::jlimit (0.0f, 0.8f, choir)); why (juce::String::formatted ("Choir ensemble on at %.0f%% for stack width.", choir * 100.0f)); }
    }
    P ("mut_on", 0.0f);

    // ======================= space =======================
    const float width = t.get ("space.width", 0.55f), verb = t.get ("space.reverb", 0.3f), dly = t.get ("space.delay", 0.15f);
    const float leadDry = t.get ("space.leadDry", 0.65f), layersWet = t.get ("layers.wet");
    P ("sig_width", juce::jlimit (0.0f, 1.0f, 0.25f + 0.6f * width));
    P ("sig_verbOn", verb > 0.05f ? 1.0f : 0.0f);
    P ("sig_verbSize", juce::jlimit (0.0f, 1.0f, 0.3f + 0.65f * t.get ("space.reverbSize", 0.5f)));
    P ("sig_verbDamp", juce::jlimit (0.1f, 0.9f, 0.5f - 0.25f * bright));
    P ("sig_verbPredelay", juce::jlimit (0.0f, 1.0f, t.get ("space.predelayMs", 30.0f) / 200.0f));
    P ("sig_verbTone", juce::jlimit (0.0f, 1.0f, 0.6f + 0.2f * bright));
    P ("sig_verbReturn", 0.8f);
    P ("sig_dlyOn", dly > 0.05f ? 1.0f : 0.0f);
    P ("sig_dlyDiv", (float) juce::jmax (0, kDivisions.indexOf (t.delayDiv)));
    P ("sig_dlyFeedback", juce::jlimit (0.0f, 1.0f, (0.2f + 0.5f * t.get ("space.delayFeedback", 0.3f)) / 0.95f));
    P ("sig_dlyTone", juce::jlimit (0.0f, 1.0f, 0.5f + 0.2f * bright));
    P ("sig_dlyPingPong", t.pingPong ? 1.0f : 0.0f);
    P ("sig_dlyReturn", 0.8f);
    P ("sig_leadVerb", juce::jlimit (0.0f, 1.0f, verb * (1.0f - 0.75f * leadDry)));
    P ("sig_leadDly", juce::jlimit (0.0f, 1.0f, dly * (1.0f - 0.5f * leadDry) * 0.8f));
    for (const auto& k : kLayerKeys)
    {
        P ("sig_" + k + "Verb", juce::jlimit (0.0f, 1.0f, k == "atm" ? 1.0f : verb * 1.1f + layersWet));
        P ("sig_" + k + "Dly", juce::jlimit (0.0f, 1.0f, dly * 0.5f));
    }
    why (juce::String::formatted ("Space: width %.0f%%, reverb %.0f%% (lead send %.0f%%, layer sends %.0f%%), %s delay %s at %.0f BPM.",
                                  width * 100.0f, verb * 100.0f, verb * (1.0f - 0.75f * leadDry) * 100.0f,
                                  juce::jlimit (0.0f, 1.0f, verb * 1.1f + layersWet) * 100.0f, t.pingPong ? "ping-pong" : "stereo",
                                  t.delayDiv.toRawUTF8(), ctx.bpm));

    // ======================= order + output =======================
    juce::StringArray order;
    for (const auto& o : t.insertOrder) if (juce::StringArray { "eq", "comp", "sat" }.contains (o)) order.addIfNotAlreadyThere (o);
    for (const auto& o : { "eq", "comp", "sat" }) order.addIfNotAlreadyThere (o);
    spec.order = order.joinIntoString (",");
    if (spec.order != "eq,comp,sat") why ("Insert order " + spec.order.replace (",", " -> ") + " (profile technique).");
    P ("sig_out", 0.5f);
    spec.loudnessTarget = juce::jlimit (-24.0f, -10.0f, t.get ("output.loudness", -16.0f));
    return spec;
}

ChainSpec ChainGenerator::modify (const ProductionTarget& t, const std::set<juce::String>& dims, const VocalAnalysis& src,
                                  const VocalAnalysis* ref, const Context& ctx, const std::map<juce::String, float>& current,
                                  const juce::String& currentOrder)
{
    const auto full = generate (t, src, ref, ctx);
    const auto groups = groupsFor (dims);
    ChainSpec out;
    out.loudnessTarget = full.loudnessTarget;
    out.order = groups.count ("order") ? full.order : currentOrder;
    out.params = current;
    juce::StringArray changedGroups;
    for (const auto& [id, v] : full.params)
    {
        bool hit = false;
        for (const auto& g : groupsOfParam (id)) hit = hit || groups.count (g) > 0;
        if (hit) out.params[id] = v;
    }
    for (const auto& g : groups) changedGroups.add (g);
    out.rationale.add ("Follow-up edit: updated " + changedGroups.joinIntoString (", ") + "; every other module kept its current settings.");
    for (const auto& r : full.rationale)
    {
        const bool relevant = (groups.count ("tone") && (r.startsWith ("EQ") || r.startsWith ("Air") || r.startsWith ("De-esser")))
                              || (groups.count ("dynamics") && r.startsWith ("Compressor")) || (groups.count ("saturation") && r.startsWith ("Saturation"))
                              || (groups.count ("tuning") && r.startsWith ("Tuning")) || (groups.count ("layers") && r.contains ("layers"))
                              || (groups.count ("space") && r.startsWith ("Space"));
        if (relevant) out.rationale.add (r);
    }
    return out;
}
} // namespace omni::sig
