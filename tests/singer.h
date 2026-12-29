// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A singer whose pitch and vowel are known exactly.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <random>
#include <vector>

using Audio = std::vector<float>;
constexpr double pi = 3.14159265358979323846;
const double none = std::numeric_limits<double>::quiet_NaN();     // not singing

// Gives the same numbers on every system, which the standard library's distributions don't.
struct Dice
{
    explicit Dice (unsigned seed) : r (seed) {}
    double even() { return (double) r() / 4294967296.0; }
    double bell() { return std::sqrt (-2.0 * std::log (even() + 1.0e-12)) * std::cos (2.0 * pi * even()); }
    std::mt19937 r;
};

// How loud the mouth lets a frequency out: an "ah".
inline double mouth (double hz, double wide = 1.0)
{
    const double f = hz / wide;
    double a = 0.0;
    for (const auto& p : { std::array<double, 3> { 700, 110, 1.0 }, { 1150, 120, 0.6 }, { 2700, 180, 0.35 }, { 3500, 250, 0.2 }, { 5200, 700, 0.08 } })
        a += p[2] / (1.0 + std::pow ((f - p[0]) / p[1], 2.0));
    return (a + 0.004) / (1.0 + std::pow (f / 3000.0, 2.0));
}

using Line = std::function<double (double)>;        // seconds to MIDI, or NaN for silence
inline Audio sing (double rate, double seconds, const Line& pitch, double breath = 0.0, double wide = 1.0)
{
    Audio a ((size_t) (seconds * rate));
    Dice dice (7);
    double cycle = 0.0, level = 0.0, air = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const double m = pitch ((double) i / rate);
        const bool on = ! std::isnan (m);
        level += ((on ? 1.0 : 0.0) - level) * (1.0 - std::exp (-1.0 / (0.008 * rate)));
        if (on)
        {
            const double hz = 440.0 * std::exp2 ((m - 69.0) / 12.0);
            cycle += hz / rate;
            double s = 0.0;
            for (int k = 1; k * hz < std::min (10000.0, 0.45 * rate); ++k)
                s += mouth (k * hz, wide) * std::sin (2.0 * pi * k * cycle + 0.9 * k * k * 0.07);
            a[i] = (float) (0.25 * level * s);
        }
        air += 0.3 * (dice.bell() - air);
        a[i] += (float) (breath * level * (dice.bell() - air));
    }
    return a;
}
