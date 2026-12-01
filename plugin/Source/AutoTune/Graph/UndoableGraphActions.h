#pragma once
#include <juce_data_structures/juce_data_structures.h>
#include "GraphTimelineData.h"
#include <functional>

namespace omni::at
{
/** Undoable Graph Mode edit: stores the edit set before and after the change. Every tool (move/trim
    notes, draw notes/lines/curves, delete, Make Notes, clear) goes through this one action type, so undo
    and redo are exact and cheap to reason about. */
class GraphEditAction : public juce::UndoableAction
{
public:
    GraphEditAction (GraphTimelineData& d, GraphTimelineData::Edits beforeEdit, GraphTimelineData::Edits afterEdit,
                     std::function<void()> onChange)
        : data (d), before (std::move (beforeEdit)), after (std::move (afterEdit)), changed (std::move (onChange)) {}

    bool perform() override { apply (after); return true; }
    bool undo() override { apply (before); return true; }
    int getSizeInUnits() override
    {
        return (int) ((before.notes.size() + after.notes.size()) * sizeof (NoteObject)
                      + (before.curves.size() + after.curves.size()) * 64) + 1;
    }

private:
    void apply (const GraphTimelineData::Edits& e)
    {
        {
            const juce::ScopedLock sl (data.lock);
            data.restore (e);
        }
        if (changed) changed();
    }

    GraphTimelineData& data;
    GraphTimelineData::Edits before, after;
    std::function<void()> changed;
};

/** Convenience wrapper used by the editor and processor. */
struct GraphEdits
{
    /** Runs `edit` on the data and records it as one undo step named `name`. */
    static void perform (juce::UndoManager& um, GraphTimelineData& d, const juce::String& name,
                         const std::function<void (GraphTimelineData&)>& edit, std::function<void()> onChange)
    {
        GraphTimelineData::Edits before, after;
        {
            const juce::ScopedLock sl (d.lock);
            before = d.snapshot();
            edit (d);
            after = d.snapshot();
            d.restore (before);
        }
        um.beginNewTransaction (name);
        um.perform (new GraphEditAction (d, std::move (before), std::move (after), std::move (onChange)), name);
    }

    /** For continuous gestures: the data was already edited live; record before -> current. */
    static void commit (juce::UndoManager& um, GraphTimelineData& d, const juce::String& name,
                        GraphTimelineData::Edits before, std::function<void()> onChange)
    {
        GraphTimelineData::Edits after;
        {
            const juce::ScopedLock sl (d.lock);
            after = d.snapshot();
        }
        um.beginNewTransaction (name);
        um.perform (new GraphEditAction (d, std::move (before), std::move (after), std::move (onChange)), name);
    }
};
} // namespace omni::at
