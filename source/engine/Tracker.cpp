// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Tracker.h"

#include "Sinc.h"

#include <hiccup/Fft.h>

#include <algorithm>
#include <limits>

namespace conservative
{
namespace
{
constexpr float none = std::numeric_limits<float>::quiet_NaN();

struct Candidate { float lag, value; };

// Keeps the range that carries pitch, at about 24 kHz. Rumble below 55 Hz goes first.
std::vector<float> thin (const float* x, int n, double rate, double& rateOut)
{
    const int factor = std::max (1, (int) std::round (rate / 24000.0));
    rateOut = rate / factor;
    const double cut = std::min (5200.0, rateOut * 0.43) / rate;
    const int half = 16 * factor;
    std::vector<float> h ((size_t) (2 * half + 1));
    double sum = 0.0;
    for (int i = -half; i <= half; ++i)
    {
        const double t = 2.0 * cut * i, s = i == 0 ? 1.0 : std::sin (pi * t) / (pi * t);
        const double w = 0.42 + 0.5 * std::cos (pi * i / half) + 0.08 * std::cos (2.0 * pi * i / half);
        h[(size_t) (i + half)] = (float) (s * w);
        sum += s * w;
    }
    for (auto& v : h)
        v = (float) (v / sum);

    std::vector<float> steady ((size_t) n), out ((size_t) (n / factor));
    const float pole = (float) std::exp (-2.0 * pi * 55.0 / rate);
    float lastIn = 0.0f, last = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        last = x[i] - lastIn + pole * last;
        lastIn = x[i];
        steady[(size_t) i] = last;
    }
    for (int i = 0; i < (int) out.size(); ++i)
    {
        const int c = i * factor, a = std::max (-half, -c), b = std::min (half, n - 1 - c);
        float acc = 0.0f;
        for (int t = a; t <= b; ++t)
            acc += h[(size_t) (t + half)] * steady[(size_t) (c + t)];
        out[(size_t) i] = acc;
    }
    return out;
}

// Drops blips, closes pinholes, and takes out single wild frames.
void tidy (Track& track)
{
    const int nf = track.frames();
    auto smooth = track.midi;
    for (int f = 1; f + 1 < nf; ++f)
        if (track.voiced (f - 1) && track.voiced (f) && track.voiced (f + 1))
        {
            const float a = track.midi[(size_t) f - 1], b = track.midi[(size_t) f], c = track.midi[(size_t) f + 1];
            smooth[(size_t) f] = std::max (std::min (a, b), std::min (std::max (a, b), c));
        }
    track.midi = smooth;

    const int shortest = (int) std::round (0.030 / track.hop), gap = (int) std::round (0.015 / track.hop);
    for (int f = 0; f < nf;)
    {
        const bool sung = track.voiced (f);
        int e = f;
        while (e < nf && track.voiced (e) == sung)
            ++e;
        if (sung && e - f < shortest)
            std::fill (track.midi.begin() + f, track.midi.begin() + e, none);
        f = e;
    }
    for (int f = 0; f < nf;)
    {
        if (track.voiced (f)) { ++f; continue; }
        int e = f;
        while (e < nf && ! track.voiced (e))
            ++e;
        if (f > 0 && e < nf && e - f <= gap)
        {
            const float a = track.midi[(size_t) f - 1], b = track.midi[(size_t) e];
            if (std::abs (a - b) < 1.5f)
                for (int i = f; i < e; ++i)
                    track.midi[(size_t) i] = a + (b - a) * (float) (i - f + 1) / (float) (e - f + 1);
        }
        f = e;
    }
}
} // namespace

Track trackPitch (const float* x, int n, double rate, const Progress& progress)
{
    Track track;
    double fa = rate;
    const auto sig = thin (x, n, rate, fa);
    const int na = (int) sig.size();

    const int longest = (int) std::ceil (fa / 65.0), shortest = std::max (2, (int) std::floor (fa / 1500.0));
    const int window = (int) std::round (fa * 0.021), span = window + longest + 1;
    int size = 1;
    while (size < span + 1)
        size <<= 1;
    hiccup::SplitFft fft;
    fft.prepare (size);

    const int nf = (int) std::floor ((double) n / rate / track.hop) + 1;
    track.midi.assign ((size_t) nf, none);
    track.level.assign ((size_t) nf, -120.0f);

    std::vector<float> re ((size_t) size), im ((size_t) size), cr ((size_t) size), ci ((size_t) size);
    std::vector<float> buf ((size_t) span), curve ((size_t) longest + 2);
    std::vector<std::vector<Candidate>> found ((size_t) nf);
    const int centre = (window + longest / 3) / 2;

    for (int f = 0; f < nf; ++f)
    {
        if (progress && (f & 1023) == 0 && ! progress ((float) f / (float) nf))
            return {};

        const int start = (int) std::round (f * track.hop * fa) - centre;
        for (int j = 0; j < span; ++j)
            buf[(size_t) j] = start + j >= 0 && start + j < na ? sig[(size_t) (start + j)] : 0.0f;

        double e0 = 0.0;
        for (int j = 0; j < window; ++j)
            e0 += (double) buf[(size_t) j] * buf[(size_t) j];
        track.level[(size_t) f] = (float) (10.0 * std::log10 (e0 / window + 1e-12));
        if (e0 / window < 1e-9)
            continue;

        // One transform for both halves of the correlation: the short window rides in the real
        // part, the long one in the imaginary part.
        std::fill (re.begin(), re.end(), 0.0f);
        std::fill (im.begin(), im.end(), 0.0f);
        std::copy (buf.begin(), buf.begin() + window, re.begin());
        std::copy (buf.begin(), buf.end(), im.begin());
        fft.forward (re.data(), im.data());
        for (int k = 0; k < size; ++k)
        {
            const size_t a = (size_t) k, b = (size_t) ((size - k) & (size - 1));
            const float sr = 0.5f * (re[a] + re[b]), si = 0.5f * (im[a] - im[b]);
            const float lr = 0.5f * (im[a] + im[b]), li = 0.5f * (re[b] - re[a]);
            cr[a] = sr * lr + si * li;
            ci[a] = sr * li - si * lr;
        }
        fft.forward (ci.data(), cr.data());

        double e = e0, running = 0.0;
        curve[0] = 1.0f;
        for (int lag = 1; lag <= longest; ++lag)
        {
            const double in = buf[(size_t) (window + lag - 1)], out = buf[(size_t) (lag - 1)];
            e += in * in - out * out;
            const double d = std::max (0.0, e0 + e - 2.0 * (double) cr[(size_t) lag] / size);
            running += d;
            curve[(size_t) lag] = running > 0.0 ? (float) (d * lag / running) : 1.0f;
        }

        auto& list = found[(size_t) f];
        for (int lag = shortest + 1; lag < longest; ++lag)
        {
            const float a = curve[(size_t) lag - 1], b = curve[(size_t) lag], c = curve[(size_t) lag + 1];
            if (b >= 0.62f || b > a || b > c)
                continue;
            const float den = a - 2.0f * b + c;
            const float off = std::abs (den) > 1e-9f ? std::max (-0.5f, std::min (0.5f, 0.5f * (a - c) / den)) : 0.0f;
            list.push_back ({ (float) lag + off, std::max (0.0f, b - 0.25f * (a - c) * off) });
        }

        // A period repeats at twice and three times its lag. Where a shorter lag explains the sound
        // nearly as well, the longer one is an octave too low.
        for (auto& c : list)
            for (const auto& s : list)
            {
                const float times = c.lag / s.lag, whole = std::round (times);
                if (whole >= 2.0f && std::abs (times - whole) < 0.04f * whole && s.value < c.value + 0.14f)
                {
                    c.value += 0.18f;
                    break;
                }
            }
        if (list.size() > 8)
        {
            std::partial_sort (list.begin(), list.begin() + 8, list.end(), [] (const Candidate& p, const Candidate& q) { return p.value < q.value; });
            list.resize (8);
        }
    }

    // The loud part of the recording sets what counts as quiet.
    auto sorted = track.level;
    const auto loud = sorted.begin() + (long) ((sorted.size() - 1) * 95 / 100);
    std::nth_element (sorted.begin(), loud, sorted.end());
    const float reference = *loud;

    constexpr float turn = 0.22f, leap = 1.1f, low = 0.035f;     // what it costs to start or stop, to jump, and to be deep
    const auto silence = [&] (int f)
    {
        const float below = track.level[(size_t) f] - reference;
        return 0.40f * std::max (0.0f, std::min (1.0f, (below + 48.0f) / 12.0f));
    };
    const auto cost = [&] (const Candidate& c) { return c.value + low * std::log2 (c.lag / (float) shortest); };

    std::vector<std::vector<short>> from ((size_t) nf);
    std::vector<float> before { 0.0f }, now;
    for (int f = 0; f < nf; ++f)
    {
        const auto& list = found[(size_t) f];
        now.assign (list.size() + 1, 0.0f);
        from[(size_t) f].assign (list.size() + 1, 0);
        for (size_t s = 0; s < now.size(); ++s)
        {
            float best = 1e30f;
            for (size_t p = 0; p < before.size(); ++p)
            {
                float move = 0.0f;
                if ((s == 0) != (p == 0))
                    move = turn;
                else if (s > 0)
                    move = leap * std::abs (std::log2 (list[s - 1].lag / found[(size_t) f - 1][p - 1].lag));
                if (before[p] + move < best)
                {
                    best = before[p] + move;
                    from[(size_t) f][s] = (short) p;
                }
            }
            now[s] = best + (s == 0 ? silence (f) : cost (list[s - 1]));
        }
        before.swap (now);
    }
    int s = (int) (std::min_element (before.begin(), before.end()) - before.begin());
    for (int f = nf - 1; f >= 0; --f)
    {
        if (s > 0)
            track.midi[(size_t) f] = hzToMidi ((float) fa / found[(size_t) f][(size_t) s - 1].lag);
        s = from[(size_t) f][(size_t) s];
    }

    tidy (track);
    if (progress)
        progress (1.0f);
    return track;
}
} // namespace conservative
