// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Finds the sung pitch of a whole recording: YIN candidates for every 5 ms, joined by the
// path that makes the most sense from start to finish (Viterbi).
#pragma once

#include <cmath>
#include <functional>
#include <vector>

namespace conservative
{
// Pitch is counted in MIDI notes everywhere: 69 is A4 at 440 Hz, and 0.01 is a cent.
inline float hzToMidi (float hz) noexcept { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }
inline float midiToHz (float m) noexcept { return 440.0f * std::exp2 ((m - 69.0f) / 12.0f); }

struct Track
{
    double hop = 0.005;             // seconds between frames; frame i sits at i * hop
    std::vector<float> midi;        // NaN where nothing is sung
    std::vector<float> level;       // dB

    int frames() const noexcept { return (int) midi.size(); }
    bool voiced (int i) const noexcept { return i >= 0 && i < frames() && ! std::isnan (midi[(size_t) i]); }
};

using Progress = std::function<bool (float)>;     // 0 to 1. Return false to give up

Track trackPitch (const float* x, int n, double rate, const Progress& progress = {});
} // namespace conservative
