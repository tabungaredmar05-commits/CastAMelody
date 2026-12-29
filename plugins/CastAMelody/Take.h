#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <set>

// A recorded take, the notes found in it, and the retuned copy that gets played.
struct Take
{
    // Samples, MIDI note, semitones. head and tail bend the two ends of the note.
    struct Note { int start, end; float pitch, offset, head = 0.0f, tail = 0.0f; };

    juce::AudioBuffer<float> original, rendered;
    std::vector<Note> notes;
    std::vector<float> pitch;   // one value per hop, 0 = unvoiced
    std::vector<float> voiced;  // 1 where the take has a clear pitch (not a breath or consonant)
    std::vector<float> draw;    // hand edits to the pitch line, semitones per hop
    std::set<int> removed;      // frames whose dots were deleted
    double sampleRate = 0.0;
    juce::int64 start = 0;      // position on the project timeline
    int hop = 1;

    // Total retuning of a note at one analysis frame.
    float shiftAt (const Note&, int frame) const;
    // First or last voiced frame of a note.
    int edgeFrame (const Note&, bool atEnd) const;

    void analyse();
    void render();
};

// YIN: returns the period in samples of the frame, or 0 if it has no clear pitch.
double detectPeriod (const std::vector<float>& frame, std::vector<float>& diff, int minLag);
