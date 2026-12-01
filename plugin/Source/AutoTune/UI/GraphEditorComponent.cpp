#include "GraphEditorComponent.h"
#include "../DSP/AutoQuantizer.h"
#include "../Graph/UndoableGraphActions.h"

namespace omni::at
{
namespace
{
const char* kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
bool isBlack (int midi) { const int pc = ((midi % 12) + 12) % 12; return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
} // namespace

GraphEditorComponent::GraphEditorComponent (OmniVoiceProcessor& p) : proc (p), data (p.getGraph())
{
    setWantsKeyboardFocus (true);
    startTimerHz (30);
}

float GraphEditorComponent::xOf (double s) const noexcept
{
    const auto a = plotArea();
    return a.getX() + (float) ((s - viewStart) / viewSeconds) * a.getWidth();
}
double GraphEditorComponent::secondsAt (float x) const noexcept
{
    const auto a = plotArea();
    return viewStart + (double) ((x - a.getX()) / a.getWidth()) * viewSeconds;
}
float GraphEditorComponent::yOf (float midi) const noexcept { return (midiTop - midi) / semis * (float) getHeight(); }
float GraphEditorComponent::midiAt (float y) const noexcept { return midiTop - y / (float) getHeight() * semis; }

juce::Rectangle<float> GraphEditorComponent::noteRect (const NoteObject& n) const
{
    const float x0 = xOf (n.start * kFrameSeconds), x1 = xOf (n.end * kFrameSeconds);
    const float h = (float) getHeight() / semis;
    return { x0, yOf (n.targetMidi) - h / 2, juce::jmax (2.0f, x1 - x0), h };
}

int GraphEditorComponent::hitNote (juce::Point<float> p, int& edge) const
{
    for (auto it = data.notes().rbegin(); it != data.notes().rend(); ++it)
    {
        const auto r = noteRect (*it).expanded (0, 2);
        if (! r.contains (p)) continue;
        edge = p.x < r.getX() + 6 ? -1 : (p.x > r.getRight() - 6 ? 1 : 0);
        return it->id;
    }
    edge = 0;
    return -1;
}

void GraphEditorComponent::zoomTime (float f)
{
    const double centre = viewStart + viewSeconds / 2;
    viewSeconds = juce::jlimit (0.5, 600.0, viewSeconds * f);
    viewStart = juce::jmax (0.0, centre - viewSeconds / 2);
    repaint();
}
void GraphEditorComponent::zoomPitch (float f)
{
    const float centre = midiTop - semis / 2;
    semis = juce::jlimit (6.0f, 78.0f, semis * f);
    midiTop = juce::jlimit (30.0f + semis, 108.0f, centre + semis / 2);
    repaint();
}

void GraphEditorComponent::showCaptured()
{
    if (! data.hasCapture()) return;
    viewStart = juce::jmax (0.0, data.capturedStart() * kFrameSeconds - 0.25);
    viewSeconds = juce::jlimit (1.0, 600.0, (data.capturedEnd() - data.capturedStart()) * kFrameSeconds + 0.5);
    float lo = 127, hi = 0;
    for (int f = data.capturedStart(); f < data.capturedEnd(); ++f)
        if (const float m = data.detectedAt (f); m > 0) { lo = juce::jmin (lo, m); hi = juce::jmax (hi, m); }
    for (const auto& n : data.notes()) { lo = juce::jmin (lo, n.targetMidi); hi = juce::jmax (hi, n.targetMidi); }
    for (const auto& c : data.curves())
        for (const auto& pt : c.points) { lo = juce::jmin (lo, pt.midi); hi = juce::jmax (hi, pt.midi); }
    if (hi > lo)
    {
        semis = juce::jlimit (12.0f, 78.0f, hi - lo + 8.0f);
        midiTop = juce::jmin (108.0f, (hi + lo) / 2.0f + semis / 2.0f);
    }
    repaint();
}

void GraphEditorComponent::changed()
{
    proc.graphEdited();
    repaint();
}

void GraphEditorComponent::deleteSelection()
{
    if (selection.empty()) return;
    juce::Array<int> ids;
    for (int id : selection) ids.add (id);
    GraphEdits::perform (proc.getGraphUndo(), data, "Delete notes", [ids] (GraphTimelineData& d) { d.removeNotes (ids); }, [this] { proc.graphEdited(); });
    selection.clear();
    repaint();
}

void GraphEditorComponent::timerCallback()
{
    const auto& tl = proc.getTimeline();
    const double pos = tl.positionSeconds.load();
    if (follow && tl.isPlaying.load() && (pos < viewStart || pos > viewStart + viewSeconds * 0.92))
        viewStart = juce::jmax (0.0, pos - viewSeconds * 0.08); // page-turn follow
    if (tl.isPlaying.load() || data.getVersion() != lastVersion) { lastVersion = data.getVersion(); repaint(); }
}

void GraphEditorComponent::paint (juce::Graphics& g)
{
    const juce::ScopedLock sl (data.lock);
    const auto area = plotArea();
    g.fillAll (juce::Colour (0xff0f1217));

    // ---- scale-highlighted lanes + piano gutter ----
    const auto& s = proc.apvts;
    const int key = (int) s.getRawParameterValue ("tune_key")->load();
    const auto mask = Scales::mask ((int) s.getRawParameterValue ("tune_scale")->load());
    const float laneH = (float) getHeight() / semis;
    for (int n = (int) std::floor (midiTop - semis) - 1; n <= (int) std::ceil (midiTop) + 1; ++n)
    {
        const float y = yOf ((float) n) - laneH / 2;
        const bool inScale = (mask >> (((n - key) % 12 + 12) % 12)) & 1u;
        g.setColour (inScale ? juce::Colour (0xff161b23) : juce::Colour (0xff11141a));
        g.fillRect (area.getX(), y, area.getWidth(), laneH);
        g.setColour (juce::Colour (0xff1d222b));
        g.drawHorizontalLine ((int) (y + laneH), area.getX(), area.getRight());
        // gutter key
        g.setColour (isBlack (n) ? juce::Colour (0xff1b1f27) : juce::Colour (inScale ? 0xffd9dee6 : 0xff8d95a3));
        g.fillRect (0.0f, y + 0.5f, (float) kGutter - 4, laneH - 1.0f);
        if (n % 12 == 0 || laneH > 13)
        {
            g.setColour (isBlack (n) ? Colours::dim : juce::Colours::black.withAlpha (0.75f));
            g.setFont (juce::Font (juce::FontOptions (juce::jmin (11.0f, laneH * 0.8f), n % 12 == 0 ? juce::Font::bold : juce::Font::plain)));
            g.drawText (juce::String (kNames[((n % 12) + 12) % 12]) + juce::String (n / 12 - 1), juce::Rectangle<float> (2, y, (float) kGutter - 8, laneH), juce::Justification::centredRight);
        }
    }

    // ---- time grid: bars from the host tempo (4/4), else seconds ----
    const double bpm = proc.getTimeline().tempo.load();
    const double bar = bpm > 0 ? 240.0 / bpm : 1.0;
    const double step = viewSeconds / bar > 40 ? bar * 4 : bar;
    for (double t = std::floor (viewStart / step) * step; t < viewStart + viewSeconds; t += step)
    {
        const float x = xOf (t);
        if (x < area.getX()) continue;
        g.setColour (juce::Colour (0xff262c37));
        g.drawVerticalLine ((int) x, 0.0f, (float) getHeight());
        g.setColour (Colours::dim);
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (juce::String (juce::roundToInt (t / bar) + 1), juce::Rectangle<float> (x + 3, 2, 40, 12), juce::Justification::left);
    }

    const int f0 = juce::jmax (0, (int) (viewStart / kFrameSeconds));
    const int f1 = juce::jmin (kMaxFrames - 1, (int) ((viewStart + viewSeconds) / kFrameSeconds) + 1);
    const int stride = juce::jmax (1, (f1 - f0) / juce::jmax (1, (int) area.getWidth()));

    // ---- Note Objects (with detected vibrato drawn inside) ----
    for (const auto& n : data.notes())
    {
        if (n.end < f0 || n.start > f1) continue;
        const auto r = noteRect (n);
        const bool sel = selection.count (n.id) > 0;
        g.setColour (Colours::blue.withAlpha (sel ? 0.45f : 0.25f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (sel ? juce::Colours::white : Colours::blue);
        g.drawRoundedRectangle (r, 4.0f, sel ? 1.6f : 1.0f);
        if (n.vibratoCents > 3 && n.vibratoHz > 0.5f && r.getWidth() > 20)
        {
            juce::Path wave;
            bool first = true;
            const float amp = juce::jmin (r.getHeight() * 0.4f, n.vibratoCents / 100.0f * laneH);
            for (float x = r.getX(); x <= r.getRight(); x += 1.5f)
            {
                const double t = secondsAt (x) - n.start * kFrameSeconds;
                const float y = r.getCentreY() - amp * (float) std::sin (juce::MathConstants<double>::twoPi * n.vibratoHz * t);
                if (first) wave.startNewSubPath (x, y); else wave.lineTo (x, y);
                first = false;
            }
            g.setColour (Colours::blue.brighter (0.4f).withAlpha (0.7f));
            g.strokePath (wave, juce::PathStrokeType (1.0f));
        }
        if (r.getWidth() > 34)
        {
            const int cents = juce::roundToInt ((n.targetMidi - std::round (n.targetMidi)) * 100);
            const int nn = (int) std::round (n.targetMidi);
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.setFont (juce::Font (juce::FontOptions (juce::jmin (11.0f, laneH * 0.75f), juce::Font::bold)));
            g.drawText (juce::String (kNames[((nn % 12) + 12) % 12]) + juce::String (nn / 12 - 1) + (cents != 0 ? juce::String::formatted (" %+dc", cents) : ""),
                        r.reduced (4, 0), juce::Justification::centredLeft);
        }
    }

    // ---- detected (orange) and output (cyan) pitch ----
    auto trace = [&] (bool output, juce::Colour c, float width) {
        juce::Path path;
        bool pen = false;
        for (int f = f0; f <= f1; f += stride)
        {
            const float det = data.detectedAt (f);
            float m = det;
            if (output)
            {
                const float o = data.overrideAt (f);
                m = std::isnan (o) ? det : (det > 0 ? o : 0.0f);
            }
            if (m <= 0) { pen = false; continue; }
            const float x = xOf (f * kFrameSeconds), y = yOf (m);
            if (! pen) path.startNewSubPath (x, y); else path.lineTo (x, y);
            pen = true;
        }
        g.setColour (c.withAlpha (0.3f));
        g.strokePath (path, juce::PathStrokeType (width * 2.5f));
        g.setColour (c);
        g.strokePath (path, juce::PathStrokeType (width));
    };
    trace (false, Colours::orange, 1.4f);
    trace (true, Colours::cyan, 2.0f);

    // drawn curves (exact) + their points
    for (const auto& c : data.curves())
    {
        juce::Path p;
        for (size_t i = 0; i < c.points.size(); ++i)
        {
            const float x = xOf (c.points[i].frame * kFrameSeconds), y = yOf (c.points[i].midi);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (Colours::cyan.brighter (0.3f));
        g.strokePath (p, juce::PathStrokeType (2.2f));
        if (c.isLine)
            for (const auto& pt : c.points) g.fillEllipse (xOf (pt.frame * kFrameSeconds) - 3, yOf (pt.midi) - 3, 6, 6);
    }

    // in-progress gesture previews
    if (gestureActive && tool == Tool::Curve && stroke.size() > 1)
    {
        juce::Path p;
        for (size_t i = 0; i < stroke.size(); ++i)
        {
            const float x = xOf (stroke[i].frame * kFrameSeconds), y = yOf (stroke[i].midi);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (juce::Colours::white);
        g.strokePath (p, juce::PathStrokeType (1.6f));
    }
    if (gestureActive && (tool == Tool::Line || tool == Tool::Note))
    {
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        if (tool == Tool::Line) g.drawLine ({ downPos, lineEnd }, 1.6f);
        else
        {
            const float m = std::round (midiAt (downPos.y));
            g.drawRect (juce::Rectangle<float> (juce::jmin (downPos.x, lineEnd.x), yOf (m) - laneH / 2, std::abs (lineEnd.x - downPos.x), laneH), 1.4f);
        }
    }

    // ---- playhead ----
    const float px = xOf (proc.getTimeline().positionSeconds.load());
    if (px >= area.getX() && px <= area.getRight())
    {
        g.setColour (proc.isTrackingPitch() ? Colours::red : juce::Colours::white.withAlpha (0.85f));
        g.drawVerticalLine ((int) px, 0.0f, (float) getHeight());
    }
    if (! data.hasCapture() && data.notes().empty())
    {
        g.setColour (Colours::dim);
        g.setFont (juce::Font (juce::FontOptions (15.0f)));
        g.drawText ("Arm TRACK PITCH and play the vocal in your DAW, then press MAKE NOTES", area, juce::Justification::centred);
    }
}

void GraphEditorComponent::mouseMove (const juce::MouseEvent& e)
{
    if (tool != Tool::Select) return;
    int edge = 0;
    const int id = hitNote (e.position, edge);
    setMouseCursor (id < 0 ? juce::MouseCursor::NormalCursor : (edge != 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor));
}

void GraphEditorComponent::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    if (e.position.x < kGutter) return;
    downPos = lineEnd = e.position;
    {
        const juce::ScopedLock sl (data.lock);
        gestureBefore = data.snapshot();
    }
    gestureActive = true;
    stroke.clear();

    if (tool == Tool::Select)
    {
        int edge = 0;
        dragNote = hitNote (e.position, edge);
        dragEdge = edge;
        if (dragNote < 0) { if (! e.mods.isShiftDown()) selection.clear(); gestureActive = false; repaint(); return; }
        if (! e.mods.isShiftDown() && selection.count (dragNote) == 0) selection.clear();
        selection.insert (dragNote);
        dragOriginals.clear();
        for (const auto& n : data.notes()) if (selection.count (n.id)) dragOriginals.push_back (n);
        dragStartMidi = midiAt (e.position.y);
    }
    else if (tool == Tool::Curve)
        stroke.push_back ({ frameAt (e.position.x), midiAt (e.position.y) });
    repaint();
}

void GraphEditorComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (! gestureActive) return;
    lineEnd = e.position;
    if (tool == Tool::Select && dragNote >= 0)
    {
        const juce::ScopedLock sl (data.lock);
        const float rawDelta = midiAt (e.position.y) - dragStartMidi;
        const float delta = e.mods.isShiftDown() ? rawDelta : std::round (rawDelta); // Shift: free cents fine-tune
        const int frameDelta = frameAt (e.position.x) - frameAt (downPos.x);
        for (const auto& orig : dragOriginals)
            if (auto* n = data.findNote (orig.id))
            {
                if (dragEdge == 0) n->targetMidi = juce::jlimit (24.0f, 108.0f, orig.targetMidi + delta);
                else if (dragEdge < 0) n->start = juce::jlimit (0, orig.end - 2, orig.start + frameDelta);
                else n->end = juce::jlimit (orig.start + 2, kMaxFrames, orig.end + frameDelta);
            }
        data.touch();
        changed(); // live audition while dragging
    }
    else if (tool == Tool::Curve)
    {
        const int f = frameAt (e.position.x);
        if (stroke.empty() || f != stroke.back().frame) stroke.push_back ({ f, midiAt (e.position.y) });
    }
    repaint();
}

void GraphEditorComponent::mouseUp (const juce::MouseEvent& e)
{
    if (! gestureActive) return;
    gestureActive = false;
    auto& um = proc.getGraphUndo();
    auto onChange = [this] { proc.graphEdited(); };

    if (tool == Tool::Select && dragNote >= 0)
    {
        if (e.getDistanceFromDragStart() > 2) GraphEdits::commit (um, data, dragEdge == 0 ? "Move note" : "Trim note", gestureBefore, onChange);
    }
    else if (tool == Tool::Line && e.getDistanceFromDragStart() > 3)
    {
        int fa = frameAt (downPos.x), fb = frameAt (e.position.x);
        float ma = midiAt (downPos.y), mb = midiAt (e.position.y);
        if (fb < fa) { std::swap (fa, fb); std::swap (ma, mb); }
        GraphEdits::perform (um, data, "Draw line", [=] (GraphTimelineData& d) {
            PitchCurve c;
            c.id = d.allocateId();
            c.isLine = true;
            c.points = { { juce::jmax (0, fa), ma }, { juce::jmax (fa + 1, fb), mb } };
            d.curves().push_back (c);
            d.touch();
        }, onChange);
    }
    else if (tool == Tool::Curve && stroke.size() > 2)
    {
        auto pts = stroke;
        std::sort (pts.begin(), pts.end(), [] (const CurvePoint& a, const CurvePoint& b) { return a.frame < b.frame; });
        pts.erase (std::unique (pts.begin(), pts.end(), [] (const CurvePoint& a, const CurvePoint& b) { return a.frame == b.frame; }), pts.end());
        GraphEdits::perform (um, data, "Draw curve", [pts] (GraphTimelineData& d) {
            PitchCurve c;
            c.id = d.allocateId();
            c.points = pts;
            d.curves().push_back (c);
            d.touch();
        }, onChange);
    }
    else if (tool == Tool::Note && std::abs (e.position.x - downPos.x) > 4)
    {
        const int fa = juce::jmax (0, frameAt (juce::jmin (downPos.x, e.position.x)));
        const int fb = frameAt (juce::jmax (downPos.x, e.position.x));
        const float m = std::round (midiAt (downPos.y));
        GraphEdits::perform (um, data, "Draw note", [=] (GraphTimelineData& d) {
            NoteObject n;
            n.id = d.allocateId();
            n.start = fa;
            n.end = juce::jmax (fa + 2, fb);
            n.targetMidi = n.sourceMidi = m;
            d.notes().push_back (n);
            d.sortNotes();
            d.touch();
        }, onChange);
    }
    stroke.clear();
    dragNote = -1;
    repaint();
}

void GraphEditorComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) { zoomTime (w.deltaY > 0 ? 0.8f : 1.25f); return; }
    if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
    {
        const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        viewStart = juce::jmax (0.0, viewStart - d * viewSeconds * 0.25);
        follow = false;
    }
    else
        midiTop = juce::jlimit (30.0f + semis, 108.0f, midiTop + w.deltaY * semis * 0.25f);
    repaint();
}

bool GraphEditorComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { deleteSelection(); return true; }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) { proc.getGraphUndo().undo(); proc.graphEdited(); repaint(); return true; }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)
        || k == juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)) { proc.getGraphUndo().redo(); proc.graphEdited(); repaint(); return true; }
    return false;
}
} // namespace omni::at
