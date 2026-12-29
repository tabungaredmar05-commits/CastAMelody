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

float Take::shiftAt (const Note& n, int frame) const
{
    const int from = edgeFrame (n, false), to = edgeFrame (n, true);
    const float reach = (float) juce::jlimit (1, 18, (to - from + 1) / 2);   // up to 180 ms
    auto ease = [reach] (int distance)
    {
        const float x = juce::jlimit (0.0f, 1.0f, (float) distance / reach);
        return 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * x);
    };
    const float drawn = frame >= 0 && frame < (int) draw.size() ? draw[(size_t) frame] : 0.0f;
    return drawn + n.offset + n.head * ease (frame - from) + n.tail * ease (to - frame);
}

int Take::edgeFrame (const Note& n, bool atEnd) const
{
    const int first = n.start / hop, last = juce::jmin ((int) pitch.size(), n.end / hop) - 1;
    for (int i = atEnd ? last : first; i >= first && i <= last; i += atEnd ? -1 : 1)
        if (pitch[(size_t) i] > 0.0f) return i;
    return first;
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

    const int count = (int) pitch.size();
    draw.assign ((size_t) count, 0.0f);
    removed.clear();
    voiced.assign ((size_t) count, 0.0f);
    for (int i = 0; i < count; ++i) voiced[(size_t) i] = pitch[(size_t) i] > 0.0f ? 1.0f : 0.0f;

    // Median of the voiced values within a few frames.
    auto median = [] (const std::vector<float>& v, int centre, int reach)
    {
        std::vector<float> near;
        for (int k = juce::jmax (0, centre - reach); k <= juce::jmin ((int) v.size() - 1, centre + reach); ++k)
            if (v[(size_t) k] > 0.0f) near.push_back (v[(size_t) k]);
        if (near.empty()) return 0.0f;
        std::nth_element (near.begin(), near.begin() + (std::ptrdiff_t) (near.size() / 2), near.end());
        return near[near.size() / 2];
    };

    // Clean up: undo octave mistakes, remove spikes, bridge tiny dropouts.
    auto raw = pitch;
    for (int i = 0; i < count; ++i)
    {
        auto& p = raw[(size_t) i];
        const float local = median (pitch, i, 15);
        if (p > 0.0f && std::abs (std::abs (p - local) - 12.0f) < 1.5f) p += p < local ? 12.0f : -12.0f;
    }
    for (int i = 0; i < count; ++i)
        pitch[(size_t) i] = raw[(size_t) i] > 0.0f ? median (raw, i, 2) : 0.0f;

    for (int i = 0; i < count; ++i)
    {
        const float local = median (pitch, i, 8);
        if (pitch[(size_t) i] > 0.0f && std::abs (pitch[(size_t) i] - local) > 3.5f)
            pitch[(size_t) i] = local;
    }

    for (int i = 1, last = 0; i < count; ++i)
        if (pitch[(size_t) i] > 0.0f)
        {
            const float from = pitch[(size_t) last], to = pitch[(size_t) i];
            if (i - last > 1 && i - last <= 9 && from > 0.0f && std::abs (to - from) < 1.5f)
                for (int k = last + 1; k < i; ++k)
                    pitch[(size_t) k] = from + (to - from) * (float) (k - last) / (float) (i - last);
            last = i;
        }

    // A new note starts only when the pitch moves and stays moved, so vibrato is left whole.
    struct Span { int from, to; };
    std::vector<Span> spans;
    for (int i = 0; i < count;)
    {
        if (pitch[(size_t) i] <= 0.0f) { ++i; continue; }
        int j = i, away = 0;
        double total = 0.0;
        for (; j < count && pitch[(size_t) j] > 0.0f; ++j)
        {
            const float smooth = median (pitch, j, 6);
            away = j - i > 8 && std::abs (smooth - (float) (total / (j - i))) > 0.8f ? away + 1 : 0;
            total += pitch[(size_t) j];
            if (away >= 6) { j -= 5; break; }
        }
        spans.push_back ({ i, j });
        i = j;
    }

    // Fold short fragments into a neighbour of similar pitch.
    auto typical = [&] (Span a) { return median (pitch, (a.from + a.to) / 2, (a.to - a.from) / 2); };
    for (size_t i = 0; i < spans.size(); ++i)
    {
        const auto a = spans[i];
        if (a.to - a.from >= 14) continue;
        const bool before = i > 0 && a.from - spans[i - 1].to <= 9 && std::abs (typical (spans[i - 1]) - typical (a)) < 2.5f;
        const bool after = i + 1 < spans.size() && spans[i + 1].from - a.to <= 9 && std::abs (typical (spans[i + 1]) - typical (a)) < 2.5f;
        if (before)     spans[i - 1].to = a.to;
        else if (after) spans[i + 1].from = a.from;
        else continue;
        spans.erase (spans.begin() + (std::ptrdiff_t) i);
        --i;
    }

    for (auto a : spans)
        if (a.to - a.from >= 9)
            notes.push_back ({ a.from * hop, juce::jmin (a.to * hop, length), typical (a), 0.0f });

    // Drop the wild readings that consonants cause at the edges of notes.
    for (const auto& n : notes)
    {
        const int first = n.start / hop, last = juce::jmin (count, n.end / hop);
        for (int i = first; i < last; ++i)
            if ((i - first < 12 || last - i <= 12) && std::abs (pitch[(size_t) i] - n.pitch) > 3.0f)
                pitch[(size_t) i] = voiced[(size_t) i] = 0.0f;
    }
}

// Pitch-synchronous overlap-add (TD-PSOLA). Shifts glide between notes, and
// breaths and consonants keep their original sound.
void Take::render()
{
    rendered.makeCopyOf (original);
    const int length = original.getNumSamples(), count = (int) pitch.size();
    if (count == 0) return;

    std::vector<float> shift ((size_t) count, 0.0f);
    std::vector<char> inNote ((size_t) count, 0);
    for (const auto& n : notes)
        for (int i = n.start / hop; i < juce::jmin (count, n.end / hop + 1); ++i)
        {
            shift[(size_t) i] = shiftAt (n, i) - (i < (int) draw.size() ? draw[(size_t) i] : 0.0f);
            inNote[(size_t) i] = 1;
        }

    // Carry the shift through gaps to the middle, so a note doesn't scoop in from zero.
    for (int i = 0, previous = -1; i <= count; ++i)
        if (i == count || inNote[(size_t) i])
        {
            for (int k = previous + 1; k < i; ++k)
            {
                const bool usePrevious = previous >= 0 && (i == count || k - previous <= i - k);
                const int from = usePrevious ? previous : i;
                if (from < count) shift[(size_t) k] = shift[(size_t) from];
            }
            previous = i;
        }

    auto smooth = [count] (const std::vector<float>& v, int reach)   // rounded (triangular) window
    {
        std::vector<float> out ((size_t) count);
        for (int i = 0; i < count; ++i)
        {
            float sum = 0.0f, total = 0.0f;
            for (int k = -reach; k <= reach; ++k)
            {
                const float w = (float) (reach + 1 - std::abs (k));
                sum += w * v[(size_t) juce::jlimit (0, count - 1, i + k)];
                total += w;
            }
            out[(size_t) i] = sum / total;
        }
        return out;
    };
    auto glide = smooth (shift, 6);
    const auto amount = smooth (voiced, 2);
    for (int i = 0; i < juce::jmin (count, (int) draw.size()); ++i)
        glide[(size_t) i] += draw[(size_t) i];   // not smoothed

    auto at = [&] (const std::vector<float>& v, double sample)
    {
        const double x = juce::jlimit (0.0, (double) count - 1.0, sample / hop);
        const int i = (int) x, j = juce::jmin (i + 1, count - 1);
        return v[(size_t) i] + (float) (x - i) * (v[(size_t) j] - v[(size_t) i]);
    };

    for (int first = 0; first < count; ++first)
    {
        if (std::abs (glide[(size_t) first]) < 0.01f) continue;
        int last = first;
        while (last + 1 < count && std::abs (glide[(size_t) last + 1]) >= 0.01f) ++last;

        const int begin = first * hop, end = juce::jmin (length, (last + 1) * hop), size = end - begin;
        float fallback = 57.0f;
        auto periodAt = [&] (int s)
        {
            const int i = juce::jlimit (0, count - 1, s / hop), j = juce::jmin (i + 1, count - 1);
            float p = pitch[(size_t) i];
            const float q = pitch[(size_t) j];
            if (p > 0.0f && q > 0.0f && std::abs (q - p) < 1.0f)
                p += (q - p) * juce::jlimit (0.0f, 1.0f, (float) s / (float) hop - (float) i);
            if (p > 0.0f) fallback = p;
            return sampleRate / (440.0 * std::pow (2.0, (fallback - 69.0) / 12.0));
        };
        auto level = [&] (int s) { return original.getSample (0, s) + original.getSample (1, s); };

        std::vector<int> marks;   // one per period, on the nearby waveform peak
        for (int pos = begin; pos < end;)
        {
            const int period = (int) periodAt (pos), reach = marks.empty() ? period / 2 : period / 10;
            int best = juce::jmin (pos, length - 1);
            const int lo = juce::jmax (0, pos - reach), hi = juce::jmin (length - 1, pos + reach);
            if (marks.empty())
            {
                for (int s = lo; s <= hi; ++s)
                    if (level (s) > level (best)) best = s;
            }
            else   // later marks: the spot whose waveform best matches the previous period
            {
                const int previous = marks.back(), half = period / 2;
                double bestScore = -2.0;
                for (int s = lo; s <= hi; ++s)
                {
                    double dot = 0.0, a = 0.0, b = 0.0;
                    for (int k = -half; k < half; ++k)
                    {
                        if (previous + k < 0 || s + k < 0 || previous + k >= length || s + k >= length) continue;
                        const double x = level (previous + k), y = level (s + k);
                        dot += x * y;  a += x * x;  b += y * y;
                    }
                    const double score = a > 0.0 && b > 0.0 ? dot / std::sqrt (a * b) : -1.0;
                    if (score > bestScore) { bestScore = score; best = s; }
                }
            }
            marks.push_back (best);
            pos = juce::jmax (pos + period / 2, best + period);
        }
        if (size <= 0 || marks.empty()) { first = last; continue; }

        juce::AudioBuffer<float> out (2, size);
        std::vector<float> weight ((size_t) size, 0.0f);
        out.clear();
        size_t m = 0;

        for (double pos = marks.front(); pos < end;
             pos += periodAt ((int) pos) / std::pow (2.0, at (glide, pos) / 12.0))
        {
            while (m + 1 < marks.size() && std::abs (marks[m + 1] - pos) <= std::abs (marks[m] - pos)) ++m;
            const int half = (int) periodAt (marks[m]), centre = juce::roundToInt (pos);
            for (int k = -half; k < half; ++k)
            {
                const int to = centre + k - begin, from = marks[m] + k;
                if (to < 0 || to >= size || from < 0 || from >= length) continue;
                const float w = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) k / (float) half);
                weight[(size_t) to] += w;
                for (int ch = 0; ch < 2; ++ch)
                    out.addSample (ch, to, w * original.getSample (ch, from));
            }
        }

        const int fade = juce::jmax (1, hop);
        for (int i = 0; i < size; ++i)
        {
            if (weight[(size_t) i] < 0.05f) continue;
            const float blend = juce::jmin (1.0f, (float) juce::jmin (i, size - i) / (float) fade) * at (amount, begin + i);
            for (int ch = 0; ch < 2; ++ch)
            {
                const float dry = original.getSample (ch, begin + i);
                rendered.setSample (ch, begin + i, dry + blend * (out.getSample (ch, i) / weight[(size_t) i] - dry));
            }
        }
        first = last;
    }
}
