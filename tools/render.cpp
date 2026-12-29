// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// conservative-render in.wav out.wav [semitones|key] [vibrato %] [drift %] [formant]
//
// Give a number to move everything by that much, or a key such as "A minor" or "chromatic" to put every note right.
#include "Notes.h"
#include "Voice.h"

#include <hiccup/WavFile.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

using namespace conservative;

int main (int argc, char** argv)
{
    hiccup::wav::Audio audio;
    if (argc < 3 || ! hiccup::wav::readWav (argv[1], audio) || audio.samples.empty())
    {
        std::fprintf (stderr, "usage: conservative-render in.wav out.wav [semitones|key] [vibrato %%] [drift %%] [formant]\n");
        return 1;
    }
    const auto word = [&] (int i, const char* d) { return std::string (argc > i ? argv[i] : d); };
    auto middle = audio.samples[0];
    const int n = (int) middle.size();
    for (size_t c = 1; c < audio.samples.size(); ++c)
        for (int i = 0; i < n; ++i)
            middle[(size_t) i] += audio.samples[c][(size_t) i];
    auto track = trackPitch (middle.data(), n, audio.rate);
    const auto phrases = findPhrases (middle.data(), n, audio.rate, track);
    auto notes = findNotes (track);

    auto what = word (3, "0");
    std::transform (what.begin(), what.end(), what.begin(), [] (unsigned char c) { return (char) std::tolower (c); });
    const char* const roots[] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    Key key = guessKey (notes);
    std::printf ("%d notes, sounds like %s %s\n", (int) notes.size(), roots[key.root], scales()[(size_t) key.scale].name);
    bool named = what == "auto" || what == "chromatic";
    if (what == "chromatic")
        key = {};
    for (int r = 0; r < 12; ++r)
        for (int s = 0; s < (int) scales().size(); ++s)
        {
            std::string name = std::string (roots[r]) + " " + scales()[(size_t) s].name;
            std::transform (name.begin(), name.end(), name.begin(), [] (unsigned char c) { return (char) std::tolower (c); });
            if (name == what)
            {
                key = { r, s };
                named = true;
            }
        }
    for (auto& note : notes)
    {
        note.shift = named ? snap (note.centre, key) - note.centre : (float) std::atof (what.c_str());
        note.modulation = (float) std::atof (word (4, "100").c_str()) * 0.01f;
        note.drift = (float) std::atof (word (5, "100").c_str()) * 0.01f;
        note.formant = (float) std::atof (word (6, "0").c_str());
    }
    const auto curves = makeCurves (track, notes);
    for (auto& side : audio.samples)
    {
        const auto x = side;
        for (const auto& p : phrases)
        {
            int from = 0, to = 0;
            rangeOf (p, n, from, to);
            renderPhrase (x.data(), n, audio.rate, track, p, curves.shift.data(), curves.formant.data(), side.data() + from);
        }
    }
    if (hiccup::wav::writeWav (argv[2], audio))
        return 0;
    std::fprintf (stderr, "can't write %s\n", argv[2]);
    return 1;
}
