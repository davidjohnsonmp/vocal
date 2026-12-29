// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Reading a signal between its samples. A windowed sinc, tabled.
#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace conservative
{
inline constexpr double pi = 3.14159265358979323846;

template <int taps, int steps = 512>
class SincReader
{
public:
    // passband is where the kernel cuts, as a part of the Nyquist frequency.
    explicit SincReader (double passband)
    {
        const double beta = taps >= 24 ? 9.0 : 7.0, i0 = bessel (beta);
        for (int s = 0; s <= steps; ++s)
        {
            const double frac = (double) s / steps;
            double sum = 0.0;
            for (int t = 0; t < taps; ++t)
            {
                const double d = (double) (t - taps / 2 + 1) - frac, u = d / (taps / 2);
                const double w = std::abs (u) >= 1.0 ? 0.0 : bessel (beta * std::sqrt (1.0 - u * u)) / i0;
                const double x = pi * passband * d;
                const double v = (std::abs (x) < 1e-9 ? 1.0 : std::sin (x) / x) * w;
                table[(size_t) (s * taps + t)] = (float) v;
                sum += v;
            }
            for (int t = 0; t < taps; ++t)
                table[(size_t) (s * taps + t)] /= (float) sum;
        }
    }

    // Reads x at a position between samples. Outside the signal is silence.
    float read (const float* x, int n, double at) const noexcept
    {
        const int base = (int) std::floor (at);
        float f = 0.0f;
        const float* k0 = kernel (at - base, f);
        const float* k1 = k0 + taps;
        const int first = base - taps / 2 + 1;
        float a = 0.0f, b = 0.0f;
        if (first >= 0 && first + taps <= n)
        {
            const float* p = x + first;
            for (int t = 0; t < taps; ++t) { a += p[t] * k0[t]; b += p[t] * k1[t]; }
        }
        else
            for (int t = 0; t < taps; ++t)
                if (const int i = first + t; i >= 0 && i < n) { a += x[i] * k0[t]; b += x[i] * k1[t]; }
        return a + f * (b - a);
    }

    // Reads a table that repeats. The table carries taps extra points at its end, a copy of its start.
    float readLoop (const float* x, int mask, double at) const noexcept
    {
        const double fl = std::floor (at);
        float f = 0.0f;
        const float* k0 = kernel (at - fl, f);
        const float* k1 = k0 + taps;
        const float* p = x + (((int) fl - taps / 2 + 1) & mask);
        float a = 0.0f, b = 0.0f;
        for (int t = 0; t < taps; ++t) { a += p[t] * k0[t]; b += p[t] * k1[t]; }
        return a + f * (b - a);
    }

private:
    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }
    const float* kernel (double frac, float& blend) const noexcept
    {
        const double s = frac * steps;
        const int i = s >= steps ? steps - 1 : (int) s;
        blend = (float) (s - i);
        return table.data() + i * taps;
    }

    std::array<float, (size_t) ((steps + 1) * taps)> table {};
};
} // namespace conservative
