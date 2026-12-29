// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Voice.h"

#include "Sinc.h"

#include <hiccup/Fft.h>

#include <algorithm>
#include <complex>

namespace conservative
{
namespace
{
using Complex = std::complex<float>;

constexpr float sure = 1.0e-20f;

const SincReader<32>& reader()
{
    static const SincReader<32> r (1.0);
    return r;
}
const SincReader<12>& tableReader()
{
    static const SincReader<12> r (0.9);
    return r;
}

float hann (double u) noexcept { return (float) (0.5 + 0.5 * std::cos (pi * u)); }     // 1 at 0, and 0 at -1 and 1
float ramp (float v, float from, float to) noexcept { return std::max (0.0f, std::min (1.0f, (v - from) / (to - from))); }

// Where the voice is in its cycle, and back. Between marks the speed changes smoothly.
class Clock
{
public:
    explicit Clock (const std::vector<double>& marks) : at (marks), count ((int) marks.size()) {}

    double slope (int i) const noexcept
    {
        if (i <= 0) return at[1] - at[0];
        if (i >= count - 1) return at[(size_t) count - 1] - at[(size_t) count - 2];
        return 0.5 * (at[(size_t) i + 1] - at[(size_t) i - 1]);
    }
    double timeOf (double cycle) const noexcept
    {
        if (cycle <= 0.0) return at.front() + cycle * slope (0);
        if (cycle >= count - 1) return at.back() + (cycle - (count - 1)) * slope (count - 1);
        const int i = (int) cycle;
        const double u = cycle - i, v = 1.0 - u, a = at[(size_t) i], b = at[(size_t) i + 1];
        return v * v * (1.0 + 2.0 * u) * a + u * u * (3.0 - 2.0 * u) * b + u * v * (v * slope (i) - u * slope (i + 1));
    }
    // Walks forward: near is the last answer, or anything close.
    double cycleOf (double time, double near) const noexcept
    {
        double c = near;
        for (int k = 0; k < 8; ++k)
        {
            const int i = std::max (0, std::min (count - 2, (int) std::floor (c)));
            const double step = (time - timeOf (c)) / (at[(size_t) i + 1] - at[(size_t) i]);
            c += step;
            if (std::abs (step) < 1e-9)
                break;
        }
        return c;
    }

private:
    const std::vector<double>& at;
    int count;
};

int tableSizeFor (double longest, double rate)
{
    // The longest cycle has to fit without folding.
    int size = 64;
    while (size < longest * 1.05 && size < (int) rate)
        size <<= 1;
    return size;
}

// Every cycle of a phrase as a spectrum: row i, harmonic k.
struct Cycles
{
    int rows = 0, size = 0, top = 0;    // cycles, points in a cycle, harmonics (0 to top)
    std::vector<Complex> cell;
    Complex* row (int i) noexcept { return cell.data() + (size_t) i * (size_t) (top + 1); }
    const Complex* row (int i) const noexcept { return cell.data() + (size_t) i * (size_t) (top + 1); }
};

// Two cycles around each mark are folded into one, under a window that fades between them.
Cycles analyse (const float* x, int n, double rate, const std::vector<double>& marks, double highest)
{
    Cycles c;
    c.rows = (int) marks.size();
    double longest = 0.0, shortest = 1e9;
    for (size_t i = 0; i + 1 < marks.size(); ++i)
    {
        longest = std::max (longest, marks[i + 1] - marks[i]);
        shortest = std::min (shortest, marks[i + 1] - marks[i]);
    }
    c.size = tableSizeFor (longest, rate);
    c.top = std::min (c.size / 2 - 1, std::max (2, (int) std::floor (highest / rate * longest)));     // two at least, for high voices
    c.cell.assign ((size_t) c.rows * (size_t) (c.top + 1), {});

    const Clock clock (marks);
    const auto& sinc = reader();
    const int size = c.size;
    std::vector<float> even ((size_t) (size * (c.rows + 1)));
    for (int i = 0; i <= c.rows; ++i)
        for (int m = 0; m < size; ++m)
            even[(size_t) (i * size + m)] = sinc.read (x, n, clock.timeOf (i - 1 + (double) m / size));

    std::vector<float> window ((size_t) size), re ((size_t) size), im ((size_t) size);
    for (int m = 0; m < size; ++m)
        window[(size_t) m] = hann ((double) m / size) / (float) size;
    hiccup::SplitFft fft;
    fft.prepare (size);
    const float whole = 1.0f / (float) size;
    for (int i = 0; i < c.rows; i += 2)
    {
        const bool pair = i + 1 < c.rows;
        const float* a = even.data() + i * size;
        for (int m = 0; m < size; ++m)
        {
            const float w = window[(size_t) m], v = whole - w;
            re[(size_t) m] = w * a[size + m] + v * a[m];
            im[(size_t) m] = pair ? w * a[2 * size + m] + v * a[size + m] : 0.0f;
        }
        fft.forward (re.data(), im.data());
        Complex* p = c.row (i);
        Complex* q = pair ? c.row (i + 1) : nullptr;
        for (int k = 0; k <= c.top; ++k)
        {
            const size_t f = (size_t) k, b = (size_t) ((size - k) & (size - 1));
            // Twice the half spectrum, so that a harmonic's size is its amplitude.
            p[k] = { re[f] + re[b], im[f] - im[b] };
            if (q != nullptr)
                q[k] = { im[f] + im[b], re[b] - re[f] };
        }
    }
    return c;
}

// Where cycles start -----------------------------------------------------------------------------

// How far each cycle comes late, as a part of a cycle, from how its lower harmonics turned; and how
// alike each pair is, 0 to 1.
void compareCycles (const Cycles& c, double rate, const std::vector<double>& marks, double highest, std::vector<float>& late, std::vector<float>& alike)
{
    late.assign ((size_t) c.rows, 0.0f);
    alike.assign ((size_t) c.rows, 0.0f);
    for (int i = 0; i + 1 < c.rows; ++i)
    {
        const Complex* a = c.row (i);
        const Complex* b = c.row (i + 1);
        const double period = marks[(size_t) i + 1] - marks[(size_t) i];
        const int top = std::max (2, std::min (std::min (c.top, 30), (int) (highest / rate * period)));
        double turn = 0.0, weight = 0.0, power = sure;
        for (int k = 1; k <= top; ++k)
        {
            const Complex t = b[k] * std::conj (a[k]);
            const double w = std::abs (t);
            turn += k * w * std::arg (t);
            weight += (double) k * k * w;
            power += 0.5 * (std::norm (a[k]) + std::norm (b[k]));
        }
        const double off = weight > 0.0 ? -turn / (2.0 * pi * weight) : 0.0;
        Complex sum;
        for (int k = 1; k <= top; ++k)
            sum += b[k] * std::conj (a[k]) * std::polar (1.0f, (float) (2.0 * pi * k * off));
        late[(size_t) i] = (float) off;
        alike[(size_t) i] = (float) std::max (0.0, sum.real() / power);
    }
}

float midiAt (const Track& track, const Phrase& p, double frame) noexcept
{
    const double f = std::max ((double) p.first, std::min ((double) p.last - 1.0, frame));
    const int a = (int) f, b = std::min (p.last - 1, a + 1);
    return track.midi[(size_t) a] + (float) (f - a) * (track.midi[(size_t) b] - track.midi[(size_t) a]);
}

float valueAt (const float* v, const Phrase& p, double frame) noexcept
{
    const double f = std::max ((double) p.first, std::min ((double) p.last - 1.0, frame));
    const int a = (int) f, b = std::min (p.last - 1, a + 1);
    return v[a] + (float) (f - a) * (v[b] - v[a]);
}

constexpr int spareCycles = 5;      // looked at on both sides of a phrase, for the soft start and end of a note

void findCycles (const float* x, int n, double rate, Track& track, Phrase& p, double earliest, double latest)
{
    const double hop = track.hop * rate, start = p.first * hop, end = std::min ((double) (n - 1), (p.last - 1) * hop);
    const auto periodAt = [&] (double t) { return rate / midiToHz (midiAt (track, p, t / hop)); };

    std::vector<double> before;
    double t = start;
    for (int k = 0; k < spareCycles && t - periodAt (t) > earliest; ++k)
        before.push_back (t -= periodAt (t));
    p.cycles.assign (before.rbegin(), before.rend());
    int spareBefore = (int) before.size(), spareAfter = 0;
    for (t = start; t < end; t += rate / midiToHz (midiAt (track, p, (t + 0.5 * periodAt (t)) / hop)))
        p.cycles.push_back (t);
    p.cycles.push_back (t);
    for (int k = 0; k < spareCycles && (t += periodAt (t)) < latest; ++k, ++spareAfter)
        p.cycles.push_back (t);
    if (p.cycles.size() < 4)
    {
        p.cycles.clear();
        return;
    }

    std::vector<float> late, alike;
    for (const double highest : { 900.0, 1800.0, 2800.0 })
    {
        const auto c = analyse (x, n, rate, p.cycles, highest * 1.2);
        compareCycles (c, rate, p.cycles, highest, late, alike);
        double from = p.cycles[0], shifted = p.cycles[0];
        for (size_t i = 0; i + 1 < p.cycles.size(); ++i)
        {
            const double period = p.cycles[i + 1] - from;
            const double trust = ramp (alike[i], 0.45f, 0.85f);
            from = p.cycles[i + 1];
            shifted += period * (1.0 + trust * std::max (-0.08, std::min (0.08, (double) late[i])));
            p.cycles[i + 1] = shifted;
        }
    }
    {
        const auto c = analyse (x, n, rate, p.cycles, 3000.0);
        compareCycles (c, rate, p.cycles, 2500.0, late, alike);
    }

    // Spare cycles stay only while they still look like the voice.
    while (spareAfter > 0 && *std::min_element (alike.end() - 1 - spareAfter, alike.end() - 1) < 0.5f)
    {
        p.cycles.pop_back();
        alike.pop_back();
        --spareAfter;
    }
    while (spareBefore > 0 && *std::min_element (alike.begin(), alike.begin() + spareBefore) < 0.5f)
    {
        p.cycles.erase (p.cycles.begin());
        alike.erase (alike.begin());
        --spareBefore;
    }

    // The pitch, read back from the cycles.
    const Clock clock (p.cycles);
    double c = 0.0;
    std::vector<float> sharp ((size_t) (p.last - p.first));
    for (int f = p.first; f < p.last; ++f)
    {
        const double period = periodAt (f * hop), reach = std::max (0.008 * rate, 1.25 * period);
        const double a = std::max (p.cycles.front(), f * hop - reach), b = std::min (p.cycles.back(), f * hop + reach);
        c = clock.cycleOf (a, c);
        const double turns = clock.cycleOf (b, c) - c;
        const float was = track.midi[(size_t) f], now = b > a ? hzToMidi ((float) (turns * rate / (b - a))) : was;
        sharp[(size_t) (f - p.first)] = std::abs (now - was) < 0.8f ? now : was;
    }
    std::copy (sharp.begin(), sharp.end(), track.midi.begin() + p.first);
}

// Telling the voice from the breath --------------------------------------------------------------

// Sums a grid over a neighbourhood, a triangle wide in both directions.
template <typename T>
void spread (std::vector<T>& grid, int rows, int width, int acrossRows, int acrossWidth)
{
    std::vector<T> line;
    const auto pass = [&] (T* p, int count, int stride, int reach)
    {
        line.resize ((size_t) count);
        for (int i = 0; i < count; ++i)
        {
            T sum = p[i * stride] * (float) (reach + 1);
            for (int d = 1; d <= reach; ++d)
            {
                const float w = (float) (reach + 1 - d);
                if (i - d >= 0) sum += p[(i - d) * stride] * w;
                if (i + d < count) sum += p[(i + d) * stride] * w;
            }
            line[(size_t) i] = sum;
        }
        for (int i = 0; i < count; ++i)
            p[i * stride] = line[(size_t) i];
    };
    for (int i = 0; i < rows; ++i)
        pass (grid.data() + (size_t) i * (size_t) width, width, 1, acrossWidth);
    for (int k = 0; k < width; ++k)
        pass (grid.data() + k, rows, width, acrossRows);
}

// Leaves in c only what the voice repeats from cycle to cycle. Low harmonics always count as voice.
void keepVoice (Cycles& c, double rate, const std::vector<double>& marks)
{
    const int rows = c.rows, width = c.top + 1;
    if (rows < 4)
        return;
    const double period = (marks.back() - marks.front()) / (rows - 1), f0 = rate / period;
    const int near = std::max (1, std::min (8, (int) std::round (550.0 / f0)));
    const int first = std::max (1, (int) (1500.0 / f0) - near);
    if (first >= c.top)
        return;

    const size_t cells = (size_t) rows * (size_t) width;
    std::vector<Complex> turn (cells), across (cells);
    std::vector<float> power (cells), local (cells);
    for (int i = 0; i < rows; ++i)
    {
        const Complex* now = c.row (i);
        const Complex* next = c.row (std::min (rows - 1, i + 1));
        const Complex* last = c.row (std::max (0, i - 1));
        for (int k = 0; k < width; ++k)
        {
            const size_t at = (size_t) i * (size_t) width + (size_t) k;
            local[at] = std::norm (now[k]) + sure;
            if (i + 1 < rows)
                turn[at] = next[k] * std::conj (now[k]);
            if (i > 0 && i + 1 < rows)
            {
                // Two cycles apart, so that the windows share no samples and noise can't look like voice.
                across[at] = next[k] * std::conj (last[k]);
                power[at] = 0.5f * (std::norm (next[k]) + std::norm (last[k])) + sure;
            }
        }
    }
    spread (turn, rows, width, 2, near);
    spread (across, rows, width, 3, near);
    spread (power, rows, width, 3, near);
    spread (local, rows, width, 0, near);
    for (auto& t : turn)
    {
        const float size = std::abs (t);
        t = size > sure ? t / size : Complex (1.0f, 0.0f);
    }

    constexpr int reach = 4;
    const Cycles raw = c;
    for (int i = 0; i < rows; ++i)
    {
        Complex* out = c.row (i);
        for (int k = first; k < width; ++k)
        {
            const float amount = ramp ((float) (k * f0), 1500.0f, 3000.0f);
            if (amount <= 0.0f)
                continue;
            const auto cell = [&] (int row) { return (size_t) row * (size_t) width + (size_t) k; };
            const auto likeness = [&] (int row)
            {
                const size_t at = cell (std::max (1, std::min (rows - 2, row)));
                return ramp (std::abs (across[at]) / power[at], 0.28f, 1.0f);
            };
            const float voice = likeness (i);

            // Neighbouring cycles, turned to line up, tell the voice from what is only noise. A clean voice needs none of it.
            Complex sum = raw.row (i)[k];
            float weights = 1.0f, squares = 1.0f;
            const float use = 1.0f - ramp (voice, 0.80f, 0.97f);
            if (use > 0.0f)
                for (const int way : { -1, 1 })
                {
                    Complex line (1.0f, 0.0f);
                    float w = use;
                    for (int d = 1; d <= reach; ++d)
                    {
                        const int j = i + way * d;
                        if (j < 0 || j >= rows)
                            break;
                        line *= way > 0 ? std::conj (turn[cell (j - 1)]) : turn[cell (j)];
                        w *= ramp (likeness (j), 0.0f, 0.35f);
                        const float weight = w * (float) (reach + 1 - d) / (float) (reach + 1);
                        sum += raw.row (j)[k] * line * (weight * std::sqrt (local[cell (i)] / local[cell (j)]));
                        weights += weight;
                        squares += weight * weight;
                    }
                }
            const float averaged = weights * weights / squares;
            const float gain = voice / (voice + (1.0f - voice) / averaged + 1e-6f);
            out[k] = raw.row (i)[k] * (1.0f - amount) + sum * (amount * gain / weights);
        }
    }
}

// Moving the harmonics ---------------------------------------------------------------------------

// The vocal tract at one cycle, over its harmonics: how loud, and the phase that belongs to that loudness.
class Tract
{
public:
    void prepare (int size)
    {
        fft.prepare (size);
        re.resize ((size_t) size);
        im.resize ((size_t) size);
    }
    // Takes the power of each harmonic.
    void measure (const float* power, int count)
    {
        top = count;
        loud.resize ((size_t) top + 1);
        phase.resize ((size_t) top + 1);
        float peak = 0.0f;
        for (int k = 1; k <= top; ++k)
            peak = std::max (peak, power[k]);
        const float floor = peak * 1e-9f + sure;
        for (int k = 1; k <= top; ++k)
            loud[(size_t) k] = 0.5f * std::log (power[k] + floor);
        loud[0] = loud[1];

        // Minimum phase, by folding the cepstrum.
        const int size = fft.size(), half = size / 2;
        for (int k = 0; k <= half; ++k)
            re[(size_t) k] = loud[(size_t) std::min (k, top)];
        for (int k = half + 1; k < size; ++k)
            re[(size_t) k] = re[(size_t) (size - k)];
        std::fill (im.begin(), im.end(), 0.0f);
        fft.forward (re.data(), im.data());
        std::fill (im.begin(), im.end(), 0.0f);
        const float scale = 1.0f / (float) size;
        re[0] = 0.0f;
        re[(size_t) half] = 0.0f;
        for (int q = 1; q < half; ++q)
        {
            re[(size_t) q] *= 2.0f * scale;
            re[(size_t) (size - q)] = 0.0f;
        }
        fft.forward (re.data(), im.data());
        for (int k = 0; k <= top; ++k)
            phase[(size_t) k] = im[(size_t) std::min (k, half)];
    }
    float loudAt (float k) const noexcept
    {
        if (k <= 1.0f) return loud[1];
        if (k >= (float) top) return loud[(size_t) top];
        const int i = (int) k;
        const float t = k - (float) i, b = loud[(size_t) i], c = loud[(size_t) i + 1];
        const float a = loud[(size_t) i - 1], d = loud[(size_t) std::min (top, i + 2)];
        const float v = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
        return std::max (std::min (b, c) - 0.7f, std::min (std::max (b, c) + 0.7f, v));     // a peak between harmonics, not a wild one
    }
    float phaseAt (float k) const noexcept
    {
        if (k <= 0.0f) return phase[0];
        if (k >= (float) top) return phase[(size_t) top];
        const int i = (int) k;
        return phase[(size_t) i] + (k - (float) i) * (phase[(size_t) i + 1] - phase[(size_t) i]);
    }

private:
    hiccup::SplitFft fft;
    std::vector<float> re, im, loud, phase;
    int top = 0;
};

constexpr double tractTime = 0.012;     // seconds to each side

// How much the ear makes of a frequency, roughly.
float ear (float hz) noexcept
{
    const float f2 = hz * hz;
    const float a = 148693636.0f * f2 * f2 / ((f2 + 424.36f) * std::sqrt ((f2 + 11599.29f) * (f2 + 544496.41f)) * (f2 + 148693636.0f));
    return a * a;
}

// One cycle as sound, with a little of its start copied to its end for the reader.
class Table
{
public:
    static constexpr int extra = 16;
    void prepare (int points)
    {
        size = points;
        fft.prepare (size);
        re.resize ((size_t) size);
        im.resize ((size_t) size);
        wave.assign ((size_t) (size + extra), 0.0f);
    }
    void make (const Complex* harmonic, int top)
    {
        std::fill (re.begin(), re.end(), 0.0f);
        std::fill (im.begin(), im.end(), 0.0f);
        for (int k = 1; k <= std::min (top, size / 2 - 1); ++k)
        {
            re[(size_t) k] = harmonic[k].real();
            im[(size_t) k] = harmonic[k].imag();
        }
        fft.forward (im.data(), re.data());     // backwards, and only one side of the spectrum, so the real part is the sound
        std::copy (re.begin(), re.end(), wave.begin());
        std::copy (re.begin(), re.begin() + extra, wave.begin() + size);
    }
    float at (double cycle) const noexcept
    {
        return tableReader().readLoop (wave.data(), size - 1, (cycle - std::floor (cycle)) * size);
    }

private:
    int size = 0;
    hiccup::SplitFft fft;
    std::vector<float> re, im, wave;
};

std::vector<float> lowpass (const std::vector<float>& x, double cut, double rate)
{
    const int half = (int) std::round (rate * 0.0012), n = (int) x.size();
    std::vector<float> h ((size_t) half + 1), y ((size_t) n);
    double sum = 0.0;
    for (int i = 0; i <= half; ++i)
    {
        const double t = 2.0 * cut / rate * i, s = i == 0 ? 1.0 : std::sin (pi * t) / (pi * t);
        const double v = s * hann ((double) i / (half + 1));
        h[(size_t) i] = (float) v;
        sum += i == 0 ? v : 2.0 * v;
    }
    for (auto& v : h)
        v = (float) (v / sum);
    for (int i = 0; i < n; ++i)
    {
        float acc = h[0] * x[(size_t) i];
        for (int t = 1; t <= half; ++t)
            acc += h[(size_t) t] * ((i >= t ? x[(size_t) (i - t)] : 0.0f) + (i + t < n ? x[(size_t) (i + t)] : 0.0f));
        y[(size_t) i] = acc;
    }
    return y;
}
} // namespace

std::vector<Phrase> findPhrases (const float* x, int n, double rate, Track& track, const Progress& progress)
{
    std::vector<Phrase> phrases;
    const int nf = track.frames();
    for (int f = 0; f < nf;)
    {
        if (! track.voiced (f)) { ++f; continue; }
        Phrase p;
        p.first = f;
        while (f < nf && track.voiced (f))
            ++f;
        p.last = f;
        phrases.push_back (std::move (p));
    }
    const double hop = track.hop * rate;
    double busy = 0.0;
    for (size_t i = 0; i < phrases.size(); ++i)
    {
        if (progress && ! progress ((float) phrases[i].first / (float) nf))
            return {};
        const double next = i + 1 < phrases.size() ? 0.5 * (phrases[i].last + phrases[i + 1].first) * hop : (double) n;
        findCycles (x, n, rate, track, phrases[i], busy, next);
        busy = phrases[i].cycles.empty() ? next : std::max (next, phrases[i].cycles.back());
    }
    phrases.erase (std::remove_if (phrases.begin(), phrases.end(), [] (const Phrase& p) { return p.cycles.empty(); }), phrases.end());
    if (progress)
        progress (1.0f);
    return phrases;
}

void rangeOf (const Phrase& p, int n, int& from, int& to)
{
    from = std::max (0, (int) std::ceil (p.cycles.front()));
    to = std::max (from, std::min (n, (int) std::floor (p.cycles.back())));
}

void renderPhrase (const float* x, int n, double rate, const Track& track, const Phrase& p, const float* shift, const float* formant, float* out)
{
    int from = 0, to = 0;
    rangeOf (p, n, from, to);
    std::copy (x + from, x + to, out);
    bool changed = false;
    for (int f = p.first; f < p.last && ! changed; ++f)
        changed = std::abs (shift[f]) > 0.002f || std::abs (formant[f]) > 0.002f;
    const int length = to - from;
    if (! changed || length < 8)
        return;

    const auto& marks = p.cycles;
    const Clock clock (marks);
    const double hop = track.hop * rate;
    auto voice = analyse (x, n, rate, marks, 0.49 * rate);
    keepVoice (voice, rate, marks);
    const int rows = voice.rows;

    // The position in the cycle for every sample, as sung and as it will be.
    std::vector<double> sung ((size_t) length), moved ((size_t) length);
    double at = 0.0, last = 0.0, now = 0.0;
    for (int i = 0; i < length; ++i)
    {
        at = clock.cycleOf (from + i, at);
        const double ratio = std::exp2 (valueAt (shift, p, (from + i) / hop) / 12.0);
        now += i == 0 ? at : (at - last) * ratio;
        last = at;
        sung[(size_t) i] = at;
        moved[(size_t) i] = now;
    }

    // Harmonics at the new pitch, one row for each cycle.
    int size = 256;
    while (size < 4 * (voice.top + 1))
        size <<= 1;
    Cycles next = voice;
    Tract tract;
    tract.prepare (std::max (64, voice.size));
    std::vector<float> hold ((size_t) rows, 0.0f), power ((size_t) voice.top + 1);
    for (int i = 0; i < rows; ++i)
    {
        const double frame = marks[(size_t) i] / hop;
        const double hz = rate / clock.slope (i);
        const float up = std::exp2 (valueAt (shift, p, frame) / 12.0f), wide = std::exp2 (valueAt (formant, p, frame) / 12.0f);
        const int count = std::max (1, std::min (voice.top, (int) (0.49 * rate / hz)));
        const Complex* a = voice.row (i);
        Complex* b = next.row (i);
        // Seen over a few cycles, because the tract moves slowly, and noise in one harmonic must not end up on another.
        const int reach = std::max (1, (int) std::round (tractTime * hz));
        std::fill (power.begin(), power.end(), 0.0f);
        float weights = 0.0f;
        for (int j = std::max (0, i - reach); j <= std::min (rows - 1, i + reach); ++j)
        {
            const float w = hann ((double) (j - i) / (reach + 1));
            const Complex* other = voice.row (j);
            for (int k = 1; k <= count; ++k)
                power[(size_t) k] += w * std::norm (other[k]);
            weights += w;
        }
        for (auto& v : power)
            v /= weights;
        tract.measure (power.data(), count);
        float was = sure, is = sure;
        std::fill (b, b + voice.top + 1, Complex());
        for (int k = 1; k <= voice.top; ++k)
        {
            const float here = (float) k * up, seat = here / wide;      // where this harmonic lands, in harmonics of the old pitch
            if (k <= count)
                was += std::norm (a[k]) * ear ((float) (k * hz));
            if (here > (float) count || k > count)
                continue;
            const float turn = tract.phaseAt (seat) - tract.phaseAt ((float) k);
            b[k] = a[k] * std::polar (std::exp (tract.loudAt (seat) - tract.loudAt ((float) k)), turn);
            is += std::norm (b[k]) * ear (here * (float) hz);
        }
        hold[(size_t) i] = std::max (-0.35f, std::min (0.35f, 0.5f * std::log (was / is)));
    }
    // The note stays as loud as it was. Slowly, so that vibrato keeps its shimmer.
    for (int i = 0; i < rows; ++i)
    {
        const int reach = std::max (2, (int) (0.05 * rate / clock.slope (i)));
        float sum = 0.0f, weight = 0.0f;
        for (int j = std::max (0, i - reach); j <= std::min (rows - 1, i + reach); ++j)
        {
            const float w = hann ((double) (j - i) / (reach + 1));
            sum += w * hold[(size_t) j];
            weight += w;
        }
        const float gain = std::exp (sum / weight);
        for (int k = 1; k <= next.top; ++k)
            next.row (i)[k] *= gain;
    }

    // Play both rows of cycles: at the sung pitch to find what isn't voice, and at the new one to be heard.
    std::vector<float> rest ((size_t) length), wet ((size_t) length);
    Table old[2], fresh[2];
    for (auto* t : { &old[0], &old[1], &fresh[0], &fresh[1] })
        t->prepare (size);
    int loaded = -1;
    for (int i = 0; i < length; ++i)
    {
        const int c = std::max (0, std::min (rows - 2, (int) std::floor (sung[(size_t) i])));
        while (loaded < c)
        {
            ++loaded;
            if (loaded == 0)
            {
                old[0].make (voice.row (0), voice.top);
                fresh[0].make (next.row (0), next.top);
            }
            old[(loaded + 1) & 1].make (voice.row (loaded + 1), voice.top);
            fresh[(loaded + 1) & 1].make (next.row (loaded + 1), next.top);
        }
        const float w = hann (sung[(size_t) i] - c), v = 1.0f - w;
        rest[(size_t) i] = x[from + i] - (w * old[c & 1].at (sung[(size_t) i]) + v * old[(c + 1) & 1].at (sung[(size_t) i]));
        wet[(size_t) i] = w * fresh[c & 1].at (moved[(size_t) i]) + v * fresh[(c + 1) & 1].at (moved[(size_t) i]);
    }

    // The rest stays where it is, except low down, where it is the roughness of the voice itself and
    // has to come along. Rumble below the voice stays as well.
    auto rough = lowpass (rest, 2200.0, rate);
    {
        std::vector<double> sums ((size_t) length + 1, 0.0);
        for (int i = 0; i < length; ++i)
            sums[(size_t) i + 1] = sums[(size_t) i] + rough[(size_t) i];
        std::vector<float> deep ((size_t) length);
        for (int i = 0; i < length; ++i)
        {
            const int reach = std::max (2, (int) clock.slope ((int) sung[(size_t) i]));
            const int a = std::max (0, i - reach), b = std::min (length, i + reach + 1);
            deep[(size_t) i] = (float) ((sums[(size_t) b] - sums[(size_t) a]) / (b - a));
        }
        for (int i = 0; i < length; ++i)
            rough[(size_t) i] -= deep[(size_t) i];
    }
    const auto readRough = [&] (double time)
    {
        const double t = time - from;
        const int i = (int) std::floor (t);
        if (i < 1 || i + 2 >= length)
            return 0.0f;
        const float u = (float) (t - i), a = rough[(size_t) i - 1], b = rough[(size_t) i], c = rough[(size_t) i + 1], d = rough[(size_t) i + 2];
        return b + 0.5f * u * (c - a + u * (2.0f * a - 5.0f * b + 4.0f * c - d + u * (3.0f * (b - c) + d - a)));
    };

    const float fade = (float) std::max (8.0, std::min (0.004 * rate, length * 0.25));
    for (int i = 0; i < length; ++i)
    {
        // The nearest cycle with the same position in it.
        const double apart = sung[(size_t) i] - moved[(size_t) i], m = std::floor (apart);
        const float w = hann (apart - m);
        const double c0 = moved[(size_t) i] + m;
        float carried = w * readRough (clock.timeOf (c0));
        if (w < 1.0f)
            carried += (1.0f - w) * readRough (clock.timeOf (c0 + 1.0));
        const float all = wet[(size_t) i] + rest[(size_t) i] - rough[(size_t) i] + carried;
        const float edge = std::min (1.0f, ((float) std::min (i, length - 1 - i) + 0.5f) / fade);
        const float mask = 0.5f - 0.5f * std::cos ((float) pi * edge);
        out[i] = x[from + i] + mask * (all - x[from + i]);
    }
}
} // namespace conservative
