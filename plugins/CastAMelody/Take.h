#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

// A recorded take, the notes found in it, and the retuned copy that gets played.
struct Take
{
    struct Note { int start, end; float pitch, offset; };   // samples, MIDI note, semitones

    juce::AudioBuffer<float> original, rendered;
    std::vector<Note> notes;
    std::vector<float> pitch;   // one value per hop, 0 = unvoiced
    std::vector<float> voiced;  // 1 where the take has a clear pitch (not a breath or consonant)
    double sampleRate = 0.0;
    juce::int64 start = 0;      // position on the project timeline
    int hop = 1;

    void analyse();
    void render();
};

// YIN: returns the period in samples of the frame, or 0 if it has no clear pitch.
double detectPeriod (const std::vector<float>& frame, std::vector<float>& diff, int minLag);
