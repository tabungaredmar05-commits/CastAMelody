#include "PluginProcessor.h"
#include "CastAUI.h"
#include <set>
#include <tuple>

namespace
{
const juce::Colour orange { 0xffe59a6f }, grey { 0xff9aa7b2 };
const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

// Live pitch trace until a take is recorded, then draggable notes.
class NoteView : public juce::Component, private juce::Timer, private juce::ScrollBar::Listener
{
public:
    explicit NoteView (CastAMelodyProcessor& p) : processor (p)
    {
        for (auto* button : buttons())
            addAndMakeVisible (button);
        addAndMakeVisible (bar);
        bar.addListener (this);
        bar.setAutoHide (false);
        bar.setColour (juce::ScrollBar::thumbColourId, casta::colours::track);
        follow.setClickingTogglesState (true);
        follow.setToggleState (true, juce::dontSendNotification);
        follow.setColour (juce::TextButton::buttonOnColourId, orange);
        edit.setClickingTogglesState (true);
        edit.setToggleState (true, juce::dontSendNotification);
        edit.setColour (juce::TextButton::buttonOnColourId, orange);
        edit.onClick = [this] { selected.clear(); radius = 0; repaint(); };
        setWantsKeyboardFocus (true);
        undo.onClick    = [this]
        {
            if (history.empty() || std::get<0> (history.back()).size() != processor.take.notes.size()) return;
            std::tie (processor.take.notes, processor.take.draw, processor.take.removed) = history.back();
            history.pop_back();
            changed();
        };
        zoomIn.onClick  = [this] { zoom (0.7, (getWidth() + left) * 0.5f); };
        zoomOut.onClick = [this] { zoom (1.4, (getWidth() + left) * 0.5f); };
        showAll.onClick = [this]
        {
            firstSecond = 0.0;
            seconds = juce::jlimit (2.0, 180.0, duration() + 0.5);
            fit();
            repaint();
        };

        record.onClick = [this]
        {
            if (processor.recording) finish();
            else { processor.startRecording(); firstSecond = 0.0; }
            repaint();
        };
        snap.onClick  = [this] { remember(); const float amount = processor.state.getRawParameterValue ("amount")->load() / 100.0f; for (auto& n : processor.take.notes) n.offset = (snapped (n.pitch) - n.pitch) * amount; changed(); };
        reset.onClick = [this] { remember(); for (auto& n : processor.take.notes) n.offset = n.head = n.tail = 0.0f; std::fill (processor.take.draw.begin(), processor.take.draw.end(), 0.0f); processor.take.removed.clear(); changed(); };
        clear.onClick = [this]   // two clicks, so a take is not lost by accident
        {
            if (clear.getButtonText() == "Delete take") { clear.setButtonText ("Click to confirm"); confirmTicks = 90; return; }
            confirmTicks = 0; dragged = -1; history.clear(); selected.clear(); processor.clearTake(); repaint();
        };
        fit();
        startTimerHz (30);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6, 5);
        const auto all = buttons();
        for (int row = 0; row < 2; ++row)
        {
            auto line = area.removeFromTop (28);
            const int width = line.getWidth() / 5;
            for (int i = 0; i < 5 && row * 5 + i < 10; ++i)
                all[(size_t) (row * 5 + i)]->setBounds (line.removeFromLeft (width).reduced (3, 2));
        }
        bar.setBounds (getLocalBounds().removeFromBottom (18).withTrimmedLeft ((int) left).reduced (6, 2));
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (casta::colours::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        g.setFont (juce::FontOptions (12.0f));

        for (int n = (int) bottom; n < (int) bottom + span; ++n)
        {
            const bool black = juce::String (names[n % 12]).containsChar ('#');
            g.setColour (casta::colours::track.withAlpha (black ? 0.3f : 0.7f));
            g.drawHorizontalLine ((int) yOf ((float) n), left, (float) getWidth() - 8.0f);
            g.setColour (casta::colours::text);
            g.drawText (names[n % 12] + juce::String (n / 12 - 1), 6, (int) yOf ((float) n) - 7,
                        30, 14, juce::Justification::left);
        }

        g.reduceClipRegion ((int) left, top, getWidth() - (int) left - 6, getHeight() - top - 18);
        const auto& take = processor.take;

        if (processor.recording)
            message (g, "Recording. Play the part in Reaper, then stop.");
        else if (take.original.getNumSamples() == 0)
        {
            paintLive (g);
            if (processor.sungNote.load() <= 0.0f)
                message (g, "To edit notes: press Record take, then play in Reaper.");
        }
        else
        {
            for (const auto& n : take.notes)
            {
                const auto box = boxOf (n);
                g.setColour (orange.withAlpha (std::abs (n.offset) > 0.01f ? 1.0f : 0.55f));
                g.fillRoundedRectangle (box, 4.0f);
                if (box.getWidth() > 30.0f)
                {
                    const int midi = juce::roundToInt (n.pitch + n.offset);
                    g.setColour (casta::colours::background);
                    g.drawText (names[midi % 12] + juce::String (midi / 12 - 1), box.reduced (4.0f, 0.0f),
                                juce::Justification::left);
                }

            }

            juce::Path curve;   // the pitch as it will sound, continuous across notes
            std::vector<float> shift (take.pitch.size(), 0.0f);
            for (const auto& n : take.notes)
                for (int i = n.start / take.hop; i < juce::jmin ((int) shift.size(), n.end / take.hop + 1); ++i)
                    shift[(size_t) i] = take.shiftAt (n, i);
            int previous = -100;
            for (int i = 0; i < (int) take.pitch.size(); ++i)
            {
                if (take.pitch[(size_t) i] <= 0.0f) continue;
                const juce::Point<float> pt (xOf (i * take.hop), yOf (take.pitch[(size_t) i] + shift[(size_t) i]));
                if (i - previous <= 9) curve.lineTo (pt); else curve.startNewSubPath (pt);
                previous = i;
            }
            g.setColour (casta::colours::text);
            g.strokePath (curve, juce::PathStrokeType (1.5f));
            if (edit.getToggleState())
            {
                for (const auto& n : take.notes)
                    for (int i : pointsOf (n))
                    {
                        g.setColour (selected.count (i) ? juce::Colours::yellow : casta::colours::text);
                        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (pointAt (n, i)));
                    }
                g.setColour (casta::colours::text);
                g.drawRect (lasso, 1.0f);
                if (radius > 0)
                    g.drawText ("Soft reach: " + juce::String (radius * 10) + " ms", (int) left + 4, top + 2, 200, 16,
                                juce::Justification::left);
            }
            else
                for (const auto& n : take.notes)
                    for (bool atEnd : { false, true })
                        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (dotOf (n, atEnd)));

            const auto position = processor.playPosition.load();
            if (position >= 0)
            {
                g.setColour (casta::colours::text);
                g.fillRect (xOf ((double) (position - take.start)), (float) top, 1.5f, (float) getHeight());
            }
            g.setColour (grey);
            g.drawText (take.sampleRate == processor.getSampleRate()
                            ? edit.getToggleState() ? "Drag points. Shift adds. Drag empty space to box select. Scroll while dragging for soft edit."
                            : "Drag a note to retune it, or a dot to bend its end. Drag the background to move."
                            : "Sample rate changed: switch back or record again.",
                        (int) left + 4, getHeight() - 36, getWidth(), 16, juce::Justification::left);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragged = -1;
        end = -1;
        panSecond = firstSecond;
        panBottom = bottom;
        moving = false;
        lasso = {};
        if (processor.recording) return;
        if (edit.getToggleState()) { pointDown (e); return; }
        const auto& notes = processor.take.notes;
        float nearest = 9.0f;   // dots win over note bodies
        for (int i = 0; i < (int) notes.size(); ++i)
            for (bool atEnd : { false, true })
                if (const float d = dotOf (notes[(size_t) i], atEnd).getDistanceFrom (e.position); d < nearest)
                {
                    nearest = d;
                    dragged = i;
                    end = atEnd ? 1 : 0;
                    startOffset = atEnd ? notes[(size_t) i].tail : notes[(size_t) i].head;
                    remembered = false;
                }
        if (dragged >= 0) return;

        for (int i = 0; i < (int) notes.size(); ++i)
            if (boxOf (notes[(size_t) i]).expanded (3.0f, 3.0f).contains (e.position))
            {
                dragged = i;
                startOffset = notes[(size_t) i].offset;
                remembered = false;
            }
    }

    // Snaps to semitones; hold Shift to move freely.
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (edit.getToggleState() && ! e.mods.isMiddleButtonDown() && ! e.mods.isRightButtonDown())
        {
            pointDrag (e);
            return;
        }
        if (dragged < 0 || dragged >= (int) processor.take.notes.size())
        {
            // Background drag moves the view.
            follow.setToggleState (false, juce::dontSendNotification);
            firstSecond = juce::jmax (0.0, panSecond - e.getDistanceFromDragStartX() / (double) (getWidth() - left - 8) * seconds);
            bottom = juce::jlimit (24.0f, 84.0f, panBottom + (float) e.getDistanceFromDragStartY() / rowHeight());
            repaint();
            return;
        }
        if (end >= 0)
        {
            bendEnd (e);
            return;
        }
        auto& n = processor.take.notes[(size_t) dragged];
        float target = n.pitch + startOffset - (float) e.getDistanceFromDragStartY() / rowHeight();
        if (! e.mods.isShiftDown()) target = std::round (target);
        if (e.getDistanceFromDragStartY() != 0 && ! remembered) { remember(); remembered = true; }
        if (e.getDistanceFromDragStartY() != 0)
            n.offset = juce::jlimit (-12.0f, 12.0f, target - n.pitch);
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (edit.getToggleState())
        {
            if (moving && e.mouseWasDraggedSinceMouseDown()) processor.applyEdits();
            moving = false;
            lasso = {};
            repaint();
            return;
        }
        if (dragged >= 0 && e.mouseWasDraggedSinceMouseDown())
            processor.applyEdits();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        mouseDown (e);
        if (edit.getToggleState())   // removes the selected dots
        {
            if (moving) removeSelected();
            moving = false;
            return;
        }
        if (dragged < 0) return;
        remember();
        auto& n = processor.take.notes[(size_t) dragged];
        if (end == 0)      n.head = 0.0f;
        else if (end == 1) n.tail = 0.0f;
        else               n.offset = n.head = n.tail = 0.0f;
        changed();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (moving && e.mods.isLeftButtonDown())
        {
            radius = juce::jlimit (0, 200, radius + (w.deltaY > 0 ? 8 : -8));
            movePoints();
            return;
        }
        if (e.mods.isCommandDown())  zoom (w.deltaY > 0 ? 0.8 : 1.25, e.position.x);
        else if (e.mods.isAltDown()) bottom = juce::jlimit (24.0f, 84.0f, bottom + (w.deltaY > 0 ? 2.0f : -2.0f));
        else
        {
            follow.setToggleState (false, juce::dontSendNotification);
            firstSecond = juce::jmax (0.0, firstSecond - (w.deltaY + w.deltaX) * seconds * 0.3);
        }
        repaint();
    }

private:
    static constexpr int size = 180, span = 18, top = 66;
    const float left = 36.0f;

    float rowHeight() const      { return (float) (getHeight() - top - 40) / span; }
    float yOf (float n) const    { return (float) getHeight() - 40.0f - (n - bottom + 0.5f) * rowHeight(); }
    float xOf (double s) const
    {
        const double sr = processor.take.sampleRate > 0 ? processor.take.sampleRate : 44100.0;
        return left + (float) ((s / sr - firstSecond) / seconds * (getWidth() - left - 8));
    }
    juce::Rectangle<float> boxOf (const Take::Note& n) const
    {
        return { xOf (n.start), yOf (n.pitch + n.offset) - rowHeight() * 0.5f,
                 juce::jmax (3.0f, xOf (n.end) - xOf (n.start)), rowHeight() };
    }

    float snapped (float pitch) const
    {
        const int key = (int) processor.state.getRawParameterValue ("key")->load();
        const int scale = (int) processor.state.getRawParameterValue ("scale")->load();
        constexpr int masks[] { 0xfff, 0xab5, 0x5ad };
        float best = -100.0f;
        for (int n = (int) pitch - 3; n <= (int) pitch + 4; ++n)
            if (((masks[scale] >> ((n - key + 120) % 12)) & 1) && std::abs ((float) n - pitch) < std::abs (best - pitch))
                best = (float) n;
        return best;
    }

    // A selects all or nothing, Tab switches point editing, like Blender.
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::tabKey) { edit.triggerClick(); return true; }
        if (! edit.getToggleState() || key.getKeyCode() != 'A') return false;
        if (! selected.empty()) selected.clear();
        else for (const auto& n : processor.take.notes)
            for (int i : pointsOf (n)) selected.insert (i);
        repaint();
        return true;
    }

    // One point every 80 ms, plus both ends of the note.
    std::vector<int> pointsOf (const Take::Note& n) const
    {
        const auto& take = processor.take;
        const int first = take.edgeFrame (n, false), last = take.edgeFrame (n, true);
        std::vector<int> points { first };
        for (int i = first + 8; i < last - 3; i += 8)
            if (take.pitch[(size_t) i] > 0.0f && ! take.removed.count (i)) points.push_back (i);
        if (last > first) points.push_back (last);
        return points;
    }

    juce::Point<float> pointAt (const Take::Note& n, int i) const
    {
        const auto& take = processor.take;
        return { xOf (i * take.hop), yOf (take.pitch[(size_t) i] + take.shiftAt (n, i)) };
    }

    // Applies a weight per point to the line between points. Either scales values or adds to them.
    template <typename Weight>
    void spread (const Take::Note& n, std::vector<float>& values, Weight weight, bool scale, float amount = 0.0f) const
    {
        const auto points = pointsOf (n);
        const int hop = processor.take.hop;
        size_t k = 0;
        for (int i = n.start / hop; i < juce::jmin ((int) values.size(), n.end / hop); ++i)
        {
            while (k + 1 < points.size() && i >= points[k + 1]) ++k;
            const int a = points[k], b = points[juce::jmin (k + 1, points.size() - 1)];
            const float t = b > a ? juce::jlimit (0.0f, 1.0f, (float) (i - a) / (float) (b - a)) : 0.0f;
            const float w = weight (a) + t * (weight (b) - weight (a));
            auto& v = values[(size_t) i];
            v = scale ? v * w : juce::jlimit (-12.0f, 12.0f, v + amount * w);
        }
    }

    void pointDown (const juce::MouseEvent& e)
    {
        if (e.mods.isMiddleButtonDown() || e.mods.isRightButtonDown()) return;
        grabKeyboardFocus();
        int hit = -1;
        float nearest = 9.0f;
        for (const auto& n : processor.take.notes)
            for (int i : pointsOf (n))
                if (const float d = pointAt (n, i).getDistanceFrom (e.position); d < nearest) { nearest = d; hit = i; }

        if (hit < 0) { if (! e.mods.isShiftDown()) selected.clear(); }
        else if (e.mods.isShiftDown() && selected.count (hit)) selected.erase (hit);
        else
        {
            if (! e.mods.isShiftDown() && ! selected.count (hit)) selected.clear();
            selected.insert (hit);
            moving = true;
            remembered = false;
            moved = 0.0f;
            startDraw = processor.take.draw;
        }
        repaint();
    }

    void pointDrag (const juce::MouseEvent& e)
    {
        if (moving)
        {
            moved = -(float) e.getDistanceFromDragStartY() / rowHeight();
            if (moved != 0.0f && ! remembered) { remember(); remembered = true; }
            movePoints();
            return;
        }
        lasso = juce::Rectangle<float> (e.mouseDownPosition, e.position);
        if (! e.mods.isShiftDown()) selected.clear();
        for (const auto& n : processor.take.notes)
            for (int i : pointsOf (n))
                if (lasso.contains (pointAt (n, i))) selected.insert (i);
        repaint();
    }

    void movePoints()
    {
        auto values = startDraw;
        auto weight = [this] (int i)
        {
            if (selected.count (i)) return 1.0f;
            int away = 100000;
            for (int s : selected) away = juce::jmin (away, std::abs (s - i));
            if (away >= radius) return 0.0f;
            return 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) away / (float) radius);
        };
        for (const auto& n : processor.take.notes)
            spread (n, values, weight, false, moved);
        processor.take.draw = values;
        repaint();
    }

    // Deletes the selected dots and draws a straight line between the ones left.
    // The first and last dot of each note stay.
    void removeSelected()
    {
        auto& take = processor.take;
        bool any = false;
        for (const auto& n : take.notes)
        {
            const auto before = pointsOf (n);
            for (size_t k = 1; k + 1 < before.size(); ++k)
            {
                if (! selected.count (before[k])) continue;
                if (! any) remember();
                any = true;

                size_t from = k, to = k;   // nearest dots that are staying
                while (from > 1 && (selected.count (before[from - 1]) || take.removed.count (before[from - 1]))) --from;
                --from;
                while (to + 2 < before.size() && selected.count (before[to + 1])) ++to;
                ++to;

                const int a = before[from], b = before[to];
                const float ya = take.pitch[(size_t) a] + take.shiftAt (n, a);
                const float yb = take.pitch[(size_t) b] + take.shiftAt (n, b);
                for (int i = a + 1; i < b; ++i)
                    if (take.pitch[(size_t) i] > 0.0f)
                        take.draw[(size_t) i] += ya + (yb - ya) * (float) (i - a) / (float) (b - a)
                                                 - (take.pitch[(size_t) i] + take.shiftAt (n, i));
                for (size_t j = from + 1; j < to; ++j) take.removed.insert (before[j]);
                k = to - 1;
            }
        }
        if (! any) return;
        selected.clear();
        changed();
    }

    void changed() { processor.applyEdits(); repaint(); }

    std::array<juce::TextButton*, 10> buttons()
    {
        return { &record, &snap, &undo, &reset, &clear, &zoomOut, &zoomIn, &showAll, &follow, &edit };
    }

    double duration() const
    {
        const auto& take = processor.take;
        return take.sampleRate > 0 ? take.original.getNumSamples() / take.sampleRate : 0.0;
    }

    void zoom (double factor, float x)   // keeps the time under x in place
    {
        const double where = juce::jlimit (0.0, 1.0, (double) (x - left) / (getWidth() - left - 8));
        const double anchor = firstSecond + where * seconds;
        seconds = juce::jlimit (2.0, 180.0, seconds * factor);
        firstSecond = juce::jmax (0.0, anchor - where * seconds);
        repaint();
    }

    void remember()
    {
        history.push_back ({ processor.take.notes, processor.take.draw, processor.take.removed });
        if (history.size() > 100) history.erase (history.begin());
    }

    juce::Point<float> dotOf (const Take::Note& n, bool atEnd) const
    {
        const auto& take = processor.take;
        const int i = take.edgeFrame (n, atEnd);
        return { xOf (i * take.hop), yOf (take.pitch[(size_t) i] + take.shiftAt (n, i)) };
    }

    // Drags one end of a pitch line. Near the neighbouring note's dot it snaps to the same pitch.
    void bendEnd (const juce::MouseEvent& e)
    {
        if (e.getDistanceFromDragStartY() == 0) return;
        if (! remembered) { remember(); remembered = true; }

        auto& take = processor.take;
        auto& n = take.notes[(size_t) dragged];
        float wanted = startOffset - (float) e.getDistanceFromDragStartY() / rowHeight();

        const int other = dragged + (end == 1 ? 1 : -1);
        if (! e.mods.isShiftDown() && other >= 0 && other < (int) take.notes.size())
        {
            const auto& m = take.notes[(size_t) other];
            const int gap = end == 1 ? m.start - n.end : n.start - m.end;
            const int mine = take.edgeFrame (n, end == 1), theirs = take.edgeFrame (m, end == 0);
            const float meet = take.pitch[(size_t) theirs] + take.shiftAt (m, theirs)
                             - take.pitch[(size_t) mine] - n.offset;
            if (gap < take.sampleRate * 0.3 && std::abs (wanted - meet) < 0.7f)
                wanted = meet;
        }
        (end == 1 ? n.tail : n.head) = juce::jlimit (-12.0f, 12.0f, wanted);
        repaint();
    }

    void scrollBarMoved (juce::ScrollBar*, double newStart) override
    {
        follow.setToggleState (false, juce::dontSendNotification);
        firstSecond = newStart;
        repaint();
    }

    void fit()   // centre the view on the recorded notes
    {
        const auto& notes = processor.take.notes;
        if (notes.empty()) return;
        float total = 0.0f;
        for (const auto& n : notes) total += n.pitch;
        bottom = std::floor (total / (float) notes.size()) - span / 2;
        history.reserve (100);
    }

    void finish() { processor.stopRecording(); fit(); }

    void message (juce::Graphics& g, const char* text)
    {
        g.setColour (casta::colours::text);
        g.drawText (text, getLocalBounds(), juce::Justification::centred);
    }

    void paintLive (juce::Graphics& g)
    {
        auto plot = [&] (const std::array<float, size>& data, juce::Colour colour)
        {
            juce::Path path;
            bool drawing = false;
            for (int i = 0; i < size; ++i)
            {
                const float n = data[(size_t) ((head + i) % size)];
                if (n <= 0.0f) { drawing = false; continue; }
                const juce::Point<float> pt (left + (float) i * (getWidth() - left - 8) / size, yOf (n));
                if (drawing) path.lineTo (pt); else path.startNewSubPath (pt);
                drawing = true;
            }
            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (2.0f));
        };
        plot (sung, grey);
        plot (out, orange);
    }

    void timerCallback() override
    {
        if (processor.recordingEnded) finish();
        record.setButtonText (processor.recording ? "Stop" : "Record take");
        record.setEnabled (processor.recording || processor.take.original.getNumSamples() == 0);
        if (confirmTicks > 0) --confirmTicks;
        if (confirmTicks == 0) clear.setButtonText ("Delete take");
        sung[(size_t) head] = processor.sungNote.load();
        out[(size_t) head] = processor.outputNote.load();
        head = (head + 1) % size;

        // Keep the playhead on screen while following.
        const auto position = processor.playPosition.load();
        if (follow.getToggleState() && position >= 0 && processor.take.sampleRate > 0)
        {
            const double now = (double) (position - processor.take.start) / processor.take.sampleRate;
            if (now >= 0.0 && now <= duration() && (now < firstSecond || now > firstSecond + seconds * 0.9))
                firstSecond = juce::jmax (0.0, now - seconds * 0.1);
        }
        bar.setRangeLimits (0.0, juce::jmax (duration(), firstSecond + seconds), juce::dontSendNotification);
        bar.setCurrentRange (firstSecond, seconds, juce::dontSendNotification);
        repaint();
    }

    CastAMelodyProcessor& processor;
    juce::TextButton record { "Record take" }, snap { "Snap all" }, reset { "Reset notes" }, clear { "Delete take" },
                     undo { "Undo" }, zoomIn { "Zoom in" }, zoomOut { "Zoom out" }, showAll { "Show all" },
                     follow { "Follow playhead" }, edit { "Edit points" };
    juce::ScrollBar bar { false };
    std::vector<std::tuple<std::vector<Take::Note>, std::vector<float>, std::set<int>>> history;
    std::set<int> selected;               // frames of the selected points
    std::vector<float> startDraw;
    juce::Rectangle<float> lasso;
    bool moving = false;
    int radius = 0;                       // proportional editing reach, in frames
    float moved = 0.0f;
    double panSecond = 0.0;
    float panBottom = 48.0f;
    bool remembered = false;
    std::array<float, size> sung {}, out {};
    int head = 0, dragged = -1, end = -1, confirmTicks = 0;
    float bottom = 48.0f, startOffset = 0.0f;
    double firstSecond = 0.0, seconds = 8.0;
};

struct MelodyEditor : casta::Editor
{
    explicit MelodyEditor (CastAMelodyProcessor& p) : casta::Editor (p, p.state), view (p)
    {
        auto& s = addSection ("Correction", "bypass", orange);
        s.addChoice ("key");
        s.addChoice ("scale");
        s.addKnob ("speed", "Retune time (ms)");
        s.addKnob ("amount", "Amount (%)");
        setView (view, 780);
        finishLayout();
    }
    NoteView view;
};
}

juce::AudioProcessorEditor* CastAMelodyProcessor::createEditor() { return new MelodyEditor (*this); }
