#pragma once
#include <juce_data_structures/juce_data_structures.h>
#include "GraphRenderBuffer.h"
#include "TimelineTracker.h"
#include "../State/AutoTuneParameters.h"
#include <vector>

namespace omni::at
{
/** A discrete, editable note on the Graph Mode timeline. */
struct NoteObject
{
    int id = 0;
    int start = 0, end = 0;          // frames [start, end)
    float targetMidi = 60.0f;        // corrected pitch (fractional = cents fine-tune)
    float sourceMidi = 60.0f;        // average detected pitch
    float vibratoCents = 0.0f;       // detected vibrato depth (peak, cents)
    float vibratoHz = 0.0f;          // detected vibrato rate
    float retuneMs = RenderedOverride::kUseGlobalRetune; // per-note retune; kUseGlobalRetune = Graph Retune Speed

    bool contains (int f) const noexcept { return f >= start && f < end; }
};

struct CurvePoint
{
    int frame = 0;
    float midi = 0.0f;
};

/** A drawn pitch curve (Line tool: 2 points, Curve/Pencil tool: dense points). Output follows it exactly. */
struct PitchCurve
{
    int id = 0;
    bool isLine = false;
    std::vector<CurvePoint> points; // sorted by frame
    int startFrame() const noexcept { return points.empty() ? 0 : points.front().frame; }
    int endFrame() const noexcept { return points.empty() ? 0 : points.back().frame; }
};

/** Graph Mode document: captured pitch/amplitude contour + user edits. Owned by the processor and used on
    the message thread; `lock` serialises edits against state save/restore (never taken by processBlock). */
class GraphTimelineData
{
public:
    GraphTimelineData();

    /** Everything an undo step needs to restore (the captured contour is not undoable). */
    struct Edits
    {
        std::vector<NoteObject> notes;
        std::vector<PitchCurve> curves;
        int nextId = 1;
    };

    // ---- capture (Track Pitch) ----
    void addCapture (const CapturePoint& p);
    void clearCapture();
    int capturedStart() const noexcept { return capMin; }
    int capturedEnd() const noexcept { return capMax; }
    bool hasCapture() const noexcept { return capMax > capMin; }
    float detectedAt (int f) const noexcept { return (f >= 0 && f < kMaxFrames) ? detected[(size_t) f] : 0.0f; }
    float amplitudeAt (int f) const noexcept { return (f >= 0 && f < kMaxFrames) ? amplitude[(size_t) f] : 0.0f; }

    // ---- edits ----
    Edits snapshot() const;
    void restore (const Edits& e);
    std::vector<NoteObject>& notes() noexcept { return edits.notes; }
    const std::vector<NoteObject>& notes() const noexcept { return edits.notes; }
    std::vector<PitchCurve>& curves() noexcept { return edits.curves; }
    const std::vector<PitchCurve>& curves() const noexcept { return edits.curves; }
    int allocateId() noexcept { return edits.nextId++; }
    NoteObject* findNote (int id);
    void removeNotes (const juce::Array<int>& ids);
    void sortNotes();
    void touch() noexcept { ++version; } // call after direct edits
    uint32_t getVersion() const noexcept { return version; }

    /** Segments the captured contour into notes snapped to key/scale (replaces notes in the captured range). */
    int makeNotes (int key, int scale, const std::array<NoteState, 12>& pitchClassStates);

    /** Output pitch of the edits at frame f (NaN = none); used by the renderer and the editor display. */
    float overrideAt (int f, float* retuneOut = nullptr) const noexcept;
    void render (RenderedOverride& out) const;

    // ---- persistence (base64 binary blobs inside a ValueTree) ----
    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree& t);

    juce::CriticalSection lock;

private:
    std::vector<float> detected, amplitude;
    int capMin = 0, capMax = 0;
    Edits edits;
    uint32_t version = 1;
};
} // namespace omni::at
