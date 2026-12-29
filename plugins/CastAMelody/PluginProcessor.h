#pragma once
#include "CastAProcessor.h"
#include "Take.h"

class CastAMelodyProcessor : public casta::Processor
{
public:
    CastAMelodyProcessor();
    void prepareToPlay (double sampleRate, int blockSize) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorEditor* createEditor() override;

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Note editing. Call these from the message thread.
    void startRecording();
    void stopRecording();   // analyses what was recorded
    void clearTake();
    void applyEdits();      // re-renders after take.notes changes

    Take take;
    std::atomic<bool> recording { false }, recordingEnded { false };
    std::atomic<juce::int64> playPosition { -1 };

    // MIDI note numbers for the display; 0 means no pitch.
    std::atomic<float> sungNote { 0.0f }, outputNote { 0.0f };

private:
    void playOrRecord (juce::AudioBuffer<float>&);

    juce::SpinLock lock;                  // guards capture and playback
    juce::AudioBuffer<float> capture, playback;
    juce::int64 captureStart = -1;
    int captureLength = 0;

    void analyse();
    float read (int channel, double delay) const;

    double sr = 44100.0, period = 200.0, delay = 500.0, oldDelay = 500.0;
    double ratio = 1.0, shift = 0.0, decimSum = 0.0;
    int latency = 529, writePos = 0, decim = 2, decimCount = 0, sinceAnalysis = 0;
    int fadeLeft = 0, fadeLength = 1, target = -1;
    float note = 0.0f;   // detected pitch, 0 if unvoiced
    float centre = 0.0f; // slow average of the pitch, so vibrato is left alone

    juce::AudioBuffer<float> ring;
    std::vector<float> history, frame, diff;
    juce::SmoothedValue<float> mix;
};
