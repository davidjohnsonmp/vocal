// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Notes.h"
#include "Voice.h"
#include "singer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <limits>
#include <string>

using namespace conservative;

namespace
{
int failures = 0;
void check (bool ok, const std::string& what)
{
    failures += ok ? 0 : 1;
    std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
}
std::string num (double v, int places = 2)
{
    char text[32];
    std::snprintf (text, sizeof text, "%.*f", places, v);
    return text;
}

struct Take
{
    double rate;
    Audio audio;
    Track track;
    std::vector<Phrase> phrases;
    Notes notes;
    Take (Audio a, double r) : rate (r), audio (std::move (a))
    {
        const int n = (int) audio.size();
        track = trackPitch (audio.data(), n, rate);
        phrases = findPhrases (audio.data(), n, rate, track);
        notes = findNotes (track);
    }
    Audio render() const
    {
        const auto c = makeCurves (track, notes);
        Audio out = audio;
        for (const auto& p : phrases)
        {
            int from = 0, to = 0;
            rangeOf (p, (int) audio.size(), from, to);
            renderPhrase (audio.data(), (int) audio.size(), rate, track, p, c.shift.data(), c.formant.data(), out.data() + from);
        }
        return out;
    }
};

// Middle error and worst error, in cents, away from the ends of each voiced stretch.
std::pair<double, double> compare (const Track& t, const Line& truth, int rim = 8)
{
    std::vector<double> e;
    for (int i = rim; i + rim < t.frames(); ++i)
    {
        bool inside = true;
        for (int j = -rim; j <= rim && inside; ++j)
            inside = t.voiced (i + j) && ! std::isnan (truth ((i + j) * t.hop));
        if (inside)
            e.push_back (100.0 * std::abs (t.midi[(size_t) i] - truth (i * t.hop)));
    }
    if (e.empty())
        return { 1e9, 1e9 };
    std::sort (e.begin(), e.end());
    return { e[e.size() / 2], e.back() };
}

double power (const Audio& a, size_t from, size_t to)
{
    double s = 0.0;
    for (size_t i = from; i < std::min (to, a.size()); ++i)
        s += (double) a[i] * a[i];
    return s / (double) std::max<size_t> (1, to - from);
}

// The size of one frequency, by Hann-windowed correlation.
double tone (const Audio& a, double rate, double from, double length, double hz)
{
    double re = 0.0, im = 0.0;
    const int n = (int) (length * rate), at = (int) (from * rate);
    for (int i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * pi * i / n), p = 2.0 * pi * hz * i / rate;
        re += w * a[(size_t) (at + i)] * std::cos (p);
        im += w * a[(size_t) (at + i)] * std::sin (p);
    }
    return 4.0 / n * std::sqrt (re * re + im * im);
}
double db (double v) { return 20.0 * std::log10 (v + 1e-12); }

double hzOf (double midi) { return 440.0 * std::exp2 ((midi - 69.0) / 12.0); }

void tracking()
{
    const Line line = [] (double t) { return t < 0.2 || t > 2.2 ? none : 57.0 + 0.4 * std::sin (2.0 * pi * 5.5 * t); };
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const Take take (sing (rate, 2.4, line), rate);
        const auto [middle, worst] = compare (take.track, line);
        check (middle < 1.0 && worst < 6.0, "Tracks vibrato at " + num (rate, 0) + " Hz to " + num (middle) + " cents (worst " + num (worst) + ")");
    }
    for (const double midi : { 40.0, 52.0, 64.0, 76.0, 84.0 })
    {
        const Line flat = [=] (double) { return midi; };
        const Take take (sing (48000, 1.0, flat, 0.004), 48000);
        const auto [middle, worst] = compare (take.track, flat);
        check (middle < 2.0 && worst < 12.0, "Tracks note " + num (midi, 0) + " with breath to " + num (middle) + " cents (worst " + num (worst) + ")");
    }
    Audio noise (48000);
    Dice dice (3);
    for (auto& v : noise)
        v = (float) (0.1 * dice.bell());
    const Take hiss (noise, 48000);
    int voiced = 0;
    for (int i = 0; i < hiss.track.frames(); ++i)
        voiced += hiss.track.voiced (i);
    check (voiced < hiss.track.frames() / 20, "Noise is not taken for singing (" + std::to_string (voiced) + " of " + std::to_string (hiss.track.frames()) + " frames)");
}

void renderingKeepsTheVoice()
{
    const double rate = 48000;
    const Line line = [] (double t) { return t < 0.1 || t > 2.1 ? none : 55.0 + 0.3 * std::sin (2.0 * pi * 5.0 * t); };
    Take take (sing (rate, 2.3, line, 0.003), rate);
    check (take.render() == take.audio, "Without edits every sample is the recording's own");

    for (const double shift : { -7.0, -2.0, 0.3, 3.0, 8.0 })
    {
        for (auto& n : take.notes)
            n.shift = (float) shift;
        const Take moved (take.render(), rate);
        const auto [middle, worst] = compare (moved.track, [&] (double t) { return line (t) + shift; });
        const double loud = 10.0 * std::log10 (power (moved.audio, 9600, 91200) / power (take.audio, 9600, 91200));
        check (middle < 1.5 && worst < 10.0 && std::abs (loud) < 1.6,
               "Moved by " + num (shift, 1) + ": pitch right to " + num (middle) + " cents (worst " + num (worst) + "), loudness " + num (loud) + " dB");
        check (std::equal (take.audio.begin(), take.audio.begin() + 4000, moved.audio.begin()), "  and silence before the note is untouched");
    }

    // The vowel must stay: compare each harmonic with what the same mouth gives at the new pitch.
    const Line flat = [] (double) { return 55.0; };
    Take plain (sing (rate, 1.2, flat), rate);
    for (const double shift : { -4.0, 4.0 })
    {
        for (auto& n : plain.notes)
            n.shift = (float) shift;
        const auto out = plain.render();
        const double hz = hzOf (55.0 + shift);
        std::vector<double> off;
        for (int k = 1; k * hz < 6000.0; ++k)
            off.push_back (db (tone (out, rate, 0.4, 0.4, k * hz)) - db (0.25 * mouth (k * hz)));
        auto sorted = off;
        std::sort (sorted.begin(), sorted.end());
        double error = 0.0;
        for (const double o : off)
            error += std::abs (o - sorted[sorted.size() / 2]) / (double) off.size();
        check (error < 2.5, "Moved by " + num (shift, 0) + " the vowel stays within " + num (error) + " dB per harmonic");
        const double stray = db (tone (out, rate, 0.4, 0.4, 2.5 * hz)) - db (tone (out, rate, 0.4, 0.4, 2.0 * hz));
        check (stray < -50.0, "  with nothing between the harmonics (" + num (stray, 0) + " dB)");
    }

    // Formant on its own changes the vowel and not the pitch.
    for (auto& n : plain.notes)
    {
        n.shift = 0.0f;
        n.formant = 3.0f;
    }
    const Take tall (plain.render(), rate);
    const auto [middle, worst] = compare (tall.track, flat);
    const double hz = hzOf (55.0), wide = std::exp2 (3.0 / 12.0);
    double error = 0.0, change = 0.0;
    int count = 0;
    for (int k = 1; k * hz < 5000.0; ++k, ++count)
    {
        const double got = db (tone (tall.audio, rate, 0.4, 0.4, k * hz) / tone (plain.audio, rate, 0.4, 0.4, k * hz));
        const double want = db (mouth (k * hz, wide) / mouth (k * hz));
        error += std::abs (got - want);
        change += std::abs (want);
    }
    check (middle < 1.0 && worst < 5.0 && error < 0.5 * change,
           "Formant up 3: pitch stays (" + num (middle) + " cents), harmonics within " + num (error / count) + " dB of a " + num (change / count) + " dB change");
}

void breathStays()
{
    // Noise above the voice has to stay as it is: not doubled, not turned into a buzz.
    const double rate = 48000;
    Take take (sing (rate, 1.6, [] (double) { return 57.0; }, 0.02), rate);
    for (auto& n : take.notes)
        n.shift = 5.0f;
    const auto out = take.render();
    const double before = tone (take.audio, rate, 0.3, 1.0, 12000.0);
    double in = 0.0, now = 0.0, same = 0.0, a2 = 0.0, b2 = 0.0;
    (void) before;
    for (double hz = 11000.0; hz < 15000.0; hz += 50.0)
    {
        in += std::pow (tone (take.audio, rate, 0.3, 0.2, hz), 2.0);
        now += std::pow (tone (out, rate, 0.3, 0.2, hz), 2.0);
    }
    for (size_t i = 14400; i + 2 < 62400; ++i)
    {
        const double a = take.audio[i + 1] - 0.5 * (take.audio[i] + take.audio[i + 2]), b = out[i + 1] - 0.5 * (out[i] + out[i + 2]);
        same += a * b;
        a2 += a * a;
        b2 += b * b;
    }
    check (std::abs (10.0 * std::log10 (now / in)) < 1.0, "Breath keeps its loudness (" + num (10.0 * std::log10 (now / in)) + " dB)");
    check (same / std::sqrt (a2 * b2) > 0.8, "and is the same breath (" + num (100.0 * same / std::sqrt (a2 * b2), 0) + " % alike)");
}

void findingNotes()
{
    const double rate = 48000;
    // Four notes in one breath, with glides, then a gap and one more.
    const Line tune = [] (double t)
    {
        const double at[] = { 0.1, 0.6, 1.0, 1.4 }, notes[] = { 57.2, 59.1, 55.9, 60.0 };
        if (t < 0.1 || t > 2.6 || (t > 2.0 && t < 2.2)) return none;
        if (t >= 2.2) return 62.0;
        double m = notes[0];
        for (int i = 1; i < 4; ++i)
            m += (notes[i] - notes[i - 1]) / (1.0 + std::exp (-(t - at[i]) / 0.012));
        return m + 0.25 * std::sin (2.0 * pi * 5.5 * t);
    };
    Take take (sing (rate, 2.8, tune, 0.002), rate);
    int end = 0;
    bool apart = true;
    for (const auto& p : take.phrases)
    {
        int from = 0, to = 0;
        rangeOf (p, (int) take.audio.size(), from, to);
        apart = apart && from >= end && to > from && to <= (int) take.audio.size();
        end = to;
    }
    check (apart && take.phrases.size() == 2, "Phrases share no samples");
    const double centres[] = { 57.2, 59.1, 55.9, 60.0, 62.0 };
    bool ok = take.notes.size() == 5;
    std::string got;
    for (size_t i = 0; i < take.notes.size(); ++i)
    {
        got += " " + num (take.notes[i].centre);
        ok = ok && std::abs (take.notes[i].centre - centres[i]) < 0.12;
    }
    check (ok, "Finds the five notes of a tune:" + got);

    const Line wide = [] (double t) { return 60.0 + (t > 0.5 ? 1.1 : 0.0) * std::sin (2.0 * pi * 5.5 * t); };
    const Take opera (sing (rate, 2.0, wide), rate);
    check (opera.notes.size() == 1 && std::abs (opera.notes[0].centre - 60.0f) < 0.15f,
           "Wide vibrato is one note (" + std::to_string (opera.notes.size()) + ", centre " + num (opera.notes.empty() ? 0.0 : opera.notes[0].centre) + ")");

    Audio la = sing (rate, 1.6, [] (double) { return 60.0; });
    for (const double at : { 0.4, 0.8, 1.2 })
        for (size_t i = 0; i < la.size(); ++i)
            la[i] *= (float) (1.0 - 0.9 * std::exp (-std::pow (((double) i / rate - at) / 0.025, 2.0)));
    const Take syllables (la, rate);
    check (syllables.notes.size() == 4, "Syllables on one pitch are separate notes (" + std::to_string (syllables.notes.size()) + " of 4)");

    // A scoop into the note must not pull the centre down.
    const Take scoop (sing (rate, 1.0, [] (double t) { return 60.0 - 1.5 * std::exp (-t / 0.05); }), rate);
    check (! scoop.notes.empty() && std::abs (scoop.notes.back().centre - 60.0f) < 0.06f, "A scoop doesn't count for the centre (" + num (scoop.notes.empty() ? 0.0 : scoop.notes.back().centre) + ")");
}

void threePartsOfPitch()
{
    const double rate = 48000;
    const auto drift = [] (double t) { return 0.35 * std::sin (2.0 * pi * 0.5 * t); };
    const auto vibrato = [] (double t) { return 0.4 * std::sin (2.0 * pi * 5.5 * t); };
    const Line line = [&] (double t) { return 60.0 + drift (t) + vibrato (t); };
    Take take (sing (rate, 2.5, line), rate);
    check (take.notes.size() == 1, "A drifting note with vibrato is one note");
    if (take.notes.size() != 1)
        return;
    auto& n = take.notes[0];
    const auto rest = [&] (double d, double m)
    {
        n.drift = (float) d;
        n.modulation = (float) m;
        const auto c = makeCurves (take.track, take.notes);
        double error = 0.0;
        int count = 0;
        for (int i = 60; i < take.track.frames() - 60; ++i, ++count)
        {
            const double t = i * take.track.hop;
            error += std::abs (take.track.midi[(size_t) i] + c.shift[(size_t) i] - (n.centre + d * (drift (t) + 60.0 - n.centre) + m * vibrato (t)));
        }
        return 100.0 * error / count;
    };
    const double noDrift = rest (0.0, 1.0), noVibrato = rest (1.0, 0.0), flat = rest (0.0, 0.0), more = rest (1.0, 2.0);
    check (noDrift < 7.0, "Drift comes out and vibrato stays (" + num (noDrift, 1) + " cents off)");
    check (noVibrato < 7.0, "Vibrato comes out and drift stays (" + num (noVibrato, 1) + ")");
    check (flat < 0.01, "Without both the note is flat (" + num (flat, 3) + ")");
    check (more < 7.0, "Vibrato can be doubled (" + num (more, 1) + ")");
    rest (0.0, 0.0);
    const Take level (take.render(), rate);
    const auto [middle, worst] = compare (level.track, [&] (double) { return n.centre; });
    check (middle < 1.0 && worst < 4.0, "and it sounds flat: " + num (middle) + " cents (worst " + num (worst) + ")");
}

void editing()
{
    const double rate = 48000;
    const Line step = [] (double t) { return t < 0.8 ? 57.0 : 59.0; };
    Take take (sing (rate, 1.6, step), rate);
    check (take.notes.size() == 2, "Two notes to edit");
    if (take.notes.size() != 2)
        return;
    const auto one = take.notes;
    take.notes[0].shift = 1.0f;
    take.notes[1].shift = -1.0f;
    const auto c = makeCurves (take.track, take.notes);
    float jump = 0.0f;
    for (int i = 1; i + 1 < take.track.frames(); ++i)
        if (take.track.voiced (i) && take.track.voiced (i - 1))
            jump = std::max (jump, std::abs (c.shift[(size_t) i] - c.shift[(size_t) i - 1]));
    check (jump < 0.4f, "Notes that touch glide into each other (largest step " + num (jump) + ")");

    take.notes = one;
    take.notes[0].shift = 0.7f;
    const auto before = makeCurves (take.track, take.notes);
    const int middle = (one[0].start + one[0].end) / 2;
    check (splitNote (take.notes, take.track, 0, middle) && take.notes.size() == 3, "A note splits");
    const auto after = makeCurves (take.track, take.notes);
    float most = 0.0f;
    for (size_t i = 0; i < before.shift.size(); ++i)
        most = std::max (most, std::abs (before.shift[i] - after.shift[i]));
    check (most < 0.01f, "and nothing is heard of it (" + num (most, 4) + ")");
    check (! splitNote (take.notes, take.track, 0, take.notes[0].start + 2), "Too close to the end it doesn't");
    check (mergeNote (take.notes, take.track, 0) && take.notes.size() == 2 && take.notes[0].start == one[0].start && take.notes[0].end == one[0].end
           && std::abs (take.notes[0].shift - 0.7f) < 0.01f, "The halves merge back");
    check (! canMerge (take.notes, 1), "The last note has nothing to merge with");

    // Flattening keeps the slur between two notes.
    Take slur (sing (rate, 1.8, [] (double t) { return 57.0 + 3.0 / (1.0 + std::exp (-(t - 0.9) / 0.025)); }), rate);
    check (slur.notes.size() == 2, "A slur joins two notes");
    for (auto& n : slur.notes)
        n.drift = n.modulation = 0.0f;
    const auto kept = makeCurves (slur.track, slur.notes);
    float fastest = 0.0f, fastestBefore = 0.0f, late = 0.0f;
    for (int i = 20; i + 20 < slur.track.frames(); ++i)
    {
        const auto at = [&] (int f) { return slur.track.midi[(size_t) f] + kept.shift[(size_t) f]; };
        fastest = std::max (fastest, std::abs (at (i + 1) - at (i)));
        fastestBefore = std::max (fastestBefore, std::abs (slur.track.midi[(size_t) i + 1] - slur.track.midi[(size_t) i]));
        if (std::abs (i * slur.track.hop - 0.9) > 0.15)
            late = std::max (late, std::min (std::abs (at (i) - slur.notes[0].centre), std::abs (at (i) - slur.notes[1].centre)));
    }
    check (fastest < 1.6f * fastestBefore && late < 0.01f, "that stays a slur when both are flat (step " + num (fastest) + " against " + num (fastestBefore) + " as sung)");

    // A split of a flattened, drifting note.
    Take slope (sing (rate, 1.5, [] (double t) { return 60.0 + 0.5 * (t - 0.75); }), rate);
    check (slope.notes.size() == 1, "A slowly rising note is one note");
    slope.notes[0].drift = 0.0f;
    const float target = slope.notes[0].pitch();
    splitNote (slope.notes, slope.track, 0, slope.track.frames() / 2);
    check (slope.notes.size() == 2 && std::abs (slope.notes[0].pitch() - target) < 0.02f && std::abs (slope.notes[1].pitch() - target) < 0.02f, "Halves of a flattened note stay where it was heard");

    take.notes = one;
    take.notes[1].gain = -12.0f;
    const auto quiet = makeCurves (take.track, take.notes);
    check (std::abs (quiet.gain[20]) < 0.001f && std::abs (quiet.gain[quiet.gain.size() - 20] + 12.0f) < 0.001f, "Level belongs to one note");
}

void keys()
{
    check (snap (60.4f, { 0, 1 }) == 60.0f && snap (60.6f, { 0, 0 }) == 61.0f && snap (60.9f, { 0, 1 }) == 60.0f && snap (61.1f, { 0, 1 }) == 62.0f, "Snaps to the nearest pitch of the key");
    check (snap (66.2f, { 2, 1 }) == 66.0f && snap (65.4f, { 2, 1 }) == 66.0f, "in any key");
    bool sizes = true;
    const int count[] = { 12, 7, 7, 7, 7, 7, 7, 7, 5, 5 };
    for (size_t i = 0; i < scales().size(); ++i)
    {
        int bits = 0;
        for (int b = 0; b < 12; ++b)
            bits += (scales()[i].mask >> b) & 1;
        sizes = sizes && bits == count[i] && (scales()[i].mask & 1);
    }
    check (sizes && scales().size() == 10, "Every scale has its notes");

    const auto tune = [] (std::initializer_list<int> pitches)
    {
        Notes notes;
        for (const int p : pitches)
        {
            Note n;
            n.start = notes.empty() ? 0 : notes.back().end;
            n.end = n.start + 60;
            n.centre = (float) p + 0.1f;
            notes.push_back (n);
        }
        return notes;
    };
    const auto twinkle = guessKey (tune ({ 62, 62, 69, 69, 71, 71, 69, 69, 67, 67, 66, 66, 64, 64, 62, 62 }));
    check (twinkle.root == 2 && twinkle.scale == 1, "Hears D major");
    const auto sad = guessKey (tune ({ 57, 57, 60, 64, 64, 62, 60, 59, 57, 56, 57, 57 }));
    check (sad.root == 9 && sad.scale == 2, "Hears A minor");

    auto notes = tune ({ 60, 61, 64 });
    correctPitch (notes, { 0, 1 }, 1.0f, 0.5f, { 0, 1 });
    check (std::abs (notes[0].pitch() - 60.0f) < 1e-4f && std::abs (notes[1].pitch() - 62.0f) < 1e-4f && notes[2].shift == 0.0f && notes[1].drift == 0.5f && notes[2].drift == 1.0f, "Correct Pitch moves the chosen notes to the key");
    correctPitch (notes, { 0 }, 0.5f, 0.0f, { 0, 0 });
    check (std::abs (notes[0].pitch() - 60.05f) < 1e-4f && notes[0].drift == 1.0f, "half way when asked");
}

void oddInput()
{
    for (const int n : { 0, 1, 100, 3000 })
    {
        const Take t (Audio ((size_t) n, 0.0f), 48000);
        check (t.render().size() == (size_t) n && t.notes.empty(), "Silence of " + std::to_string (n) + " samples");
    }
    Audio square = sing (48000, 0.5, [] (double) { return 50.0; });
    for (auto& v : square)
        v = v > 0.0f ? 1.0f : -1.0f;
    Take t (square, 48000);
    for (auto& n : t.notes)
        n.shift = 12.0f, n.formant = -6.0f, n.modulation = 3.0f;
    bool fine = true;
    for (const float v : t.render())
        fine = fine && std::isfinite (v) && std::abs (v) < 8.0f;
    check (fine, "Clipped audio stays finite at extreme settings");
    int calls = 0;
    const auto a = sing (48000, 2.0, [] (double) { return 60.0; });
    trackPitch (a.data(), (int) a.size(), 48000, [&] (float) { return ++calls < 2; });
    check (calls == 2, "Tracking stops when told to");
}

void speed()
{
    const auto a = sing (48000, 10.0, [] (double t) { return std::fmod (t, 2.5) > 2.2 ? none : 57.0 + 0.4 * std::sin (2.0 * pi * 5.5 * t); }, 0.003);
    const auto start = std::chrono::steady_clock::now();
    Take t (a, 48000);
    const auto found = std::chrono::steady_clock::now();
    for (auto& n : t.notes)
        n.shift = 2.0f, n.drift = 0.5f;
    t.render();
    const auto done = std::chrono::steady_clock::now();
    const double x = std::chrono::duration<double> (found - start).count(), y = std::chrono::duration<double> (done - found).count();
    check (x < 5.0 && y < 5.0, "Ten seconds are analysed in " + num (x) + " s and rendered in " + num (y) + " s");
}
} // namespace

int main()
{
    tracking();
    renderingKeepsTheVoice();
    breathStays();
    findingNotes();
    threePartsOfPitch();
    editing();
    keys();
    oddInput();
    speed();
    std::printf ("%s\n", failures == 0 ? "All passed" : (std::to_string (failures) + " failed").c_str());
    return failures == 0 ? 0 : 1;
}
