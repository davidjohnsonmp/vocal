// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Notes.h"

#include <algorithm>
#include <array>
#include <limits>

namespace conservative
{
namespace
{
constexpr float pif = 3.14159265f;

float hann (float u) noexcept { return 0.5f + 0.5f * std::cos (pif * u); }     // 1 at 0, and 0 at -1 and 1

int framesIn (const Track& t, double seconds) { return std::max (1, (int) std::round (seconds / t.hop)); }

// The pitch the ear gives to a note: its loud and steady part counts, a scoop into it or a fall off its end hardly.
float centreOf (const Track& track, const std::vector<float>& pitch, int start, int end)
{
    struct Vote { float midi, weight; };
    std::vector<Vote> votes;
    votes.reserve ((size_t) std::max (0, end - start));
    float loudest = -200.0f;
    for (int i = start; i < end; ++i)
        if (track.voiced (i))
            loudest = std::max (loudest, track.level[(size_t) i]);
    const int step = framesIn (track, 0.015), rim = std::min (framesIn (track, 0.06), (end - start) / 4);
    float total = 0.0f;
    for (int i = start; i < end; ++i)
    {
        if (! track.voiced (i))
            continue;
        const int a = std::max (start, i - step), b = std::min (end - 1, i + step);
        const float slope = track.voiced (a) && track.voiced (b) && b > a
                          ? (pitch[(size_t) b] - pitch[(size_t) a]) / (float) ((b - a) * track.hop) : 0.0f;       // semitones a second
        const float steady = 1.0f / (1.0f + (slope / 12.0f) * (slope / 12.0f));
        const float loud = std::pow (10.0f, std::max (-60.0f, track.level[(size_t) i] - loudest) / 40.0f);
        const float edge = std::min (1.0f, (float) (std::min (i - start, end - 1 - i) + 1) / (float) (rim + 1));
        votes.push_back ({ pitch[(size_t) i], steady * loud * edge });
        total += votes.back().weight;
    }
    if (votes.empty())
        return 60.0f;
    std::sort (votes.begin(), votes.end(), [] (const Vote& a, const Vote& b) { return a.midi < b.midi; });
    float run = 0.0f, middle = votes.back().midi;
    for (const auto& v : votes)
        if ((run += v.weight) >= 0.5f * total)
        {
            middle = v.midi;
            break;
        }
    // The mean of what lies around the middle is steadier than the middle itself.
    float sum = 0.0f, weight = 0.0f;
    for (const auto& v : votes)
        if (std::abs (v.midi - middle) < 0.7f)
        {
            sum += v.weight * (v.midi - middle);
            weight += v.weight;
        }
    return middle + (weight > 0.0f ? sum / weight : 0.0f);
}

bool touching (const Note& a, const Note& b) noexcept { return b.start - a.end <= 2; }

// The held part of a note. A glide from or to a neighbour is left out, up to where the note is reached.
struct Held { int from, to; };
Held heldPart (const Track& track, const Notes& notes, size_t k)
{
    const Note& n = notes[k];
    const int most = std::min (framesIn (track, 0.25), (int) (0.45 * (n.end - n.start)));
    const auto there = [&] (int i) { return track.voiced (i) && std::abs (track.midi[(size_t) i] - n.centre) < 0.5f; };
    Held h { n.start, n.end };
    if (k > 0 && touching (notes[k - 1], n))
        for (int d = 0; d <= most; ++d)
            if (there (n.start + d))
            {
                h.from = n.start + d;
                break;
            }
    if (k + 1 < notes.size() && touching (n, notes[k + 1]))
        for (int d = 0; d <= most; ++d)
            if (there (n.end - 1 - d))
            {
                h.to = n.end - d;
                break;
            }
    return h;
}

// The slow part of the held pitch: a line laid through half a second around each frame, so that vibrato
// falls out and the ends of the note are treated fairly.
std::vector<float> slowPart (const Track& track, const Held& held, float centre)
{
    const int n = held.to - held.from, reach = framesIn (track, 0.25);
    std::vector<float> slow ((size_t) n, 0.0f), window ((size_t) reach + 1);
    for (int d = 0; d <= reach; ++d)
        window[(size_t) d] = hann ((float) d / (float) (reach + 1));
    for (int i = 0; i < n; ++i)
    {
        double w0 = 0.0, w1 = 0.0, w2 = 0.0, y0 = 0.0, y1 = 0.0;
        for (int j = std::max (0, i - reach); j <= std::min (n - 1, i + reach); ++j)
        {
            if (! track.voiced (held.from + j))
                continue;
            const double w = window[(size_t) std::abs (j - i)], x = j - i, y = track.midi[(size_t) (held.from + j)] - centre;
            w0 += w;
            w1 += w * x;
            w2 += w * x * x;
            y0 += w * y;
            y1 += w * x * y;
        }
        const double det = w0 * w2 - w1 * w1;
        slow[(size_t) i] = (float) (det > 1e-6 * w0 * w0 ? (w2 * y0 - w1 * y1) / det : y0 / std::max (1e-9, w0));
    }
    return slow;
}

// What a note does to the pitch from one frame to another, in semitones. Outside its held part it only moves it,
// so a glide keeps its shape.
std::vector<float> shiftOf (const Track& track, const Notes& notes, size_t k, int from, int to)
{
    const Note& note = notes[k];
    std::vector<float> v ((size_t) std::max (0, to - from), note.shift);
    if (note.drift == 1.0f && note.modulation == 1.0f)
        return v;
    const auto held = heldPart (track, notes, k);
    const auto slow = slowPart (track, held, note.centre);
    for (int i = from; i < to; ++i)
    {
        const int at = std::max (held.from, std::min (held.to - 1, i));
        if (! track.voiced (at))
            continue;
        const float s = slow[(size_t) (at - held.from)], quick = track.midi[(size_t) at] - note.centre - s;
        v[(size_t) (i - from)] += (note.drift - 1.0f) * s + (note.modulation - 1.0f) * quick;
    }
    return v;
}

// Steps of the melody inside one voiced stretch: the best row of level lines through it, where every line has its price.
std::vector<int> findSteps (const Track& track, int from, int to)
{
    const int n = to - from, shortest = framesIn (track, 0.06), longest = framesIn (track, 12.0), side = 3;
    if (n < 2 * shortest)
        return { from, to };
    std::vector<float> m ((size_t) n), near;
    for (int i = 0; i < n; ++i)
    {
        near.assign (track.midi.begin() + from + std::max (0, i - side), track.midi.begin() + from + std::min (n, i + side + 1));
        std::nth_element (near.begin(), near.begin() + (long) near.size() / 2, near.end());
        m[(size_t) i] = near[near.size() / 2];
    }
    std::vector<double> sum ((size_t) n + 1, 0.0), squares ((size_t) n + 1, 0.0);
    const double base = m[0];
    for (int i = 0; i < n; ++i)
    {
        const double v = m[(size_t) i] - base;
        sum[(size_t) i + 1] = sum[(size_t) i] + v;
        squares[(size_t) i + 1] = squares[(size_t) i] + v * v;
    }
    const double price = 3.5 * 0.005 / track.hop;       // in semitones squared times frames
    std::vector<double> best ((size_t) n + 1, 1e30);
    std::vector<int> cameFrom ((size_t) n + 1, 0);
    best[0] = 0.0;
    for (int j = shortest; j <= n; ++j)
        for (int i = std::max (0, j - longest); i <= j - shortest; ++i)
        {
            if (best[(size_t) i] > 1e29)
                continue;
            const double s = sum[(size_t) j] - sum[(size_t) i];
            const double cost = best[(size_t) i] + squares[(size_t) j] - squares[(size_t) i] - s * s / (j - i) + price;
            if (cost < best[(size_t) j])
            {
                best[(size_t) j] = cost;
                cameFrom[(size_t) j] = i;
            }
        }
    std::vector<int> cuts;
    for (int j = n; j > 0; j = cameFrom[(size_t) j])
        cuts.push_back (from + j);
    cuts.push_back (from);
    std::reverse (cuts.begin(), cuts.end());

    // Wide vibrato looks like a row of short notes, up and down in turn. That is one note.
    const auto mean = [&] (size_t k)
    {
        const int a = cuts[k] - from, b = cuts[k + 1] - from;
        return (sum[(size_t) b] - sum[(size_t) a]) / (b - a);
    };
    const int half = framesIn (track, 0.15);
    std::vector<int> kept { cuts.front() };
    for (size_t k = 0; k + 1 < cuts.size();)
    {
        size_t e = k + 1;
        while (e + 1 < cuts.size())
        {
            const double step = mean (e) - mean (e - 1), before = e >= k + 2 ? mean (e - 1) - mean (e - 2) : -step;
            const bool inside = cuts[e + 1] - cuts[e] <= half || e + 2 == cuts.size();
            if (step * before >= 0.0 || std::abs (step) > 2.2 || ! inside || (e >= k + 2 && cuts[e] - cuts[e - 1] > half))
                break;
            ++e;
        }
        if (e - k < 4)      // too few turns for vibrato
            e = k + 1;
        kept.push_back (cuts[e]);
        k = e;
    }
    cuts = std::move (kept);

    // A new note is a quick step. Where the pitch barely changes, or gets there slowly, it is one note that drifts.
    const int reach = framesIn (track, 0.18), close = framesIn (track, 0.05);
    const auto smooth = [&] (int i)
    {
        double v = 0.0, weight = 0.0;
        for (int j = std::max (0, i - reach); j < std::min (n, i + reach + 1); ++j)
        {
            const double w = hann ((float) (j - i) / (float) (reach + 1));
            v += w * m[(size_t) j];
            weight += w;
        }
        return v / weight;
    };
    std::vector<double> speed (cuts.size(), 0.0);        // semitones a second, vibrato left out
    for (size_t k = 1; k + 1 < cuts.size(); ++k)
        for (int i = cuts[k] - from - close; i <= cuts[k] - from + close; i += 2)
            if (i >= 2 && i + 2 < n)
                speed[k] = std::max (speed[k], std::abs (smooth (i + 2) - smooth (i - 2)) / (4.0 * track.hop));
    for (;;)
    {
        size_t weakest = 0;
        double least = 1e9;
        for (size_t k = 1; k + 1 < cuts.size(); ++k)
        {
            const double step = std::abs (mean (k) - mean (k - 1));
            if ((step < 0.45 || (step < 1.2 && speed[k] < 2.5)) && step < least)
            {
                least = step;
                weakest = k;
            }
        }
        if (weakest == 0)
            break;
        cuts.erase (cuts.begin() + (long) weakest);
        speed.erase (speed.begin() + (long) weakest);
    }

    // The way from one note to the next belongs to both, up to where it is half way.
    const int brief = framesIn (track, 0.12), rim = framesIn (track, 0.01);
    for (size_t k = 1; k + 2 < cuts.size();)
    {
        const double before = mean (k - 1), here = mean (k), after = mean (k + 1);
        const double up = here - before, on = after - here;
        bool passing = up * on > 0.0 && cuts[k + 1] - cuts[k] <= brief;
        if (passing && std::min (std::abs (up), std::abs (on)) > 0.3 * std::max (std::abs (up), std::abs (on)))
            for (int i = cuts[k] - from + rim; i < cuts[k + 1] - from - rim && passing; ++i)        // a note rests somewhere
                passing = std::abs (m[(size_t) (i + rim)] - m[(size_t) (i - rim)]) > 9.0 * 2.0 * rim * track.hop;
        if (! passing)
        {
            ++k;
            continue;
        }
        int cut = cuts[k];
        double off = 1e9;
        for (int i = std::max (cuts[k - 1] + shortest / 2, cuts[k] - rim); i <= std::min (cuts[k + 2] - shortest / 2, cuts[k + 1] + rim); ++i)
            if (const double d = std::abs (m[(size_t) (i - from)] - 0.5 * (before + after)); d < off)
            {
                off = d;
                cut = i;
            }
        cuts[k] = cut;
        cuts.erase (cuts.begin() + (long) k + 1);
    }
    return cuts;
}

// A new syllable on the same pitch shows as a dip in loudness.
void cutSyllables (const Track& track, std::vector<int>& cuts)
{
    const int gap = framesIn (track, 0.03), reach = framesIn (track, 0.16), shortest = framesIn (track, 0.09);
    constexpr float deep = 9.0f;
    std::vector<int> all { cuts.front() };
    for (size_t k = 0; k + 1 < cuts.size(); ++k)
    {
        const int a = cuts[k], b = cuts[k + 1];
        for (int i = a + shortest; i < b - shortest; ++i)
        {
            const auto level = [&] (int f) { return track.level[(size_t) f]; };
            const float here = level (i);
            float left = -200.0f, right = -200.0f, around = here;
            for (int d = 1; d <= reach; ++d)
            {
                if (i - d >= a && d >= gap) left = std::max (left, level (i - d));
                if (i + d < b && d >= gap) right = std::max (right, level (i + d));
                if (d <= shortest / 2) around = std::min (around, std::min (level (i - d), level (i + d)));
            }
            if (here <= around && left - here > deep && right - here > deep && i - all.back() >= shortest)
                all.push_back (i);
        }
        all.push_back (b);
    }
    cuts = std::move (all);
}
} // namespace

const std::vector<Scale>& scales()
{
    static const std::vector<Scale> all = {
        { "Chromatic",      0b111111111111 },
        { "Major",          0b101010110101 },
        { "Minor",          0b010110101101 },
        { "Harmonic minor", 0b100110101101 },
        { "Dorian",         0b011010101101 },
        { "Phrygian",       0b010110101011 },
        { "Lydian",         0b101011010101 },
        { "Mixolydian",     0b011010110101 },
        { "Major pentatonic", 0b001010010101 },
        { "Minor pentatonic", 0b010010101001 },
    };
    return all;
}

float snap (float midi, Key key) noexcept
{
    const auto& all = scales();
    const int mask = all[(size_t) std::max (0, std::min ((int) all.size() - 1, key.scale))].mask;
    const int near = (int) std::floor (midi);
    float best = std::round (midi), distance = 1e9f;
    for (int m = near - 12; m <= near + 13; ++m)
        if ((mask >> (((m - key.root) % 12 + 12) % 12)) & 1)
            if (const float d = std::abs ((float) m - midi); d < distance)
            {
                distance = d;
                best = (float) m;
            }
    return best;
}

Key guessKey (const Notes& notes)
{
    // Krumhansl and Kessler's ratings of how well each pitch fits a key.
    static constexpr std::array<double, 12> major { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static constexpr std::array<double, 12> minor { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    std::array<double, 12> sung {};
    double total = 0.0;
    for (const auto& n : notes)
    {
        const double length = n.end - n.start, low = std::floor (n.centre), part = n.centre - low;
        const int pc = ((int) low % 12 + 12) % 12;
        sung[(size_t) pc] += length * (1.0 - part);
        sung[(size_t) ((pc + 1) % 12)] += length * part;
        total += length;
    }
    if (total <= 0.0)
        return {};
    Key best;
    double score = -2.0;
    for (int scale = 1; scale <= 2; ++scale)
        for (int root = 0; root < 12; ++root)
        {
            const auto& fit = scale == 1 ? major : minor;
            double mx = 0.0, my = 0.0, xy = 0.0, xx = 0.0, yy = 0.0;
            for (size_t i = 0; i < 12; ++i)
            {
                mx += sung[i] / 12.0;
                my += fit[i] / 12.0;
            }
            for (size_t i = 0; i < 12; ++i)
            {
                const double x = sung[((size_t) root + i) % 12] - mx, y = fit[i] - my;
                xy += x * y;
                xx += x * x;
                yy += y * y;
            }
            const double r = xx > 0.0 ? xy / std::sqrt (xx * yy) : 0.0;
            if (r > score)
            {
                score = r;
                best = { root, scale };
            }
        }
    return best;
}

float centreOf (const Track& track, int start, int end) { return centreOf (track, track.midi, start, end); }

Notes findNotes (const Track& track)
{
    Notes notes;
    const int nf = track.frames();
    for (int f = 0; f < nf;)
    {
        if (! track.voiced (f)) { ++f; continue; }
        int e = f;
        while (e < nf && track.voiced (e))
            ++e;
        auto cuts = findSteps (track, f, e);
        cutSyllables (track, cuts);
        for (size_t i = 0; i + 1 < cuts.size(); ++i)
        {
            Note n;
            n.start = cuts[i];
            n.end = cuts[i + 1];
            n.centre = centreOf (track, n.start, n.end);
            notes.push_back (n);
        }
        f = e;
    }
    return notes;
}

Curves makeCurves (const Track& track, const Notes& notes)
{
    const int nf = track.frames(), join = framesIn (track, 0.03);
    Curves c;
    c.shift.assign ((size_t) nf, 0.0f);
    c.formant.assign ((size_t) nf, 0.0f);
    c.gain.assign ((size_t) nf, 0.0f);
    for (size_t k = 0; k < notes.size(); ++k)
    {
        const Note& n = notes[k];
        // Where notes touch, one glides into the other. Each is asked for a little more than its own frames.
        const int in = k > 0 && touching (notes[k - 1], n) ? std::min ({ join, (n.end - n.start) / 2, (notes[k - 1].end - notes[k - 1].start) / 2 }) : 0;
        const int out = k + 1 < notes.size() && touching (n, notes[k + 1]) ? std::min ({ join, (n.end - n.start) / 2, (notes[k + 1].end - notes[k + 1].start) / 2 }) : 0;
        const int from = std::max (0, n.start - in), to = std::min (nf, n.end + out);
        const auto shift = shiftOf (track, notes, k, from, to);
        for (int i = from; i < to; ++i)
        {
            float w = 1.0f;
            if (i < n.start + in)
                w = 0.5f - 0.5f * std::cos (pif * ((float) (i - from) + 0.5f) / (float) (2 * in));
            else if (i >= n.end - out)
                w = 0.5f + 0.5f * std::cos (pif * ((float) (i - (n.end - out)) + 0.5f) / (float) (2 * out));
            c.shift[(size_t) i] += w * shift[(size_t) (i - from)];
            c.formant[(size_t) i] += w * n.formant;
        }
    }
    for (int i = 0; i < nf; ++i)
        if (! track.voiced (i))
            c.shift[(size_t) i] = c.formant[(size_t) i] = 0.0f;

    // Loudness goes with the consonants too. The change from one note to the next sits at the quietest place between them.
    if (std::any_of (notes.begin(), notes.end(), [] (const Note& n) { return n.gain != 0.0f; }))
    {
        std::vector<float> raw ((size_t) nf, 0.0f);
        int from = 0;
        for (size_t k = 0; k < notes.size(); ++k)
        {
            int to = nf;
            if (k + 1 < notes.size())
            {
                to = std::max (from, std::min (nf, notes[k].end));
                for (int i = to; i <= std::min (nf - 1, notes[k + 1].start); ++i)
                    if (track.level[(size_t) i] < track.level[(size_t) std::min (nf - 1, to)])
                        to = i;
            }
            std::fill (raw.begin() + from, raw.begin() + to, notes[k].gain);
            from = to;
        }
        const int reach = framesIn (track, 0.02);
        for (int i = 0; i < nf; ++i)
        {
            float sum = 0.0f, weight = 0.0f;
            for (int j = std::max (0, i - reach); j <= std::min (nf - 1, i + reach); ++j)
            {
                const float w = hann ((float) (j - i) / (float) (reach + 1));
                sum += w * raw[(size_t) j];
                weight += w;
            }
            c.gain[(size_t) i] = sum / weight;
        }
    }
    return c;
}

void correctPitch (Notes& notes, const std::vector<int>& which, float centre, float drift, Key key)
{
    for (const int i : which)
        if (i >= 0 && i < (int) notes.size())
        {
            Note& n = notes[(size_t) i];
            n.shift = centre * (snap (n.centre, key) - n.centre);
            n.drift = 1.0f - drift;
        }
}

bool canSplit (const Note& n, int frame) noexcept { return frame - n.start >= 6 && n.end - frame >= 6; }

// The centre, as heard, of part of a note.
static float heardCentre (const Track& track, const Notes& notes, int note, int start, int end)
{
    auto pitch = track.midi;
    const auto shift = shiftOf (track, notes, (size_t) note, start, end);
    for (int i = start; i < end; ++i)
        pitch[(size_t) i] += shift[(size_t) (i - start)];
    return centreOf (track, pitch, start, end);
}

bool splitNote (Notes& notes, const Track& track, int note, int frame)
{
    if (note < 0 || note >= (int) notes.size() || ! canSplit (notes[(size_t) note], frame))
        return false;
    const Note whole = notes[(size_t) note];
    Note a = whole, b = whole;
    a.end = b.start = frame;
    for (Note* n : { &a, &b })
    {
        n->centre = centreOf (track, n->start, n->end);
        n->shift = heardCentre (track, notes, note, n->start, n->end) - n->centre;
    }
    notes[(size_t) note] = a;
    notes.insert (notes.begin() + note + 1, b);
    return true;
}

bool canMerge (const Notes& notes, int note) noexcept
{
    return note >= 0 && note + 1 < (int) notes.size() && touching (notes[(size_t) note], notes[(size_t) note + 1]);
}

bool mergeNote (Notes& notes, const Track& track, int note)
{
    if (! canMerge (notes, note))
        return false;
    Note& a = notes[(size_t) note];
    const Note b = notes[(size_t) note + 1];
    const int first = a.end - a.start, second = b.end - b.start;
    const float part = (float) second / (float) (first + second);
    a.end = b.end;
    a.centre = centreOf (track, a.start, a.end);
    a.shift += part * (b.shift - a.shift);
    a.modulation += part * (b.modulation - a.modulation);
    a.drift += part * (b.drift - a.drift);
    a.formant += part * (b.formant - a.formant);
    a.gain += part * (b.gain - a.gain);
    notes.erase (notes.begin() + note + 1);
    return true;
}
} // namespace conservative
