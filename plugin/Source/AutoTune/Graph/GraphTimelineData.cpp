#include "GraphTimelineData.h"
#include "../DSP/AutoQuantizer.h"
#include <algorithm>
#include <cmath>

namespace omni::at
{
namespace
{
juce::String floatsToBase64 (const float* data, int count)
{
    juce::MemoryBlock mb (data, (size_t) count * sizeof (float));
    return mb.toBase64Encoding();
}
std::vector<float> base64ToFloats (const juce::String& s)
{
    juce::MemoryBlock mb;
    if (! mb.fromBase64Encoding (s)) return {};
    std::vector<float> v (mb.getSize() / sizeof (float));
    std::memcpy (v.data(), mb.getData(), v.size() * sizeof (float));
    return v;
}
} // namespace

GraphTimelineData::GraphTimelineData()
    : detected ((size_t) kMaxFrames, 0.0f), amplitude ((size_t) kMaxFrames, 0.0f) {}

void GraphTimelineData::addCapture (const CapturePoint& p)
{
    if (p.frame < 0 || p.frame >= kMaxFrames) return;
    const auto f = (size_t) p.frame;
    // several detector updates fall into one 5 ms frame: keep the voiced value, average amplitude
    detected[f] = p.midi > 0 ? p.midi : (detected[f] > 0 && amplitude[f] > p.amp ? detected[f] : 0.0f);
    amplitude[f] = juce::jmax (amplitude[f] * 0.5f, p.amp);
    if (capMax <= capMin) { capMin = p.frame; capMax = p.frame + 1; }
    else { capMin = juce::jmin (capMin, p.frame); capMax = juce::jmax (capMax, p.frame + 1); }
    ++version;
}

void GraphTimelineData::clearCapture()
{
    std::fill (detected.begin(), detected.end(), 0.0f);
    std::fill (amplitude.begin(), amplitude.end(), 0.0f);
    capMin = capMax = 0;
    ++version;
}

GraphTimelineData::Edits GraphTimelineData::snapshot() const { return edits; }

void GraphTimelineData::restore (const Edits& e)
{
    edits = e;
    ++version;
}

NoteObject* GraphTimelineData::findNote (int id)
{
    for (auto& n : edits.notes)
        if (n.id == id) return &n;
    return nullptr;
}

void GraphTimelineData::removeNotes (const juce::Array<int>& ids)
{
    edits.notes.erase (std::remove_if (edits.notes.begin(), edits.notes.end(), [&] (const NoteObject& n) { return ids.contains (n.id); }),
                       edits.notes.end());
    ++version;
}

void GraphTimelineData::sortNotes()
{
    std::sort (edits.notes.begin(), edits.notes.end(), [] (const NoteObject& a, const NoteObject& b) { return a.start < b.start; });
}

int GraphTimelineData::makeNotes (int key, int scale, const std::array<NoteState, 12>& pcStates)
{
    if (! hasCapture()) return 0;
    constexpr float kVoicedAmp = 0.004f;     // ~ -48 dBFS
    constexpr float kSplitSemis = 0.75f;     // pitch change that starts a new note
    constexpr int kSplitFrames = 6;          // ... sustained for 30 ms
    constexpr int kMinFrames = 12;           // notes shorter than 60 ms are dropped

    QuantizerSettings qs;
    qs.key = key;
    qs.scale = scale;
    qs.pitchClassStates = pcStates;

    // remove notes inside the captured range, keep the others
    edits.notes.erase (std::remove_if (edits.notes.begin(), edits.notes.end(),
                                       [&] (const NoteObject& n) { return n.end > capMin && n.start < capMax; }),
                       edits.notes.end());

    int created = 0;
    auto emit = [&] (int s, int e) {
        if (e - s < kMinFrames) return;
        std::vector<float> p;
        p.reserve ((size_t) (e - s));
        for (int f = s; f < e; ++f)
            if (detected[(size_t) f] > 0) p.push_back (detected[(size_t) f]);
        if ((int) p.size() < kMinFrames / 2) return;
        std::vector<float> sorted (p);
        std::nth_element (sorted.begin(), sorted.begin() + (long) sorted.size() / 2, sorted.end());
        const float median = sorted[sorted.size() / 2];

        // vibrato: residual against a 9-frame moving average -> depth from RMS, rate from zero crossings
        double sq = 0;
        int crossings = 0;
        float prev = 0;
        for (size_t i = 0; i < p.size(); ++i)
        {
            float avg = 0;
            int cnt = 0;
            for (size_t k = i >= 4 ? i - 4 : 0; k < std::min (p.size(), i + 5); ++k) { avg += p[k]; ++cnt; }
            const float res = p[i] - avg / (float) cnt;
            sq += (double) res * res;
            if (i > 0 && ((res > 0) != (prev > 0))) ++crossings;
            prev = res;
        }
        NoteObject n;
        n.id = edits.nextId++;
        n.start = s;
        n.end = e;
        n.sourceMidi = median;
        bool bypass = false;
        const int t = AutoQuantizer::nearestTarget (median, qs, bypass);
        n.targetMidi = (t >= 0 && ! bypass) ? (float) t : std::round (median);
        n.vibratoCents = (float) (std::sqrt (sq / (double) p.size()) * std::sqrt (2.0) * 100.0);
        n.vibratoHz = (float) (crossings / (2.0 * (e - s) * kFrameSeconds));
        edits.notes.push_back (n);
        ++created;
    };

    int noteStart = -1, deviating = 0;
    double sum = 0;
    int count = 0;
    for (int f = capMin; f <= capMax; ++f)
    {
        const bool voiced = f < capMax && detected[(size_t) f] > 0 && amplitude[(size_t) f] > kVoicedAmp;
        if (! voiced)
        {
            if (noteStart >= 0) emit (noteStart, f);
            noteStart = -1;
            deviating = 0;
            continue;
        }
        const float p = detected[(size_t) f];
        if (noteStart < 0) { noteStart = f; sum = p; count = 1; deviating = 0; continue; }
        const float mean = (float) (sum / count);
        if (std::abs (p - mean) > kSplitSemis)
        {
            if (++deviating >= kSplitFrames)
            {
                const int split = f - kSplitFrames + 1;
                emit (noteStart, split);
                noteStart = split;
                sum = 0; count = 0;
                for (int k = split; k <= f; ++k) { sum += detected[(size_t) k]; ++count; }
                deviating = 0;
            }
        }
        else
        {
            deviating = 0;
            sum += p;
            ++count;
        }
    }
    sortNotes();
    ++version;
    return created;
}

float GraphTimelineData::overrideAt (int f, float* retuneOut) const noexcept
{
    // curves have priority over notes; within each, later edits win
    for (auto it = edits.curves.rbegin(); it != edits.curves.rend(); ++it)
    {
        const auto& pts = it->points;
        if (pts.size() < 2 || f < pts.front().frame || f > pts.back().frame) continue;
        auto hi = std::lower_bound (pts.begin(), pts.end(), f, [] (const CurvePoint& a, int frame) { return a.frame < frame; });
        if (hi == pts.begin()) { if (retuneOut) *retuneOut = RenderedOverride::kExactCurve; return hi->midi; }
        const auto lo = hi - 1;
        const float t = hi->frame == lo->frame ? 0.0f : (float) (f - lo->frame) / (float) (hi->frame - lo->frame);
        if (retuneOut) *retuneOut = RenderedOverride::kExactCurve;
        return lo->midi + t * (hi->midi - lo->midi);
    }
    for (auto it = edits.notes.rbegin(); it != edits.notes.rend(); ++it)
        if (it->contains (f))
        {
            if (retuneOut) *retuneOut = it->retuneMs;
            return it->targetMidi;
        }
    return std::numeric_limits<float>::quiet_NaN();
}

void GraphTimelineData::render (RenderedOverride& out) const
{
    std::fill (out.target.begin(), out.target.end(), std::numeric_limits<float>::quiet_NaN());
    std::fill (out.retune.begin(), out.retune.end(), 0.0f);
    out.any = false;
    for (const auto& n : edits.notes)
        for (int f = juce::jmax (0, n.start); f < juce::jmin (kMaxFrames, n.end); ++f)
        {
            out.target[(size_t) f] = n.targetMidi;
            out.retune[(size_t) f] = n.retuneMs;
            out.any = true;
        }
    for (const auto& c : edits.curves)
    {
        if (c.points.size() < 2) continue;
        for (size_t i = 1; i < c.points.size(); ++i)
        {
            const auto& a = c.points[i - 1];
            const auto& b = c.points[i];
            for (int f = juce::jmax (0, a.frame); f <= juce::jmin (kMaxFrames - 1, b.frame); ++f)
            {
                const float t = b.frame == a.frame ? 0.0f : (float) (f - a.frame) / (float) (b.frame - a.frame);
                out.target[(size_t) f] = a.midi + t * (b.midi - a.midi);
                out.retune[(size_t) f] = RenderedOverride::kExactCurve;
                out.any = true;
            }
        }
    }
}

juce::ValueTree GraphTimelineData::toValueTree() const
{
    juce::ValueTree t ("AutoTuneGraph");
    t.setProperty ("version", 1, nullptr);
    t.setProperty ("nextId", edits.nextId, nullptr);
    t.setProperty ("capMin", capMin, nullptr);
    t.setProperty ("capMax", capMax, nullptr);
    if (hasCapture())
    {
        t.setProperty ("detected", floatsToBase64 (detected.data() + capMin, capMax - capMin), nullptr);
        t.setProperty ("amplitude", floatsToBase64 (amplitude.data() + capMin, capMax - capMin), nullptr);
    }
    // notes: 8 floats each, packed as one base64 blob
    std::vector<float> nb;
    for (const auto& n : edits.notes)
        nb.insert (nb.end(), { (float) n.id, (float) n.start, (float) n.end, n.targetMidi, n.sourceMidi, n.vibratoCents, n.vibratoHz, n.retuneMs });
    t.setProperty ("notes", floatsToBase64 (nb.data(), (int) nb.size()), nullptr);
    for (const auto& c : edits.curves)
    {
        juce::ValueTree ct ("Curve");
        ct.setProperty ("id", c.id, nullptr);
        ct.setProperty ("line", c.isLine, nullptr);
        std::vector<float> pb;
        for (const auto& p : c.points) pb.insert (pb.end(), { (float) p.frame, p.midi });
        ct.setProperty ("points", floatsToBase64 (pb.data(), (int) pb.size()), nullptr);
        t.appendChild (ct, nullptr);
    }
    return t;
}

void GraphTimelineData::fromValueTree (const juce::ValueTree& t)
{
    clearCapture();
    edits = {};
    if (! t.hasType ("AutoTuneGraph")) return;
    edits.nextId = t.getProperty ("nextId", 1);
    const int lo = juce::jlimit (0, kMaxFrames, (int) t.getProperty ("capMin", 0));
    const int hi = juce::jlimit (lo, kMaxFrames, (int) t.getProperty ("capMax", 0));
    const auto det = base64ToFloats (t.getProperty ("detected").toString());
    const auto amp = base64ToFloats (t.getProperty ("amplitude").toString());
    for (int f = lo; f < hi && (size_t) (f - lo) < det.size(); ++f)
    {
        detected[(size_t) f] = det[(size_t) (f - lo)];
        amplitude[(size_t) f] = (size_t) (f - lo) < amp.size() ? amp[(size_t) (f - lo)] : 0.0f;
    }
    capMin = lo;
    capMax = det.empty() ? lo : hi;
    const auto nb = base64ToFloats (t.getProperty ("notes").toString());
    for (size_t i = 0; i + 8 <= nb.size(); i += 8)
    {
        NoteObject n;
        n.id = (int) nb[i]; n.start = (int) nb[i + 1]; n.end = (int) nb[i + 2]; n.targetMidi = nb[i + 3];
        n.sourceMidi = nb[i + 4]; n.vibratoCents = nb[i + 5]; n.vibratoHz = nb[i + 6]; n.retuneMs = nb[i + 7];
        edits.notes.push_back (n);
    }
    for (const auto& ct : t)
    {
        if (! ct.hasType ("Curve")) continue;
        PitchCurve c;
        c.id = ct.getProperty ("id", 0);
        c.isLine = ct.getProperty ("line", false);
        const auto pb = base64ToFloats (ct.getProperty ("points").toString());
        for (size_t i = 0; i + 2 <= pb.size(); i += 2) c.points.push_back ({ (int) pb[i], pb[i + 1] });
        edits.curves.push_back (std::move (c));
    }
    ++version;
}
} // namespace omni::at
