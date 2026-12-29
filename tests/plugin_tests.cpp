// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tests of the real plug-in class and its window.
//   conservative_plugin_tests snapshot <folder> [vocal.wav]   also renders the window to PNG files
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "singer.h"

#include <atomic>
#include <set>
#include <thread>

using namespace conservative;

namespace
{
int failures = 0;
std::set<juce::String> used;        // clips to delete at the end

void check (bool ok, const std::string& what)
{
    failures += ok ? 0 : 1;
    std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    std::fflush (stdout);
}
std::string num (double v, int places = 2) { return juce::String (v, places).toStdString(); }

constexpr double rate = 48000.0;

// Logic, as far as the plug-in can tell.
struct Host final : public juce::AudioPlayHead
{
    explicit Host (Processor& q) : p (q) { p.setPlayHead (this); }
    ~Host() override { p.setPlayHead (nullptr); }
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo now;
        now.setIsPlaying (playing);
        now.setTimeInSamples (at);
        return now;
    }
    juce::AudioBuffer<float> play (const juce::AudioBuffer<float>& track, int64_t from, int block = 512)
    {
        auto out = track;
        juce::MidiBuffer midi;
        playing = true;
        for (int s = 0; s < out.getNumSamples(); s += block)
        {
            juce::AudioBuffer<float> part (out.getArrayOfWritePointers(), out.getNumChannels(), s, juce::jmin (block, out.getNumSamples() - s));
            at = from + s;
            p.processBlock (part, midi);
            if (onBlock)
                onBlock();
        }
        return out;
    }
    void stop()
    {
        playing = false;
        juce::AudioBuffer<float> b (2, 512);
        b.clear();
        juce::MidiBuffer midi;
        p.processBlock (b, midi);
    }
    Processor& p;
    bool playing = false;
    int64_t at = 0;
    std::function<void()> onBlock;
};

juce::AudioBuffer<float> both (const Audio& a, float right = 1.0f)
{
    juce::AudioBuffer<float> b (2, (int) a.size());
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        b.setSample (0, i, a[(size_t) i]);
        b.setSample (1, i, right * a[(size_t) i]);
    }
    return b;
}
Audio side (const juce::AudioBuffer<float>& b, int c) { return { b.getReadPointer (c), b.getReadPointer (c) + b.getNumSamples() }; }

juce::String idOf (Processor& p)
{
    const auto id = p.vocal().save()->getStringAttribute ("uuid");
    if (id.isNotEmpty())
        used.insert (id);
    return id;
}

bool settle (Processor& p, double seconds = 30.0)
{
    const auto start = juce::Time::getMillisecondCounterHiRes();
    int calm = 0;
    while (juce::Time::getMillisecondCounterHiRes() - start < seconds * 1000.0)
    {
        p.vocal().tend();
        const auto s = p.vocal().status();
        const bool resting = s != Clip::Status::loading && s != Clip::Status::analysing && ! p.vocal().isRendering();
        calm = resting ? calm + 1 : 0;
        if (calm > 20)
        {
            idOf (p);
            return true;
        }
        juce::Thread::sleep (3);
    }
    return false;
}

double middlePitch (const Audio& a, double from, double to)
{
    auto t = trackPitch (a.data(), (int) a.size(), rate);
    findPhrases (a.data(), (int) a.size(), rate, t);
    std::vector<float> v;
    for (int i = (int) (from / t.hop); i < std::min (t.frames(), (int) (to / t.hop)); ++i)
        if (t.voiced (i))
            v.push_back (t.midi[(size_t) i]);
    if (v.empty())
        return none;
    std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
    return v[v.size() / 2];
}

double difference (const Audio& a, const Audio& b, int from = 0, int to = 1 << 30)
{
    double most = 0.0;
    for (int i = from; i < std::min (to, (int) std::min (a.size(), b.size())); ++i)
        most = std::max (most, (double) std::abs (a[(size_t) i] - b[(size_t) i]));
    return most;
}

// Two notes that are a little off, a rest, and one more.
double tune (double t)
{
    if (t < 0.2 || (t > 1.6 && t < 1.8) || t > 2.8)
        return none;
    return (t < 0.9 ? 57.3 : (t < 1.7 ? 60.8 : 64.25)) + 0.2 * std::sin (2.0 * pi * 5.5 * t);
}

juce::MouseEvent mouse (juce::Component& c, juce::Point<float> at, juce::Point<float> from, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier, int clicks = 1)
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), at, mods, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, from, now, clicks, at != from };
}
void click (juce::Component& c, juce::Point<float> at, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    c.mouseDown (mouse (c, at, at, mods));
    c.mouseUp (mouse (c, at, at, mods));
}
void drag (juce::Component& c, juce::Point<float> from, juce::Point<float> to, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    c.mouseDown (mouse (c, from, from, mods));
    for (int i = 1; i <= 8; ++i)
        c.mouseDrag (mouse (c, from + (to - from) * (float) i / 8.0f, from, mods));
    c.mouseUp (mouse (c, to, from, mods));
}

void snapshot (juce::Component& c, const juce::File& file, float scale = 2.0f)
{
    const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
    if (file == juce::File())
        return;
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (image, out);
}

void basics()
{
    Processor p;
    using Set = juce::AudioChannelSet;
    const auto layout = [] (Set in, Set out) { juce::AudioProcessor::BusesLayout l; l.inputBuses.add (in); l.outputBuses.add (out); return l; };
    check (p.isBusesLayoutSupported (layout (Set::stereo(), Set::stereo())) && p.isBusesLayoutSupported (layout (Set::mono(), Set::mono())) && p.isBusesLayoutSupported (layout (Set::mono(), Set::stereo())), "mono and stereo tracks");
    check (! p.isBusesLayoutSupported (layout (Set::create5point1(), Set::create5point1())), "no surround");
    p.prepareToPlay (rate, 512);
    check (p.getName() == "Conservative" && p.getLatencySamples() == 0, "is called Conservative and adds no delay");
    check (p.getParameters().size() == 1 && p.getBypassParameter() == p.getParameters()[0], "Bypass is the only thing to automate");
    Host host (p);
    const auto a = both (sing (rate, 0.5, tune, 0.01));
    check (difference (side (host.play (a, 0), 0), side (a, 0)) == 0.0, "without a vocal the track passes untouched");
}

void transferAndEdit()
{
    Processor p;
    p.prepareToPlay (rate, 512);
    Host host (p);
    const int64_t start = 96000;
    const auto sung = sing (rate, 3.0, tune, 0.002);
    const auto track = both (sung);
    check (p.vocal().arm() && p.vocal().status() == Clip::Status::armed, "Transfer waits for playback");
    host.onBlock = [&] { p.vocal().tend(); };
    const auto through = host.play (track, start);
    check (difference (side (through, 0), sung) == 0.0, "and lets the track through meanwhile");
    check (p.vocal().status() == Clip::Status::recording && std::abs (p.vocal().recordedSeconds() - 3.0) < 0.01, "while it records");
    host.stop();
    host.onBlock = nullptr;
    check (settle (p) && p.vocal().status() == Clip::Status::ready, "Stopping starts the analysis");
    check (p.vocal().notes().size() == 3, "The three notes are there (" + std::to_string (p.vocal().notes().size()) + ")");
    if (p.vocal().notes().size() != 3)
        return;
    check (p.vocal().analysis()->length == track.getNumSamples(), "Not a sample is lost (" + std::to_string (p.vocal().analysis()->length) + ")");
    const auto id = idOf (p);
    check (Clip::folderFor (id).getChildFile ("source.flac").existsAsFile(), "The vocal is stored");

    auto out = side (host.play (track, start), 0);
    check (difference (out, sung) < 2e-7, "Without edits playback is the track");

    auto notes = p.vocal().notes();
    notes[1].shift = 2.0f;
    p.vocal().remember();
    p.vocal().setNotes (notes);
    settle (p);
    out = side (host.play (track, start), 1);
    const double moved = middlePitch (out, 1.05, 1.5), left = middlePitch (out, 2.0, 2.7);
    check (std::abs (moved - 62.8) < 0.03 && std::abs (left - 64.25) < 0.03, "A note that is moved up a tone plays at " + num (moved) + ", its neighbour stays at " + num (left));
    check (difference (out, sung, (int) (1.75 * rate)) < 2e-7 && difference (out, sung, 0, (int) (0.15 * rate)) < 2e-7, "and the other phrases are the recording itself");

    // From the middle, in odd blocks.
    juce::AudioBuffer<float> later (2, 48000);
    for (int c = 0; c < 2; ++c)
        later.copyFrom (c, 0, track, c, 40000, 48000);
    auto part = side (host.play (later, start + 40000, 333), 0);
    double off = 0.0;
    for (int i = 600; i < 48000; ++i)
        off = std::max (off, (double) std::abs (part[(size_t) i] - out[(size_t) i + 40000]));
    check (off < 1e-6, "Playback from anywhere, in any block size, is the same");

    p.bypassSwitch().setValueNotifyingHost (1.0f);
    out = side (host.play (track, start), 0);
    check (difference (out, sung, 1000) == 0.0, "Bypassed, the track is untouched");
    p.bypassSwitch().setValueNotifyingHost (0.0f);

    p.vocal().undo();
    settle (p);
    check (p.vocal().notes()[1].shift == 0.0f && difference (side (host.play (track, start), 0), sung) < 2e-7, "Undo brings the recording back");
    p.vocal().redo();
    settle (p);
    check (p.vocal().notes()[1].shift == 2.0f && ! p.vocal().canRedo(), "Redo too");

    // Louder and quieter
    notes = p.vocal().notes();
    notes[1].shift = 0.0f;
    notes[2].gain = -6.0f;
    p.vocal().setNotes (notes);
    settle (p);
    out = side (host.play (track, start), 0);
    double was = 0.0, is = 0.0;
    for (int i = (int) (2.1 * rate); i < (int) (2.6 * rate); ++i)
    {
        was += sung[(size_t) i] * sung[(size_t) i];
        is += out[(size_t) i] * out[(size_t) i];
    }
    check (std::abs (10.0 * std::log10 (is / was) + 6.0) < 0.05 && difference (out, sung, 0, (int) (1.5 * rate)) < 2e-7, "A note is turned down by " + num (-10.0 * std::log10 (is / was)) + " dB, and only that one");

    // Preview, with the host standing still
    host.playing = false;
    p.vocal().previewAt = (int) (2.0 * rate);
    p.vocal().previewing = true;
    juce::AudioBuffer<float> quiet (2, 24000);
    quiet.clear();
    juce::MidiBuffer midi;
    p.processBlock (quiet, midi);
    check (std::abs (middlePitch (side (quiet, 0), 0.1, 0.4) - 64.25) < 0.05 && std::abs (p.playhead() - 2.0) < 0.01, "Play works while Logic stands still");
    juce::AudioBuffer<float> rest (2, 48000);
    rest.clear();
    p.processBlock (rest, midi);
    check (! p.vocal().previewing && p.vocal().previewAt == 0, "and stops at the end");

    // Neither must switching Bypass, or stopping in the middle of a note. The edited take is far from the track here.
    const auto sharpest = [&] (const Audio& v, double from, double to)
    {
        double most = 0.0;
        for (int i = (int) (from * rate); i < (int) (to * rate); ++i)
            most = std::max (most, (double) std::abs (v[(size_t) i + 1] - 2.0 * v[(size_t) i] + v[(size_t) i - 1]));
        return most;
    };
    notes = p.vocal().notes();
    notes[1].shift = notes[2].shift = 3.0f;
    notes[2].gain = 0.0f;
    p.vocal().setNotes (notes);
    settle (p);
    int seen = 0;
    host.onBlock = [&] { p.bypassSwitch().setValueNotifyingHost ((++seen / 9) % 2 == 0 ? 0.0f : 1.0f); };
    out = side (host.play (track, start, 128), 0);
    host.onBlock = nullptr;
    p.bypassSwitch().setValueNotifyingHost (0.0f);
    const auto steadyOut = side (host.play (track, start), 0);
    const double switched = sharpest (out, 0.95, 1.55) / std::max (sharpest (sung, 0.95, 1.55), sharpest (steadyOut, 0.95, 1.55));
    check (switched < 1.3, "Bypass doesn't click (" + num (switched) + ")");
    {
        juce::AudioBuffer<float> cut (2, 60000), quiet2 (2, 512);
        for (int c = 0; c < 2; ++c)
            cut.copyFrom (c, 0, track, c, 0, 60000);
        const auto before = side (host.play (cut, start), 0);
        host.playing = false;
        quiet2.clear();
        juce::MidiBuffer none1;
        p.processBlock (quiet2, none1);
        Audio joined = before;
        const auto rest2 = side (quiet2, 0);
        joined.insert (joined.end(), rest2.begin(), rest2.end());
        const double stopped = sharpest (joined, 1.24, 1.26) / sharpest (joined, 1.1, 1.2);
        check (stopped < 1.3 && std::abs (rest2.back()) == 0.0f, "nor does stopping (" + num (stopped) + ")");
    }
    // Two edits between one block and the next
    {
        juce::AudioBuffer<float> one (2, 60000), two (2, 24000);
        for (int c = 0; c < 2; ++c)
        {
            one.copyFrom (c, 0, track, c, 0, 60000);
            two.copyFrom (c, 0, track, c, 60000, 24000);
        }
        auto joined = side (host.play (one, start), 0);
        for (const float to : { -4.0f, 1.0f })
        {
            notes[1].shift = to;
            p.vocal().setNotes (notes);
            settle (p);
        }
        const auto after = side (host.play (two, start + 60000, 64), 0);
        joined.insert (joined.end(), after.begin(), after.end());
        const double twice = sharpest (joined, 1.24, 1.27) / sharpest (joined, 1.1, 1.2);
        check (twice < 1.3, "nor do two edits at once (" + num (twice) + ")");
    }
    // Comparing in a preview
    {
        notes[1].shift = 3.0f;
        p.vocal().setNotes (notes);
        settle (p);
        host.playing = false;
        p.vocal().previewAt = (int) (1.0 * rate);
        p.vocal().previewing = true;
        Audio joined;
        for (int k = 0; k < 200; ++k)
        {
            p.bypassSwitch().setValueNotifyingHost ((k / 20) % 2 == 0 ? 0.0f : 1.0f);
            juce::AudioBuffer<float> b (2, 128);
            b.clear();
            p.processBlock (b, midi);
            const auto part2 = side (b, 0);
            joined.insert (joined.end(), part2.begin(), part2.end());
        }
        p.vocal().previewing = false;
        p.bypassSwitch().setValueNotifyingHost (0.0f);
        const double compared = sharpest (joined, 0.02, 0.5) / std::max (sharpest (sung, 1.0, 1.5), sharpest (steadyOut, 1.0, 1.5));
        check (compared < 1.3, "nor does comparing in a preview (" + num (compared) + ")");
    }

    // Editing while it plays must not click.
    notes = p.vocal().notes();
    for (auto& note : notes)
        note.shift = 0.0f;
    p.vocal().setNotes (notes);
    settle (p);
    int blocks = 0;
    float shift = 0.0f;
    host.onBlock = [&]
    {
        if (++blocks % 12 != 0)
            return;
        auto n = p.vocal().notes();
        n[2].shift = shift = shift > 0.5f ? 0.0f : 1.0f;
        p.vocal().setNotes (n);
        juce::Thread::sleep (90);
    };
    out = side (host.play (track, start), 0);
    host.onBlock = nullptr;
    double jump = 0.0, normal = 0.0;
    for (int i = (int) (1.95 * rate); i < (int) (2.75 * rate); ++i)
    {
        const auto bend = [&] (const Audio& v) { return std::abs (v[(size_t) i + 1] - 2.0 * v[(size_t) i] + v[(size_t) i - 1]); };
        jump = std::max (jump, (double) bend (out));
        normal = std::max (normal, (double) bend (sung));
    }
    check (jump < 1.6 * normal, "Edits during playback slide in without a click (" + num (jump / normal) + " of the voice's own sharpest corner)");
}

// Everything a person can do, while the audio thread plays as fast as it can.
void threads()
{
    const auto sung = sing (rate, 3.0, tune, 0.002), other = sing (rate, 1.5, [] (double t) { return t < 0.1 ? none : 55.4; });
    Processor p;
    p.prepareToPlay (rate, 256);
    p.vocal().load ({ rate, (int) sung.size(), { sung } }, 0);
    settle (p);
    juce::MemoryBlock saved, empty;
    p.getStateInformation (saved);
    Processor().getStateInformation (empty);
    std::atomic<bool> stop { false };
    std::atomic<int> rounds { 0 };
    float most = 0.0f;
    bool finite = true;
    std::thread audio ([&]
    {
        Host host (p);
        const auto track = both (sung);
        while (! stop)
        {
            const auto out = host.play (track, 0, 256);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < out.getNumSamples(); ++i)
                {
                    finite = finite && std::isfinite (out.getSample (c, i));
                    most = std::max (most, std::abs (out.getSample (c, i)));
                }
            host.stop();
            ++rounds;
        }
    });
    const auto wait = [&] (int ms) { for (int i = 0; i < ms; i += 2) { p.vocal().tend(); (void) p.playhead(); juce::Thread::sleep (2); } };
    for (int k = 0; k < 12; ++k)
    {
        for (int i = 0; i < 8; ++i)
        {
            auto notes = p.vocal().notes();
            if (! notes.empty())
            {
                notes[(size_t) i % notes.size()].shift = (float) ((i + k) % 7 - 3);
                p.vocal().remember();
                p.vocal().setNotes (notes);
            }
            wait (4);
        }
        p.vocal().undo();
        p.vocal().redo();
        p.bypassSwitch().setValueNotifyingHost (k % 2 == 0 ? 1.0f : 0.0f);
        p.vocal().previewAt = 1000;
        p.vocal().previewing = k % 2 == 0;
        if (k % 4 == 0)
        {
            p.vocal().arm();
            wait (12);
            p.vocal().disarm();
        }
        if (k % 4 == 1)
            p.vocal().load ({ rate, (int) other.size(), { other } }, 9000);
        if (k % 4 == 2)
            p.setStateInformation (saved.getData(), (int) saved.getSize());
        if (k % 4 == 3)
            p.setStateInformation (empty.getData(), (int) empty.getSize());
        juce::MemoryBlock now;
        p.getStateInformation (now);
        wait (20);
        idOf (p);
    }
    p.setStateInformation (saved.getData(), (int) saved.getSize());
    const bool calm = settle (p);
    stop = true;
    audio.join();
    const float peak = std::abs (*std::max_element (sung.begin(), sung.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); }));
    check (calm && finite && rounds > 3 && most < 2.5f * peak && p.vocal().notes().size() == 3, "Editing, loading and undoing during playback is safe (" + std::to_string (rounds) + " rounds, peak " + num (most / peak) + " of the voice's)");
}

void stereo()
{
    Processor p;
    p.prepareToPlay (rate, 512);
    Host host (p);
    const auto a = sing (rate, 1.2, [] (double t) { return t < 0.1 || t > 1.1 ? none : 60.0; });
    p.vocal().load ({ rate, (int) a.size(), { a, side (both (a, 0.5f), 1) } }, 0);
    settle (p);
    auto notes = p.vocal().notes();
    for (auto& n : notes)
        n.shift = -3.0f;
    p.vocal().setNotes (notes);
    settle (p);
    juce::AudioBuffer<float> none0 (2, (int) a.size());
    none0.clear();
    const auto out = host.play (none0, 0);
    double off = 0.0;
    for (int i = 0; i < out.getNumSamples(); ++i)
        off = std::max (off, (double) std::abs (0.5f * out.getSample (0, i) - out.getSample (1, i)));
    check (off < 1e-4 && std::abs (middlePitch (side (out, 0), 0.3, 0.9) - 57.0) < 0.03, "Stereo stays stereo");
}

void projects()
{
    juce::MemoryBlock saved;
    const auto sung = sing (rate, 3.0, tune, 0.002);
    const int64_t start = 24000;
    Notes notes;
    Audio reference;
    juce::AudioBuffer<float> silence (2, (int) sung.size());
    silence.clear();
    {
        Processor p;
        p.prepareToPlay (rate, 512);
        p.vocal().load ({ rate, (int) sung.size(), { sung } }, start);
        settle (p);
        notes = p.vocal().notes();
        notes[0].shift = -0.3f;
        notes[1].shift = 1.2f;
        notes[1].modulation = 0.4f;
        notes[2].drift = 0.0f;
        notes[2].formant = 2.0f;
        notes[2].gain = -3.0f;
        p.vocal().setNotes (notes);
        p.vocal().setKey ({ 9, 2 });
        p.windowScale = 1.3f;
        settle (p);
        Host host (p);
        reference = side (host.play (silence, start), 0);
        p.getStateInformation (saved);
        std::printf ("      a project of three notes takes %d bytes\n", (int) saved.getSize());
    }
    {
        // Logic sets the state first, and the sample rate after it.
        Processor p;
        p.setStateInformation (saved.getData(), (int) saved.getSize());
        juce::MemoryBlock early;
        p.getStateInformation (early);
        p.prepareToPlay (rate, 512);
        settle (p);
        const auto& now = p.vocal().notes();
        bool same = now.size() == notes.size();
        for (size_t i = 0; same && i < now.size(); ++i)
            same = std::abs (now[i].shift - notes[i].shift) < 1e-3f && std::abs (now[i].modulation - notes[i].modulation) < 1e-3f && now[i].drift == notes[i].drift && now[i].formant == notes[i].formant && now[i].gain == notes[i].gain;
        check (same && p.vocal().key().root == 9 && p.vocal().key().scale == 2 && std::abs (p.windowScale - 1.3f) < 0.01f, "A project comes back with its notes, key and window size");
        Host host (p);
        check (difference (side (host.play (silence, start), 0), reference) < 1e-3, "and sounds the same (" + num (20.0 * std::log10 (1e-9 + difference (side (host.play (silence, start), 0), reference)), 0) + " dB)");
        check (juce::String::fromUTF8 ((const char*) early.getData() + 8, (int) early.getSize() - 8).contains ("NOTES"), "Saving before it is loaded loses nothing");

        // The same project at 96 kHz.
        p.prepareToPlay (96000.0, 512);
        settle (p);
        juce::AudioBuffer<float> twice (2, 2 * (int) sung.size());
        twice.clear();
        const auto out = side (host.play (twice, 2 * start), 0);
        auto t = trackPitch (out.data(), (int) out.size(), 96000.0);
        std::vector<float> mid (t.midi.begin() + 230, t.midi.begin() + 290);
        std::nth_element (mid.begin(), mid.begin() + 30, mid.end());
        check (p.vocal().notes().size() == 3 && std::abs (mid[30] - 62.0f) < 0.05f, "At another sample rate the edits stay (" + num (mid[30]) + ")");
    }
    {
        Processor p;
        p.prepareToPlay (rate, 512);
        p.vocal().load ({ rate, (int) sung.size(), { sung } }, 0);
        settle (p);
        juce::MemoryBlock empty;
        Processor().getStateInformation (empty);
        p.setStateInformation (empty.getData(), (int) empty.getSize());
        settle (p);
        juce::Thread::sleep (100);
        Host host (p);
        check (p.vocal().status() == Clip::Status::empty && difference (side (host.play (silence, 0), 0), side (silence, 0)) == 0.0, "An empty project silences the old vocal");
        p.setStateInformation ("nonsense", 8);
        p.setStateInformation (saved.getData(), 40);
        check (true, "Broken project data is survived");
    }
    {
        juce::String text = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize())->toString();
        auto xml = juce::parseXML (text);
        xml->getChildByName ("CLIP")->setAttribute ("uuid", "00000000-1111-2222-3333-444444444444");
        juce::MemoryBlock lost, again;
        juce::AudioProcessor::copyXmlToBinary (*xml, lost);
        Processor p;
        p.prepareToPlay (rate, 512);
        p.setStateInformation (lost.getData(), (int) lost.getSize());
        settle (p);
        p.getStateInformation (again);
        check (p.vocal().status() == Clip::Status::missing && juce::AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize())->getChildByName ("CLIP")->getChildByName ("NOTES") != nullptr,
               "A vocal that isn't on this computer is said to be missing, and its edits are kept");
        p.vocal().import (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("conservative-is-not-here.wav"), 0);
        settle (p);
        check (p.vocal().status() == Clip::Status::missing && p.vocal().problem().isNotEmpty(), "and a failed import doesn't change that");
        xml->getChildByName ("CLIP")->setAttribute ("uuid", "../../../etc");
        juce::AudioProcessor::copyXmlToBinary (*xml, lost);
        p.setStateInformation (lost.getData(), (int) lost.getSize());
        settle (p);
        check (p.vocal().status() == Clip::Status::missing, "A project can't point outside the folder of vocals");
    }
}

// What version 1.0.0 wrote.
void versionOne()
{
    const auto sung = sing (rate, 3.0, tune, 0.002);
    const auto id = juce::Uuid().toString();
    used.insert (id);
    const auto folder = Clip::folderFor (id);
    folder.createDirectory();
    {
        std::unique_ptr<juce::OutputStream> stream = folder.getChildFile ("source.flac").createOutputStream();
        juce::FlacAudioFormat flac;
        auto writer = flac.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (24));
        const float* data[] = { sung.data() };
        writer->writeFromFloatArrays (data, 1, (int) sung.size());
        juce::FileOutputStream old (folder.getChildFile ("analysis.bin"));
        old.writeInt (1);
    }
    std::vector<float> line (90, 62.0f);
    const auto project = [&] (const juce::String& notes, bool drawn, double formant, double editsOn)
    {
        juce::XmlElement xml ("CONSERVATIVE");
        xml.setAttribute ("preset", 0);
        auto* state = xml.createNewChildElement ("STATE");
        for (const auto& [name, v] : std::initializer_list<std::pair<const char*, double>> { { "dn_amount", 60.0 }, { "m_air", 65.0 }, { "pt_on", editsOn }, { "pt_formant", formant }, { "bypass", 0.0 } })
        {
            auto* q = state->createNewChildElement ("PARAM");
            q->setAttribute ("id", name);
            q->setAttribute ("value", v);
        }
        auto* clip = xml.createNewChildElement ("CLIP");
        clip->setAttribute ("key", 9);
        clip->setAttribute ("scale", 2);
        clip->setAttribute ("uuid", id);
        clip->setAttribute ("hostStart", "4800");
        clip->createNewChildElement ("NOTES")->addTextElement (notes);
        auto* d = clip->createNewChildElement ("DRAWN");
        d->setAttribute ("frames", 601);
        if (drawn)
        {
            auto* r = d->createNewChildElement ("RUN");
            r->setAttribute ("start", 380);
            r->setAttribute ("data", juce::Base64::toBase64 (line.data(), line.size() * sizeof (float)));
        }
        juce::MemoryBlock data;
        juce::AudioProcessor::copyXmlToBinary (xml, data);
        return data;
    };
    juce::AudioBuffer<float> silence (2, (int) sung.size());
    silence.clear();
    {
        const auto data = project ("40 180 57.3100 -0.3100 1.0000;180 320 60.7900 0.2100 0.0000;360 560 64.2500 0.0000 1.0000;", true, 1.5, 1.0);
        Processor p;
        p.setStateInformation (data.getData(), (int) data.getSize());
        p.prepareToPlay (rate, 512);
        settle (p);
        Host host (p);
        const auto out = side (host.play (silence, 4800), 0);
        const double a = middlePitch (out, 0.35, 0.8), b = middlePitch (out, 1.05, 1.5), c = middlePitch (out, 2.0, 2.3);
        check (std::abs (a - middlePitch (sung, 0.35, 0.8) + 0.31) < 0.01 && std::abs (b - 61.0) < 0.03, "A project from version 1 keeps its tuning (" + num (a) + ", " + num (b) + ")");
        const double after = middlePitch (out, 2.45, 2.7) - middlePitch (sung, 2.45, 2.7);
        check (std::abs (c - 62.0) < 0.03 && std::abs (after) < 0.01 && p.vocal().notes().size() == 5, "A line that was drawn becomes a flat note at the same pitch (" + num (c) + "), and what was beside it stays (" + num (after) + ")");
        check (! p.vocal().notes().empty() && p.vocal().notes()[0].formant == 1.5f, "Its formant knob is now set on every note");
        check (p.vocal().key().root == 9 && p.vocal().key().scale == 2 && ! p.bypassSwitch().get(), "Its key is kept");
    }
    {
        const auto data = project ("40 320 58.0000 0.0000 1.0000;", false, 0.0, 0.0);
        Processor p;
        p.prepareToPlay (rate, 512);
        p.setStateInformation (data.getData(), (int) data.getSize());
        settle (p);
        check (p.vocal().notes().size() == 3 && p.bypassSwitch().get(), "One without edits gets the new notes, and stays off if it was off");
    }
}

void imports()
{
    Processor p;
    p.prepareToPlay (rate, 512);
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("conservative-tests-" + juce::Uuid().toString());
    folder.createDirectory();
    const auto file = folder.getChildFile ("over.wav");
    auto loud = sing (44100.0, 1.0, [] (double) { return 57.0; });
    for (size_t i = 0; i < loud.size(); ++i)        // with a soft end, or resampling rings there
        loud[i] *= 9.0f * std::min (1.0f, (float) (loud.size() - i) / 4000.0f);
    const float peak = *std::max_element (loud.begin(), loud.end());
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        const float* data[] = { loud.data() };
        writer->writeFromFloatArrays (data, 1, (int) loud.size());
    }
    p.vocal().import (file, 48000);
    settle (p);
    check (p.vocal().status() == Clip::Status::ready && std::abs (p.vocal().analysis()->length - 48000) < 3, "A file at 44.1 kHz is brought to the project's rate");
    Host host (p);
    juce::AudioBuffer<float> silence (2, 48000);
    silence.clear();
    const auto out = side (host.play (silence, 48000), 0);
    check (std::abs (*std::max_element (out.begin(), out.end()) - peak) < 0.05f * peak && peak > 1.5f, "A recording over full scale isn't clipped (peak " + num (peak) + ", played at " + num (*std::max_element (out.begin(), out.end())) + ")");
    check (std::abs (middlePitch (out, 0.2, 0.8) - 57.0) < 0.01, "and is in tune");
    check (Clip::folderFor (idOf (p)).getChildFile ("source.wav").existsAsFile(), "It is stored as it is");
    file.replaceWithText ("this is no sound");
    p.vocal().import (file, 0);
    settle (p);
    check (p.vocal().status() == Clip::Status::ready && p.vocal().problem().contains ("over.wav") && p.vocal().notes().size() == 1, "A file that can't be read is refused, and the vocal stays");
    folder.deleteRecursively();
}

void window (const juce::File& pictures, const juce::File& vocal)
{
    Processor p;
    p.prepareToPlay (rate, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto& panel = dynamic_cast<Editor&> (*editor).content();
    auto& roll = panel.notes();
    const bool draw = pictures != juce::File();
    check (editor->getWidth() == Panel::width && ! panel.pitch.isEnabled() && ! panel.play.isEnabled(), "An empty window has nothing to turn");
    if (draw)
        snapshot (*editor, pictures.getChildFile ("empty.png"));
    p.vocal().arm();
    panel.refresh();
    check (panel.transfer.getToggleState(), "Transfer is lit while it waits");
    if (draw)
        snapshot (*editor, pictures.getChildFile ("armed.png"));
    panel.transfer.onClick();
    check (! panel.transfer.getToggleState() && p.vocal().status() == Clip::Status::empty, "and can be called off");

    const auto sung = sing (rate, 3.0, tune, 0.002);
    p.vocal().load ({ rate, (int) sung.size(), { sung } }, 0);
    settle (p);
    panel.refresh();
    check (panel.message() == "3 notes" && panel.pitch.isEnabled(), "Says what is there: " + panel.message().toStdString());
    p.vocal().setKey ({ 9, 2 });    // A minor
    const double hop = p.vocal().analysis()->track.hop;
    const auto middle = [&] (int i) { const auto& n = p.vocal().notes()[(size_t) i]; return juce::Point<float> (roll.xAt (0.5 * (n.start + n.end) * hop), roll.yAt (n.pitch())); };
    const auto pitchOf = [&] (int i) { return p.vocal().notes()[(size_t) i].pitch(); };
    const auto oneUp = [&] { return juce::Point<float> (0.0f, roll.yAt (61.0f) - roll.yAt (60.0f)); };

    click (roll, middle (1));
    check (roll.chosen() == std::vector<int> { 1 } && panel.merge.isEnabled() == false, "A click chooses a note");
    drag (roll, middle (1), middle (1) + oneUp() * 1.1f);
    check (std::abs (pitchOf (1) - 62.0f) < 1e-3f, "Dragged up, it lands on the key: " + num (pitchOf (1)));
    drag (roll, middle (1), middle (1) + oneUp() * 0.4f, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
    check (std::abs (pitchOf (1) - 62.4f) < 0.02f, "With Option it goes anywhere: " + num (pitchOf (1)));
    roll.mouseDoubleClick (mouse (roll, middle (0), middle (0), juce::ModifierKeys::leftButtonModifier, 2));
    check (std::abs (pitchOf (0) - 57.0f) < 1e-3f, "A double-click puts a note right: " + num (pitchOf (0)));
    p.vocal().undo();
    p.vocal().undo();
    p.vocal().undo();
    panel.refresh();
    check (p.vocal().notes()[0].shift == 0.0f && p.vocal().notes()[1].shift == 0.0f && ! panel.undo.isEnabled() && panel.redo.isEnabled(), "Three undos take it all back");

    click (roll, { roll.xAt (1.7), roll.yAt (63.0f) });
    check (roll.chosen().empty(), "A click beside the notes lets go");
    drag (roll, { roll.xAt (0.1), roll.yAt (66.0f) }, { roll.xAt (1.5), roll.yAt (56.0f) });
    check (roll.chosen() == std::vector<int> { 0, 1 } && panel.merge.isEnabled(), "A net catches two");
    drag (panel.drift, { 20.0f, 20.0f }, { 20.0f - 400.0f, 20.0f });
    check (p.vocal().notes()[0].drift == 0.0f && p.vocal().notes()[1].drift == 0.0f && p.vocal().notes()[2].drift == 1.0f && panel.drift.value() == 0.0, "Controls work on the chosen notes");
    panel.modulation.onSet (50.0);
    check (p.vocal().notes()[0].modulation == 0.5f && p.vocal().notes()[2].modulation == 1.0f, "Vibrato has its own");
    panel.merge.onClick();
    check (p.vocal().notes().size() == 2 && roll.chosen() == std::vector<int> { 0 }, "Merge makes them one");
    panel.undo.onClick();
    check (p.vocal().notes().size() == 3, "and Undo two");
    panel.split.onClick();
    click (roll, { roll.xAt (0.5), roll.yAt (pitchOf (0)) });
    check (p.vocal().notes().size() == 4, "Split cuts where you click");
    panel.split.onClick();
    check (! roll.isSplitting(), "and is put away again");
    panel.undo.onClick();
    roll.choose ({});
    panel.reset.onClick();
    bool plain = true;
    for (const auto& n : p.vocal().notes())
        plain = plain && n.shift == 0.0f && n.drift == 1.0f && n.modulation == 1.0f;
    check (plain, "Reset without a choice resets all");

    drag (panel.steady, { 5.0f, 30.0f }, { 5.0f + 130.0f, 30.0f });
    check (std::abs (panel.steady.value() - 50.0) < 1.0 && std::abs (p.vocal().notes()[2].drift - 0.5f) < 0.01f && std::abs (pitchOf (0) - 57.0f) < 1e-3f, "Correct Pitch works while its slider moves");
    panel.steady.onSet (0.0);
    panel.correct.onClick();
    check (std::abs (pitchOf (0) - 57.0f) < 1e-3f && std::abs (pitchOf (1) - 60.0f) < 1e-3f && std::abs (pitchOf (2) - 64.0f) < 1e-3f, "Correct puts all on A minor: " + num (pitchOf (0)) + " " + num (pitchOf (1)) + " " + num (pitchOf (2)));

    panel.keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
    panel.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    check (roll.chosen().size() == 1 && std::abs (pitchOf (roll.chosen()[0]) - 59.0f) < 1e-3f, "Arrow keys walk and move along the key");
    check (! panel.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)), "The space bar stays Logic's");
    panel.pitch.startTyping();
    panel.pitch.typing()->setText ("-1,25", false);
    panel.pitch.typing()->onReturnKey();
    check (std::abs (p.vocal().notes()[(size_t) roll.chosen()[0]].shift + 1.25f) < 1e-4f, "Numbers can be typed, with a comma too");
    panel.bypass.onClick();
    panel.refresh();
    check (p.bypassSwitch().get() && panel.message() == "Bypassed", "Bypass says so");
    panel.bypass.onClick();

    juce::MouseWheelDetails wheel {};
    wheel.deltaY = 1.0f;
    const double under = roll.secondsAt (500.0f);
    roll.mouseWheelMove (mouse (roll, { 500.0f, 100.0f }, { 500.0f, 100.0f }, juce::ModifierKeys::commandModifier), wheel);
    check (std::abs (roll.secondsAt (500.0f) - under) < 0.01 && roll.secondsAt (900.0f) - roll.secondsAt (500.0f) < 0.6, "Zooming keeps what is under the pointer in place");
    for (int i = 0; i < 40; ++i)
        roll.mouseMagnify (mouse (roll, { 700.0f, 100.0f }, { 700.0f, 100.0f }, {}), i < 20 ? 3.0f : 0.3f);
    check (std::abs (roll.secondsAt ((float) Roll::side)) < 1e-6 && std::abs (roll.secondsAt ((float) roll.getWidth()) - 3.0) < 1e-3, "and stops at the ends");

    // A shorter vocal comes in, and someone clicks before the window has noticed.
    {
        const auto brief = sing (rate, 0.8, [] (double t) { return t < 0.1 || t > 0.7 ? none : 62.3; });
        const std::vector<std::function<void()>> acts {
            [&] { panel.keyPressed (juce::KeyPress (juce::KeyPress::upKey)); },
            [&] { panel.modulation.onSet (0.0); },
            [&] { panel.correct.onClick(); },
            [&] { panel.merge.onClick(); },
            [&] { panel.reset.onClick(); },
            [&] { click (roll, { roll.xAt (2.3), roll.yAt (64.2f) }); },
            [&] { roll.mouseDoubleClick (mouse (roll, { roll.xAt (0.4), roll.yAt (62.3f) }, {}, juce::ModifierKeys::leftButtonModifier, 2)); },
            [&] { roll.mouseDrag (mouse (roll, { 500.0f, 150.0f }, { 500.0f, 200.0f })); },
            [&] { panel.modulation.onMove (-50.0); },
            [&] { snapshot (*editor, juce::File(), 1.0f); },
        };
        bool fine = true;
        for (const auto& act : acts)
        {
            p.vocal().load ({ rate, (int) sung.size(), { sung } }, 0);
            settle (p);
            panel.refresh();
            roll.choose ({ 1, 2 });
            panel.modulation.onStart();
            roll.mouseDown (mouse (roll, middle (2), middle (2)));
            p.vocal().load ({ rate, (int) brief.size(), { brief } }, 0);
            settle (p);
            act();
            fine = fine && p.vocal().notes().size() == 1;
            roll.mouseUp (mouse (roll, middle (0), middle (0)));
            panel.refresh();
        }
        check (fine, "A vocal that is replaced in the middle of an edit is no trouble");
    }

    editor->setSize (Panel::width * 3 / 2, Panel::height * 3 / 2);
    check (std::abs (p.windowScale - 1.5f) < 0.01f, "The window remembers its size");
    editor->setSize (Panel::width, Panel::height);
    if (! draw)
        return;

    if (vocal.existsAsFile())
    {
        p.vocal().import (vocal, 0);
        settle (p);
        panel.refresh();
        snapshot (*editor, pictures.getChildFile ("real.png"));
        roll.choose ({});
        panel.correct.onClick();
        settle (p);
        roll.choose ({ 2, 3 });
        panel.refresh();
        roll.follow (1.3, false);
        snapshot (*editor, pictures.getChildFile ("window.png"));
        panel.split.onClick();
        roll.choose ({ 5 });
        panel.drift.startTyping();
        roll.mouseMove (mouse (roll, middle (0), middle (0), {}));
        snapshot (*editor, pictures.getChildFile ("typing.png"));
        panel.drift.typing()->onEscapeKey();
        panel.split.onClick();
        roll.mouseMagnify (mouse (roll, { 400.0f, 100.0f }, { 400.0f, 100.0f }, {}), 3.0f);
        panel.scale.onClick();
        snapshot (*editor, pictures.getChildFile ("menu.png"));
        juce::PopupMenu::dismissAllActiveMenus();
    }
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto here = juce::File::getCurrentWorkingDirectory();
    const bool draw = argc > 2 && juce::String (argv[1]) == "snapshot";
    if (draw)
        here.getChildFile (argv[2]).createDirectory();
    basics();
    transferAndEdit();
    threads();
    stereo();
    projects();
    versionOne();
    imports();
    window (draw ? here.getChildFile (argv[2]) : juce::File(), argc > 3 ? here.getChildFile (argv[3]) : juce::File());
    for (const auto& id : used)
        Clip::folderFor (id).deleteRecursively();
    std::printf ("%s\n", failures == 0 ? "All passed" : (std::to_string (failures) + " failed").c_str());
    return failures == 0 ? 0 : 1;
}
