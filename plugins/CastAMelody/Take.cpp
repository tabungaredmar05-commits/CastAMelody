#include "Take.h"

double detectPeriod (const std::vector<float>& frame, std::vector<float>& diff, int minLag)
{
    const int maxLag = (int) diff.size();
    float energy = 0.0f;
    for (float v : frame) energy += v * v;
    if (energy / (float) frame.size() <= 1.0e-5f) return 0.0;   // about -50 dBFS

    float sum = 0.0f;
    for (int lag = 1; lag < maxLag; ++lag)
    {
        float d = 0.0f;
        for (int i = 0; i < maxLag; ++i)
        {
            const float e = frame[(size_t) i] - frame[(size_t) (i + lag)];
            d += e * e;
        }
        sum += d;
        diff[(size_t) lag] = sum > 0.0f ? d * (float) lag / sum : 1.0f;
    }

    for (int lag = minLag; lag < maxLag - 1; ++lag)
        if (diff[(size_t) lag] < 0.15f)
        {
            while (lag < maxLag - 2 && diff[(size_t) lag + 1] < diff[(size_t) lag]) ++lag;
            const double a = diff[(size_t) lag - 1], b = diff[(size_t) lag], c = diff[(size_t) lag + 1];
            const double curve = a - 2.0 * b + c;
            return lag + (curve > 0.0 ? 0.5 * (a - c) / curve : 0.0);
        }
    return 0.0;
}

void Take::analyse()
{
    const int length = original.getNumSamples();
    const int decim = juce::jmax (1, juce::roundToInt (sampleRate / 24000.0));
    const double rate = sampleRate / decim;
    const int maxLag = (int) (rate / 70.0) + 2;
    hop = juce::roundToInt (sampleRate * 0.01);
    std::vector<float> frame ((size_t) maxLag * 2), diff ((size_t) maxLag);
    pitch.clear();
    notes.clear();

    for (int pos = 0; pos < length; pos += hop)
    {
        const int first = pos - maxLag * decim;   // window centred on pos
        for (int i = 0; i < maxLag * 2; ++i)
        {
            float v = 0.0f;
            for (int k = 0; k < decim; ++k)
            {
                const int s = first + i * decim + k;
                if (s >= 0 && s < length) v += original.getSample (0, s) + original.getSample (1, s);
            }
            frame[(size_t) i] = v / (float) (2 * decim);
        }
        const double period = detectPeriod (frame, diff, juce::jmax (2, (int) (rate / 1000.0)));
        pitch.push_back (period > 0.0 ? (float) (69.0 + 12.0 * std::log2 (rate / period / 440.0)) : 0.0f);
    }

    // A note ends at silence, or when the pitch stays away from its average.
    const int count = (int) pitch.size();
    for (int i = 0; i < count;)
    {
        if (pitch[(size_t) i] <= 0.0f) { ++i; continue; }
        int j = i;
        float total = 0.0f;
        while (j < count && pitch[(size_t) j] > 0.0f)
        {
            if (j - i >= 3 && j + 2 < count)
            {
                const float mean = total / (float) (j - i);
                bool moved = true;
                for (int k = j; k < j + 3; ++k)
                    moved = moved && std::abs (pitch[(size_t) k] - mean) > 0.7f;
                if (moved) break;
            }
            total += pitch[(size_t) j++];
        }
        if (j - i >= 6)
        {
            std::vector<float> sorted (pitch.begin() + i, pitch.begin() + j);
            std::sort (sorted.begin(), sorted.end());
            notes.push_back ({ i * hop, juce::jmin (j * hop, length), sorted[sorted.size() / 2], 0.0f });
        }
        i = j;
    }
}

// Pitch-synchronous overlap-add (TD-PSOLA) on the notes that were moved.
void Take::render()
{
    rendered.makeCopyOf (original);
    const int length = original.getNumSamples();
    const int fade = juce::roundToInt (sampleRate * 0.01);

    for (const auto& n : notes)
    {
        if (std::abs (n.offset) < 0.01f) continue;
        const int size = n.end - n.start;
        const double ratio = std::pow (2.0, n.offset / 12.0);
        auto periodAt = [&] (int s)
        {
            const float p = pitch[(size_t) juce::jlimit (0, (int) pitch.size() - 1, s / hop)];
            return sampleRate / (440.0 * std::pow (2.0, ((p > 0.0f ? p : n.pitch) - 69.0) / 12.0));
        };

        // One mark per period, snapped to the nearby waveform peak.
        std::vector<int> marks;
        for (int at = n.start; at < n.end;)
        {
            const int period = (int) periodAt (at), reach = marks.empty() ? period / 2 : period / 8;
            int best = at;
            for (int s = juce::jmax (0, at - reach); s <= juce::jmin (length - 1, at + reach); ++s)
                if (original.getSample (0, s) > original.getSample (0, juce::jmin (best, length - 1))) best = s;
            marks.push_back (best);
            at = best + juce::jmax (8, period);
        }

        juce::AudioBuffer<float> out (2, size);
        std::vector<float> weight ((size_t) size, 0.0f);
        out.clear();
        size_t m = 0;

        for (double at = marks.front(); at < n.end; at += periodAt ((int) at) / ratio)
        {
            while (m + 1 < marks.size() && std::abs (marks[m + 1] - at) <= std::abs (marks[m] - at)) ++m;
            const int half = (int) periodAt (marks[m]);
            for (int k = -half; k < half; ++k)
            {
                const int to = (int) at + k - n.start, from = marks[m] + k;
                if (to < 0 || to >= size || from < 0 || from >= length) continue;
                const float w = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) k / (float) half);
                weight[(size_t) to] += w;
                for (int ch = 0; ch < 2; ++ch)
                    out.addSample (ch, to, w * original.getSample (ch, from));
            }
        }

        for (int i = 0; i < size; ++i)
        {
            const float blend = juce::jmin (1.0f, (float) juce::jmin (i, size - i) / (float) fade);
            if (weight[(size_t) i] < 0.05f) continue;
            for (int ch = 0; ch < 2; ++ch)
            {
                const float dry = original.getSample (ch, n.start + i);
                const float wet = out.getSample (ch, i) / weight[(size_t) i];
                rendered.setSample (ch, n.start + i, dry + blend * (wet - dry));
            }
        }
    }
}
