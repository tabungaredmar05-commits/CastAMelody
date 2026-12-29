#include "PluginProcessor.h"
#include "CastAUI.h"

namespace
{
const juce::Colour orange { 0xffe59a6f }, grey { 0xff9aa7b2 };
const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

// Live pitch trace until a take is recorded, then draggable notes.
class NoteView : public juce::Component, private juce::Timer
{
public:
    explicit NoteView (CastAMelodyProcessor& p) : processor (p)
    {
        for (auto* b : { &record, &snap, &reset, &clear })
            addAndMakeVisible (b);

        record.onClick = [this]
        {
            if (processor.recording) finish();
            else { processor.startRecording(); firstSecond = 0.0; }
            repaint();
        };
        snap.onClick  = [this] { for (auto& n : processor.take.notes) n.offset = snapped (n.pitch) - n.pitch; changed(); };
        reset.onClick = [this] { for (auto& n : processor.take.notes) n.offset = 0.0f; changed(); };
        clear.onClick = [this]   // two clicks, so a take is not lost by accident
        {
            if (clear.getButtonText() == "Delete take") { clear.setButtonText ("Click to confirm"); confirmTicks = 90; return; }
            confirmTicks = 0; dragged = -1; processor.clearTake(); repaint();
        };
        fit();
        startTimerHz (30);
    }

    void resized() override
    {
        auto bar = getLocalBounds().removeFromTop (38).reduced (6, 5);
        for (auto* b : { &record, &snap, &reset, &clear })
            b->setBounds (bar.removeFromLeft (bar.getWidth() / (b == &record ? 4 : b == &snap ? 3 : b == &reset ? 2 : 1)).reduced (3, 0));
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

        g.reduceClipRegion ((int) left, 40, getWidth() - (int) left - 6, getHeight() - 44);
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

                juce::Path curve;   // the pitch movement, shifted with its note
                for (int i = n.start / take.hop; i < n.end / take.hop && i < (int) take.pitch.size(); ++i)
                {
                    const juce::Point<float> pt (xOf (i * take.hop), yOf (take.pitch[(size_t) i] + n.offset));
                    if (curve.isEmpty()) curve.startNewSubPath (pt); else curve.lineTo (pt);
                }
                g.setColour (casta::colours::text);
                g.strokePath (curve, juce::PathStrokeType (1.5f));
            }

            const auto position = processor.playPosition.load();
            if (position >= 0)
            {
                g.setColour (casta::colours::text);
                g.fillRect (xOf ((double) (position - take.start)), 40.0f, 1.5f, (float) getHeight());
            }
            g.setColour (grey);
            g.drawText (take.sampleRate == processor.getSampleRate()
                            ? "Drag notes up or down. Scroll to move in time, Ctrl+scroll to zoom."
                            : "Sample rate changed: switch back or record again.",
                        (int) left + 4, getHeight() - 20, getWidth(), 16, juce::Justification::left);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragged = -1;
        if (processor.recording) return;
        const auto& notes = processor.take.notes;
        for (int i = 0; i < (int) notes.size(); ++i)
            if (boxOf (notes[(size_t) i]).expanded (0.0f, 4.0f).contains (e.position))
            {
                dragged = i;
                startOffset = notes[(size_t) i].offset;
            }
    }

    // Snaps to semitones; hold Shift to move freely.
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragged < 0 || dragged >= (int) processor.take.notes.size()) return;
        auto& n = processor.take.notes[(size_t) dragged];
        float target = n.pitch + startOffset - (float) e.getDistanceFromDragStartY() / rowHeight();
        if (! e.mods.isShiftDown()) target = std::round (target);
        if (e.getDistanceFromDragStartY() != 0)
            n.offset = juce::jlimit (-12.0f, 12.0f, target - n.pitch);
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragged >= 0 && e.mouseWasDraggedSinceMouseDown()) processor.applyEdits();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        mouseDown (e);
        if (dragged >= 0) { processor.take.notes[(size_t) dragged].offset = 0.0f; changed(); }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())  seconds = juce::jlimit (2.0, 60.0, seconds * (w.deltaY > 0 ? 0.8 : 1.25));
        else if (e.mods.isAltDown()) bottom = juce::jlimit (24.0f, 72.0f, bottom + (w.deltaY > 0 ? 2.0f : -2.0f));
        else                         firstSecond = juce::jmax (0.0, firstSecond - w.deltaY * seconds * 0.3);
        repaint();
    }

private:
    static constexpr int size = 180, span = 24;
    const float left = 36.0f;

    float rowHeight() const      { return (float) (getHeight() - 64) / span; }
    float yOf (float n) const    { return (float) getHeight() - 22.0f - (n - bottom + 0.5f) * rowHeight(); }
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

    void changed() { processor.applyEdits(); repaint(); }

    void fit()   // centre the view on the recorded notes
    {
        const auto& notes = processor.take.notes;
        if (notes.empty()) return;
        float total = 0.0f;
        for (const auto& n : notes) total += n.pitch;
        bottom = std::floor (total / (float) notes.size()) - span / 2;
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
        repaint();
    }

    CastAMelodyProcessor& processor;
    juce::TextButton record { "Record take" }, snap { "Snap all" }, reset { "Reset notes" }, clear { "Delete take" };
    std::array<float, size> sung {}, out {};
    int head = 0, dragged = -1, confirmTicks = 0;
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
        setView (view, 620);
        finishLayout();
    }
    NoteView view;
};
}

juce::AudioProcessorEditor* CastAMelodyProcessor::createEditor() { return new MelodyEditor (*this); }
