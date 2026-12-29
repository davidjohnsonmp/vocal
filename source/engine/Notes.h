// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The melody as notes that can be moved. Inside a note the pitch has three parts, each with a
// control of its own: the centre, the drift (slow wander) and the modulation (vibrato).
#pragma once

#include "Tracker.h"

#include <vector>

namespace conservative
{
struct Note
{
    int start = 0, end = 0;     // frames of the track, end not included
    float centre = 60.0f;       // the pitch the ear hears for the whole note, as sung
    float shift = 0.0f;         // semitones
    float modulation = 1.0f;    // 1 as sung, 0 none
    float drift = 1.0f;         // 1 as sung, 0 none
    float formant = 0.0f;       // semitones
    float gain = 0.0f;          // dB

    float pitch() const noexcept { return centre + shift; }
    bool operator== (const Note& o) const noexcept
    {
        return start == o.start && end == o.end && centre == o.centre && shift == o.shift && modulation == o.modulation
            && drift == o.drift && formant == o.formant && gain == o.gain;
    }
};
using Notes = std::vector<Note>;

// What the renderer needs, one value per frame.
struct Curves
{
    std::vector<float> shift, formant;      // semitones
    std::vector<float> gain;                // dB
};

struct Scale { const char* name; int mask; };       // bit 0 is the root
const std::vector<Scale>& scales();                 // projects store the index, so only add at the end
struct Key { int root = 0, scale = 0; };

float snap (float midi, Key) noexcept;              // the nearest pitch in the key
Key guessKey (const Notes&);                        // major or minor, from how long each pitch is sung

Notes findNotes (const Track&);
Curves makeCurves (const Track&, const Notes&);
float centreOf (const Track&, int start, int end);

// Melodyne's Correct Pitch: how far to take the centres to the key, and how much drift to take out. 0 to 1.
void correctPitch (Notes&, const std::vector<int>& which, float centre, float drift, Key);

bool canSplit (const Note&, int frame) noexcept;
bool splitNote (Notes&, const Track&, int note, int frame);     // the pitch that is heard stays the same
bool canMerge (const Notes&, int note) noexcept;                // with the one after it
bool mergeNote (Notes&, const Track&, int note);
} // namespace conservative
