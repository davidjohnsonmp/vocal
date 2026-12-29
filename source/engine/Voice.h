// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Changes the pitch of a sung phrase and leaves the rest of the voice as it was.
//
// A sung sound is a wave that repeats, and changes a little each time. Phrase holds where every
// cycle starts, to a small part of a sample. Rendering looks at each cycle as a spectrum of
// harmonics (the local sound), moves those to the new pitch under the vocal tract's own
// resonances, and plays the row of cycles through at the new speed, sliding from one to the
// next. What doesn't repeat (breath, air, consonants) is told apart first and stays where it was.
#pragma once

#include "Tracker.h"

#include <vector>

namespace conservative
{
struct Phrase
{
    int first = 0, last = 0;        // frames of the track, last one not included
    std::vector<double> cycles;     // where each cycle of the voice starts, in samples
};

// Cuts the recording into phrases and finds every cycle in them. Also sharpens the track's
// pitch to about a cent, by how the harmonics turn from one cycle to the next.
std::vector<Phrase> findPhrases (const float* x, int n, double rate, Track& track, const Progress& progress = {});

// The samples that belong to a phrase. No two phrases share any.
void rangeOf (const Phrase&, int n, int& from, int& to);

// Fills out with the samples of rangeOf at their new pitch. shift and formant are in semitones, one value per frame
// of the track. A phrase without changes comes out bit for bit. For stereo, call it once for each side.
void renderPhrase (const float* x, int n, double rate, const Track&, const Phrase&, const float* shift, const float* formant, float* out);
} // namespace conservative
