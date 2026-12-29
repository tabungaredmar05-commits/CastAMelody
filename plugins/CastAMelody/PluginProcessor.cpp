#include "PluginProcessor.h"

namespace
{
constexpr double lowestHz = 70.0, highestHz = 1000.0;
const juce::StringArray keys { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const juce::StringArray scales { "Chromatic", "Major", "Minor" };

bool inScale (int midi, int key, int scale)
{
    constexpr int masks[] { 0xfff, 0xab5, 0x5ad };   // bit 0 is the key note
    return (masks[scale] >> ((midi - key + 120) % 12)) & 1;
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "key", 1 }, "Key", keys, 0));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "scale", 1 }, "Scale", scales, 0));
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "speed", 1 }, "Retune time",
        juce::NormalisableRange<float> (0.0f, 300.0f, 1.0f, 0.5f), 90.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "amount", 1 }, "Amount",
        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 75.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "bypass", 1 }, "Bypass", false));
    return l;
}
}

CastAMelodyProcessor::CastAMelodyProcessor() : casta::Processor ("CastA Melody", createLayout()) {}

void CastAMelodyProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    latency = juce::roundToInt (sr * 0.012);
    setLatencySamples (latency);
    ring.setSize (2, juce::nextPowerOfTwo ((int) (sr * 0.1)));
    ring.clear();

    decim = juce::jmax (1, juce::roundToInt (sr / 24000.0));
    const int maxLag = (int) (sr / decim / lowestHz) + 2;
    history.assign ((size_t) maxLag * 2, 0.0f);
    frame = history;
    diff.assign ((size_t) maxLag, 0.0f);

    writePos = decimCount = sinceAnalysis = fadeLeft = 0;
    delay = oldDelay = latency;
    period = sr / 200.0;
    ratio = 1.0;  shift = 0.0;  decimSum = 0.0;  target = -1;  note = centre = 0.0f;
    mix.reset (sr, 0.02);
    mix.setCurrentAndTargetValue (state.getRawParameterValue ("bypass")->load() > 0.5f ? 0.0f : 1.0f);
}

// YIN pitch detection, then choose the target note and glide towards it.
void CastAMelodyProcessor::analyse()
{
    const double rate = sr / decim;
    const int minLag = juce::jmax (2, (int) (rate / highestHz));
    std::copy (history.begin(), history.end(), frame.begin());

    const double lag = detectPeriod (frame, diff, minLag);

    double wanted = 0.0;
    note = 0.0f;

    if (lag > 0.0)
    {
        period = juce::jmin (lag * decim, sr / lowestHz);
        note = (float) (69.0 + 12.0 * std::log2 (rate / lag / 440.0));

        const int key = (int) state.getRawParameterValue ("key")->load();
        const int scale = (int) state.getRawParameterValue ("scale")->load();
        // Follow slow movement only; jump straight to a clearly new note.
        if (centre <= 0.0f || std::abs (note - centre) > 0.8f) centre = note;
        else centre += (note - centre) * 0.033f;   // about 150 ms at one step per 5 ms

        int nearest = -1;
        for (int n = (int) centre - 3; n <= (int) centre + 4; ++n)
            if (inScale (n, key, scale) && (nearest < 0 || std::abs ((float) n - centre) < std::abs ((float) nearest - centre)))
                nearest = n;

        // Stay on the current note until another is clearly closer.
        if (target < 0 || ! inScale (target, key, scale)
            || std::abs ((float) target - centre) > std::abs ((float) nearest - centre) + 0.2f)
            target = nearest;

        wanted = (target - centre) * state.getRawParameterValue ("amount")->load() / 100.0;
    }
    else
    {
        target = -1;
        centre = 0.0f;
    }

    const double seconds = state.getRawParameterValue ("speed")->load() / 1000.0;
    const double step = 0.005;   // analysis interval
    shift += (wanted - shift) * (seconds > 0.0 ? 1.0 - std::exp (-step / seconds) : 1.0);
    ratio = std::pow (2.0, shift / 12.0);

    sungNote = note;
    outputNote = note > 0.0f ? note + (mix.getTargetValue() > 0.5f ? (float) shift : 0.0f) : 0.0f;
}

float CastAMelodyProcessor::read (int channel, double d) const
{
    const int mask = ring.getNumSamples() - 1;
    const double pos = writePos - d + ring.getNumSamples();
    const int i = (int) pos;
    const float frac = (float) (pos - i);
    const auto* data = ring.getReadPointer (channel);
    return data[i & mask] + frac * (data[(i + 1) & mask] - data[i & mask]);
}

void CastAMelodyProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    if (buffer.getNumChannels() < 2) return;
    mix.setTargetValue (state.getRawParameterValue ("bypass")->load() > 0.5f ? 0.0f : 1.0f);
    const int hop = juce::roundToInt (sr * 0.005);
    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    for (int s = 0; s < buffer.getNumSamples(); ++s)
    {
        ring.setSample (0, writePos, left[s]);
        ring.setSample (1, writePos, right[s]);

        decimSum += 0.5 * (left[s] + right[s]);
        if (++decimCount == decim)
        {
            std::rotate (history.begin(), history.begin() + 1, history.end());
            history.back() = (float) (decimSum / decim);
            decimSum = 0.0;
            decimCount = 0;
        }
        if (++sinceAnalysis >= hop) { sinceAnalysis = 0; analyse(); }

        // Shift by reading faster or slower, jumping one pitch period to stay near the latency.
        delay += 1.0 - ratio;
        oldDelay += 1.0 - ratio;
        if (fadeLeft == 0 && std::abs (delay - latency) > period * 0.5 + 1.0)
        {
            oldDelay = delay;
            delay += delay < latency ? period : -period;
            fadeLength = fadeLeft = juce::jmax (1, (int) (period * 0.5));
        }

        const float old = fadeLeft > 0 ? (float) fadeLeft-- / (float) fadeLength : 0.0f;
        const float wet = mix.getNextValue();

        for (int ch = 0; ch < 2; ++ch)
        {
            const float tuned = read (ch, delay) * (1.0f - old) + (old > 0.0f ? read (ch, oldDelay) * old : 0.0f);
            const float dry = read (ch, latency);
            (ch == 0 ? left : right)[s] = dry + wet * (tuned - dry);
        }
        writePos = (writePos + 1) & (ring.getNumSamples() - 1);
    }

    playOrRecord (buffer);
}

void CastAMelodyProcessor::playOrRecord (juce::AudioBuffer<float>& buffer)
{
    const juce::SpinLock::ScopedTryLockType guard (lock);
    if (! guard.isLocked()) return;

    juce::int64 position = -1;
    if (auto* head = getPlayHead())
        if (auto info = head->getPosition())
            if (info->getIsPlaying())
                position = info->getTimeInSamples().orFallback (-1);
    playPosition = position;

    const int count = buffer.getNumSamples();

    if (recording)
    {
        if (position < 0)
        {
            if (captureStart >= 0) recordingEnded = true;
            return;
        }
        if (captureStart < 0) captureStart = position;

        // The ring still holds this block's untouched input.
        for (int s = 0; s < count; ++s)
        {
            const auto to = position - captureStart + s;
            const float live[] { read (0, count - s), read (1, count - s) };
            for (int ch = 0; ch < 2; ++ch)
            {
                if (to >= 0 && to < capture.getNumSamples())
                    capture.setSample (ch, (int) to, live[ch]);
                buffer.setSample (ch, s, read (ch, count - s + latency));   // monitor untuned
            }
            if (to >= 0 && to < capture.getNumSamples())
                captureLength = juce::jmax (captureLength, (int) to + 1);
        }
        return;
    }

    if (position < 0 || playback.getNumSamples() == 0 || take.sampleRate != sr
        || mix.getTargetValue() < 0.5f)
        return;

    // Output lags by the reported latency, which the host compensates.
    for (int s = 0; s < count; ++s)
    {
        const auto from = position + s - latency - take.start;
        if (from >= 0 && from < playback.getNumSamples())
            for (int ch = 0; ch < 2; ++ch)
                buffer.setSample (ch, s, playback.getSample (ch, (int) from));
    }
}

void CastAMelodyProcessor::startRecording()
{
    clearTake();
    juce::AudioBuffer<float> fresh (2, (int) (sr * 180.0));   // three minutes at most
    fresh.clear();

    const juce::SpinLock::ScopedLockType guard (lock);
    std::swap (capture, fresh);
    captureStart = -1;
    captureLength = 0;
    recordingEnded = false;
    recording = true;
}

void CastAMelodyProcessor::stopRecording()
{
    juce::AudioBuffer<float> done;
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        recording = recordingEnded = false;
        std::swap (capture, done);
    }
    if (captureLength == 0) return;

    done.setSize (2, captureLength, true);
    take.original = std::move (done);
    take.sampleRate = sr;
    take.start = captureStart;
    take.analyse();
    applyEdits();
}

void CastAMelodyProcessor::applyEdits()
{
    take.render();
    juce::AudioBuffer<float> next;
    next.makeCopyOf (take.rendered);
    const juce::SpinLock::ScopedLockType guard (lock);
    std::swap (playback, next);
}

void CastAMelodyProcessor::clearTake()
{
    juce::AudioBuffer<float> empty, emptyCapture;
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        recording = recordingEnded = false;
        std::swap (playback, empty);
        std::swap (capture, emptyCapture);
    }
    take = {};
}

// The take travels inside the Reaper project: audio as FLAC, plus the note offsets.
void CastAMelodyProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();

    if (take.original.getNumSamples() > 0)
    {
        juce::MemoryBlock audio;
        {
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (audio, false);
            auto writer = juce::FlacAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions{}
                              .withSampleRate (take.sampleRate).withNumChannels (2).withBitsPerSample (24));
            if (writer != nullptr)
                writer->writeFromAudioSampleBuffer (take.original, 0, take.original.getNumSamples());
        }

        juce::MemoryOutputStream offsets;
        for (const auto& n : take.notes)
        {
            offsets.writeInt (n.start);
            offsets.writeInt (n.end);
            offsets.writeFloat (n.pitch);
            offsets.writeFloat (n.offset);
            offsets.writeFloat (n.head);
            offsets.writeFloat (n.tail);
        }

        juce::ValueTree saved ("Take");
        saved.setProperty ("audio", audio, nullptr);
        saved.setProperty ("bends", offsets.getMemoryBlock(), nullptr);
        saved.setProperty ("points", juce::MemoryBlock (take.draw.data(), take.draw.size() * sizeof (float)), nullptr);
        juce::MemoryOutputStream gone;
        for (int frame : take.removed) gone.writeInt (frame);
        saved.setProperty ("removed", gone.getMemoryBlock(), nullptr);
        saved.setProperty ("start", take.start, nullptr);
        tree.appendChild (saved, nullptr);
    }

    juce::MemoryOutputStream out (dest, false);
    tree.writeToStream (out);
}

void CastAMelodyProcessor::setStateInformation (const void* data, int size)
{
    auto tree = juce::ValueTree::readFromData (data, (size_t) size);
    if (! tree.hasType (state.state.getType()))
    {
        casta::Processor::setStateInformation (data, size);   // settings saved by 0.2
        return;
    }

    auto saved = tree.getChildWithName ("Take");
    tree.removeChild (saved, nullptr);
    state.replaceState (tree);
    clearTake();

    if (auto* audio = saved["audio"].getBinaryData())
    {
        std::unique_ptr<juce::AudioFormatReader> reader (juce::FlacAudioFormat().createReaderFor (
            new juce::MemoryInputStream (*audio, false), true));
        if (reader == nullptr) return;

        const int length = (int) reader->lengthInSamples;
        take.original.setSize (2, length);
        reader->read (&take.original, 0, length, 0, true, true);
        take.sampleRate = reader->sampleRate;
        take.start = (juce::int64) saved["start"];
        take.analyse();

        const bool hasBends = saved.hasProperty ("bends");   // 0.4 saved no bends
        if (auto* stored = saved[hasBends ? "bends" : "notes"].getBinaryData())
        {
            juce::MemoryInputStream in (*stored, false);
            take.notes.clear();
            while (! in.isExhausted())
            {
                Take::Note n;
                n.start = in.readInt();
                n.end = in.readInt();
                n.pitch = in.readFloat();
                n.offset = in.readFloat();
                if (hasBends) { n.head = in.readFloat(); n.tail = in.readFloat(); }
                take.notes.push_back (n);
            }
        }
        if (auto* points = saved["points"].getBinaryData())
            if (points->getSize() == take.draw.size() * sizeof (float))
                points->copyTo (take.draw.data(), 0, points->getSize());
        if (auto* gone = saved["removed"].getBinaryData())
        {
            juce::MemoryInputStream in (*gone, false);
            while (! in.isExhausted()) take.removed.insert (in.readInt());
        }
        applyEdits();
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new CastAMelodyProcessor(); }
