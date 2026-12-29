// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Clip.h"

#include "Sinc.h"

#include <cstring>
#include <limits>
#include <utility>

using namespace conservative;

namespace
{
constexpr double shortest = 0.25, longest = 1200.0;     // seconds of vocal
constexpr int fileVersion = 2;

int padded (int n) { return ((n >> Take::chunkBits) + 1) << Take::chunkBits; }

Sound resample (const Sound& in, double rate)
{
    Sound out;
    out.rate = rate;
    out.length = (int) std::floor (in.length * rate / in.rate);
    const double step = in.rate / rate;
    const SincReader<64> reader (std::min (1.0, 1.0 / step) * 0.97);
    for (const auto& side : in.sides)
    {
        std::vector<float> v ((size_t) padded (out.length), 0.0f);
        for (int i = 0; i < out.length; ++i)
            v[(size_t) i] = reader.read (side.data(), in.length, i * step);
        out.sides.push_back (std::move (v));
    }
    return out;
}

// Two sides that are the same are one.
void tidy (Sound& s)
{
    if (s.sides.size() > 1 && std::equal (s.sides[0].begin(), s.sides[0].begin() + s.length, s.sides[1].begin()))
        s.sides.resize (1);
    for (auto& side : s.sides)
        side.resize ((size_t) padded (s.length), 0.0f);
}

std::vector<float> middle (const Sound& s)
{
    std::vector<float> m (s.sides[0].begin(), s.sides[0].begin() + s.length);
    if (s.sides.size() > 1)
        for (int i = 0; i < s.length; ++i)
            m[(size_t) i] = 0.5f * (m[(size_t) i] + s.sides[1][(size_t) i]);
    return m;
}

bool readSound (const juce::File& file, Sound& s, juce::String& problem)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0)
    {
        problem = "Can't read " + file.getFileName() + ". Use a wav, aiff, m4a, mp3 or flac file.";
        return false;
    }
    s.rate = reader->sampleRate;
    s.length = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (longest * s.rate));
    if (s.length < shortest * s.rate)
    {
        problem = file.getFileName() + " is too short.";
        return false;
    }
    juce::AudioBuffer<float> audio (std::min (2, (int) reader->numChannels), s.length);
    if (! reader->read (&audio, 0, s.length, 0, true, true))
    {
        problem = "Can't read " + file.getFileName() + " to the end.";
        return false;
    }
    s.sides.clear();
    for (int c = 0; c < audio.getNumChannels(); ++c)
        s.sides.emplace_back (audio.getReadPointer (c), audio.getReadPointer (c) + s.length);
    return true;
}

// FLAC, or 32-bit WAV when the recording goes over full scale and FLAC would clip it.
bool writeSound (const juce::File& folder, const Sound& s)
{
    float peak = 0.0f;
    for (const auto& side : s.sides)
        for (int i = 0; i < s.length; ++i)
            peak = std::max (peak, std::abs (side[(size_t) i]));
    const bool over = peak >= 0.9999f;
    if (! folder.createDirectory())
        return false;
    std::unique_ptr<juce::OutputStream> stream = folder.getChildFile (over ? "source.wav" : "source.flac").createOutputStream();
    if (stream == nullptr)
        return false;
    auto options = juce::AudioFormatWriterOptions {}.withSampleRate (s.rate).withNumChannels ((int) s.sides.size()).withBitsPerSample (over ? 32 : 24);
    if (over)
        options = options.withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    juce::FlacAudioFormat flac;
    juce::WavAudioFormat wav;
    auto writer = over ? wav.createWriterFor (stream, options) : flac.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;
    const float* sides[2] = { s.sides[0].data(), s.sides.back().data() };
    return writer->writeFromFloatArrays (sides, (int) s.sides.size(), s.length);
}

void writeAnalysis (const juce::File& file, const Analysis& a)
{
    juce::MemoryOutputStream out;
    const int frames = a.track.frames();
    out.writeInt (fileVersion);
    out.writeDouble (a.rate);
    out.writeInt (a.length);
    out.writeDouble (a.track.hop);
    out.writeInt (frames);
    out.write (a.track.midi.data(), (size_t) frames * sizeof (float));
    out.write (a.track.level.data(), (size_t) frames * sizeof (float));
    out.writeInt ((int) a.phrases.size());
    for (const auto& p : a.phrases)
    {
        out.writeInt (p.first);
        out.writeInt (p.last);
        out.writeInt ((int) p.cycles.size());
        out.write (p.cycles.data(), p.cycles.size() * sizeof (double));
    }
    file.replaceWithData (out.getData(), out.getDataSize());
}

std::shared_ptr<Analysis> readAnalysis (const juce::File& file, double rate, int length)
{
    juce::MemoryBlock data;
    if (! file.existsAsFile() || ! file.loadFileAsData (data))
        return {};
    juce::MemoryInputStream in (data, false);
    auto a = std::make_shared<Analysis>();
    if (in.readInt() != fileVersion)
        return {};
    a->rate = in.readDouble();
    a->length = in.readInt();
    a->track.hop = in.readDouble();
    const int frames = in.readInt();
    if (std::abs (a->rate - rate) > 0.01 || a->length != length || std::abs (a->track.hop - Track().hop) > 1e-9
        || frames < 0 || (juce::int64) frames * 8 > in.getNumBytesRemaining())
        return {};
    a->track.midi.resize ((size_t) frames);
    a->track.level.resize ((size_t) frames);
    in.read (a->track.midi.data(), frames * (int) sizeof (float));
    in.read (a->track.level.data(), frames * (int) sizeof (float));
    const int phrases = in.readInt();
    if (phrases < 0 || phrases > frames)
        return {};
    int last = 0;
    double end = -1.0e9;
    for (int i = 0; i < phrases; ++i)
    {
        Phrase p;
        p.first = in.readInt();
        p.last = in.readInt();
        const int cycles = in.readInt();
        if (p.first < last || p.last <= p.first || p.last > frames || cycles < 4 || (juce::int64) cycles * 8 > in.getNumBytesRemaining())
            return {};
        last = p.last;
        p.cycles.resize ((size_t) cycles);
        in.read (p.cycles.data(), cycles * (int) sizeof (double));
        for (const double c : p.cycles)
        {
            if (! (c > end) || c > length + rate)
                return {};
            end = c;
        }
        end -= 1.0;     // the next phrase may start where this one stops
        a->phrases.push_back (std::move (p));
    }
    return a;
}

float loudness (float dB) noexcept { return std::exp (dB * 0.11512925f); }

bool same (const std::vector<float>& a, const std::vector<float>& b, int from, int to)
{
    return std::memcmp (a.data() + from, b.data() + from, (size_t) (to - from) * sizeof (float)) == 0;
}

bool safe (const juce::String& id) { return id.isNotEmpty() && id.length() <= 64 && id.containsOnly ("0123456789abcdefABCDEF-"); }
} // namespace

Clip::Clip() : juce::Thread ("Conservative")
{
    startThread (juce::Thread::Priority::low);
}

Clip::~Clip()
{
    cancelPendingUpdate();
    stopTimer();
    signalThreadShouldExit();
    notify();
    stopThread (10000);
    delete current.exchange (nullptr);
    sweep (true);
    dropReels();
}

void Clip::prepare (double rate)
{
    hostRate = rate;
    settle();
}

void Clip::tend()
{
    handleUpdateNowIfNeeded();
    if (isTimerRunning())
        timerCallback();
}

// Audio thread --------------------------------------------------------------

const Take* Clip::enter() noexcept
{
    visits.fetch_add (1);
    return current.load();
}

void Clip::leave() noexcept { visits.fetch_add (1); }

void Clip::record (const float* const* sides, int sideCount, int n, bool playing, int64_t position, bool offline) noexcept
{
    auto now = tape.load (std::memory_order_acquire);
    if (now == Tape::armed && playing)
    {
        tapeStart = tapeNext = position;
        tapeSides = sideCount;
        tapeLength.store (0, std::memory_order_relaxed);
        tape.store (now = Tape::running, std::memory_order_release);
    }
    if (now != Tape::running)
        return;

    // Stopping, looping and jumping end the transfer. Some hosts give the same position for parts of one block, which is no jump.
    if (! playing || std::abs (position - tapeNext) > 8192)
    {
        tape.store (Tape::full, std::memory_order_release);
        return;
    }
    int at = tapeLength.load (std::memory_order_relaxed);
    for (int done0 = 0; done0 < n;)
    {
        const int r = at / reelLength, spot = at % reelLength, take = std::min (n - done0, reelLength - spot);
        if (r >= mostReels)
        {
            tape.store (Tape::full, std::memory_order_release);
            break;
        }
        if (offline && reels[(size_t) r].load (std::memory_order_acquire) == nullptr)
            addReels (r + 1);       // a bounce runs faster than the timer, and may allocate
        auto* reel = reels[(size_t) r].load (std::memory_order_acquire);
        if (reel == nullptr)
        {
            tape.store (Tape::full, std::memory_order_release);
            break;
        }
        for (int c = 0; c < tapeSides; ++c)
            std::copy (sides[c] + done0, sides[c] + done0 + take, reel->sides[(size_t) c].data() + spot);
        done0 += take;
        at += take;
        tapeLength.store (at, std::memory_order_release);
    }
    tapeNext += n;
}

// Transfer ------------------------------------------------------------------

void Clip::addReels (int upTo)
{
    for (int r = 0; r < std::min (upTo, mostReels); ++r)
        if (reels[(size_t) r].load (std::memory_order_acquire) == nullptr)
        {
            auto reel = std::make_unique<Reel>();
            for (auto& side : reel->sides)
                side.assign ((size_t) reelLength, 0.0f);
            Reel* expected = nullptr;
            if (reels[(size_t) r].compare_exchange_strong (expected, reel.get()))
                reel.release();
        }
}

void Clip::dropReels()
{
    for (auto& r : reels)
        delete r.exchange (nullptr);
}

void Clip::waitForAudio() const noexcept
{
    // The block that runs right now may have seen the old state. Let it finish.
    const auto visit = visits.load();
    for (int i = 0; (visit & 1) != 0 && visits.load() == visit && i < 500; ++i)
        juce::Thread::sleep (1);
}

bool Clip::arm()
{
    const double rate = hostRate.load();
    if (rate <= 0.0)
    {
        fail ("Press play once, then try again.");
        return false;
    }
    fail ({});
    previewing = false;
    tape = Tape::idle;
    waitForAudio();
    dropReels();
    tapeRate = rate;
    reelLength = (int) (reelSeconds * rate);
    tapeLength = 0;
    addReels (reelsAhead);
    tape.store (Tape::armed, std::memory_order_release);
    state = Status::armed;
    ++changes;
    startTimer (50);
    return true;
}

void Clip::disarm()
{
    stopTimer();
    tape = Tape::idle;
    waitForAudio();
    dropReels();
    const std::lock_guard<std::mutex> lock (door);
    state = known != nullptr ? Status::ready : (kept != nullptr ? Status::missing : Status::empty);
    ++changes;
}

double Clip::recordedSeconds() const noexcept
{
    const double rate = hostRate.load();
    return rate > 0.0 ? tapeLength.load() / rate : 0.0;
}

void Clip::timerCallback()
{
    switch (tape.load (std::memory_order_acquire))
    {
        case Tape::idle: stopTimer(); break;
        case Tape::armed: break;
        case Tape::running:
            if (state.exchange (Status::recording) != Status::recording)
                ++changes;
            addReels (tapeLength.load() / reelLength + reelsAhead);
            break;
        case Tape::full: takeTape(); break;
    }
}

void Clip::takeTape()
{
    stopTimer();
    Sound s;
    s.rate = tapeRate;
    s.length = tapeLength.load();
    if (s.length < shortest * s.rate)
    {
        disarm();
        fail ("That was too short. Press Transfer and play the vocal again.");
        return;
    }
    for (int c = 0; c < tapeSides; ++c)
    {
        std::vector<float> side ((size_t) s.length);
        for (int at = 0; at < s.length; at += reelLength)
        {
            const auto& from = reels[(size_t) (at / reelLength)].load()->sides[(size_t) c];
            std::copy (from.begin(), from.begin() + std::min (reelLength, s.length - at), side.begin() + at);
        }
        s.sides.push_back (std::move (side));
    }
    tape = Tape::idle;
    waitForAudio();
    dropReels();
    load (std::move (s), tapeStart);
}

bool Clip::canRead (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;caf;ogg"); }

void Clip::import (const juce::File& file, int64_t start)
{
    Job j;
    j.file = file;
    j.id = juce::Uuid().toDashedString();
    j.start = hostRate.load() > 0.0 ? (double) start / hostRate.load() : 0.0;
    submit (std::move (j));
}

void Clip::load (Sound s, int64_t start)
{
    Job j;
    j.id = juce::Uuid().toDashedString();
    j.start = (double) start / s.rate;
    j.sound = std::move (s);
    submit (std::move (j));
}

void Clip::submit (Job j)
{
    if (isRecording())
        disarm();
    fail ({});
    previewing = false;
    part = 0.0f;
    state = Status::loading;
    ++changes;
    {
        const std::lock_guard<std::mutex> lock (door);
        j.ticket = ++ticket;
        job = std::move (j);
        done.reset();
    }
    notify();
}

juce::String Clip::problem() const
{
    const std::lock_guard<std::mutex> lock (door);
    return trouble;
}

void Clip::fail (const juce::String& words)
{
    const std::lock_guard<std::mutex> lock (door);
    trouble = words;
}

// Notes ---------------------------------------------------------------------

void Clip::settle()
{
    if (juce::MessageManager::existsAndIsCurrentThread())
        handleAsyncUpdate();
    else
        triggerAsyncUpdate();
}

void Clip::handleAsyncUpdate()
{
    ++changes;
    std::optional<Done> finished;
    std::unique_ptr<juce::XmlElement> project;
    double formant = 0.0;
    const double rate = hostRate.load();
    {
        const std::lock_guard<std::mutex> lock (door);
        finished = std::move (done);
        done.reset();
        if (rate > 0.0)
            project = std::move (waiting);
        formant = waitingFormant;
    }
    if (isRecording() && std::abs (rate - tapeRate) > 0.5)
        disarm();
    if (finished)
        adopt (std::move (*finished));
    if (project != nullptr)
        restore (*project, formant);
    else if (known != nullptr && rate > 0.0 && std::abs (known->rate - rate) > 0.5 && state == Status::ready)
        restore (*save(), 0.0);     // the project now runs at another rate
}

void Clip::adopt (Done d)
{
    known = std::move (d.analysis);
    past.clear();
    future.clear();
    melody = d.saved ? revive (*known, *d.saved) : findNotes (known->track);
    guess = guessKey (d.saved ? findNotes (known->track) : melody);
    {
        const std::lock_guard<std::mutex> lock (door);
        kept.reset();
        if (! stored.key || (! d.saved && ! stored.chosen))
            stored.key = guess;
        scale = *stored.key;
        stored.id = d.id;
        stored.start = d.start;
        stored.notes = melody;
    }
    previewAt = 0;
    state = Status::ready;
    changed();
}

// Notes from a project, on the pitch as it is known now.
Notes Clip::revive (const Analysis& a, const Saved& s) const
{
    const auto fresh = findNotes (a.track);
    const int frames = a.track.frames();
    Notes notes;
    int end = 0;
    for (auto n : s.notes)
    {
        n.start = std::max (n.start, end);
        n.end = std::min (n.end, frames);
        if (n.end - n.start < 2)
            continue;
        int sungFrames = 0;
        for (int i = n.start; i < n.end; ++i)
            sungFrames += a.track.voiced (i) ? 1 : 0;
        if (sungFrames == 0)
            continue;
        end = n.end;
        if (s.old)
        {
            // Version 1 had one control for drift and vibrato together, and heard the centre a little differently.
            const float centre = centreOf (a.track, n.start, n.end);
            n.shift += (n.centre - centre) * (1.0f - n.drift);
            n.centre = centre;
            n.modulation = n.drift;
            n.formant = s.formant;
        }
        const auto keep = [] (float v, float low, float high, float otherwise) { return std::isfinite (v) ? juce::jlimit (low, high, v) : otherwise; };
        n.centre = keep (n.centre, 0.0f, 127.0f, 60.0f);
        n.shift = keep (n.shift, -24.0f, 24.0f, 0.0f);
        n.modulation = keep (n.modulation, 0.0f, 3.0f, 1.0f);
        n.drift = keep (n.drift, 0.0f, 3.0f, 1.0f);
        n.formant = keep (n.formant, -12.0f, 12.0f, 0.0f);
        n.gain = keep (n.gain, -60.0f, 12.0f, 0.0f);
        notes.push_back (n);
    }
    if (! s.old)
        return notes;

    // A line drawn with version 1's pencil becomes a note of its own, moved to where the line was, with as much vibrato as it kept.
    const auto drawn = [&] (int i) { return i >= 0 && i < (int) s.drawn.size() && ! std::isnan (s.drawn[(size_t) i]); };
    for (int i = 0; i <= (int) s.drawn.size(); ++i)
        if (drawn (i) != drawn (i - 1))
            for (size_t k = 0; k < notes.size(); ++k)
                if (i > notes[k].start && i < notes[k].end)
                {
                    splitNote (notes, a.track, (int) k, i);
                    break;
                }
    for (auto& n : notes)
    {
        double all = 0.0, count = 0.0, x = 0.0, y = 0.0, xx = 0.0, xy = 0.0;
        for (int i = n.start; i < n.end; ++i)
        {
            all += a.track.voiced (i) ? 1.0 : 0.0;
            if (! a.track.voiced (i) || ! drawn (i))
                continue;
            const double u = a.track.midi[(size_t) i] - n.centre, v = s.drawn[(size_t) i] - n.centre;
            count += 1.0;
            x += u;
            y += v;
            xx += u * u;
            xy += u * v;
        }
        if (count <= 0.5 * all)
            continue;
        const double spread = xx - x * x / count, slope = spread > 1e-6 ? (xy - x * y / count) / spread : 1.0;
        n.modulation = n.drift = (float) juce::jlimit (0.0, 1.0, slope);
        n.shift = (float) juce::jlimit (-24.0, 24.0, (y - n.drift * x) / count);
    }

    const bool edited = std::any_of (notes.begin(), notes.end(), [] (const Note& n) { return std::abs (n.shift) > 1e-4f || n.drift != 1.0f; });
    Notes all;
    if (edited)
        all = notes;
    // What version 1 didn't take for singing has notes now.
    for (auto n : fresh)
    {
        n.formant = s.formant;
        if (! edited || std::none_of (notes.begin(), notes.end(), [&] (const Note& o) { return o.start < n.end && n.start < o.end; }))
            all.push_back (n);
    }
    std::sort (all.begin(), all.end(), [] (const Note& x, const Note& y) { return x.start < y.start; });
    return all;
}

void Clip::changed()
{
    ++changes;
    if (known == nullptr)
        return;
    lines = std::make_shared<Curves> (makeCurves (known->track, melody));
    {
        const std::lock_guard<std::mutex> lock (door);
        stored.notes = melody;
        order = Order { known, lines };
    }
    notify();
}

void Clip::setKey (Key k)
{
    scale = k;
    ++changes;
    const std::lock_guard<std::mutex> lock (door);
    stored.key = k;
    stored.chosen = true;
}

void Clip::setNotes (Notes n)
{
    if (n == melody)
        return;
    melody = std::move (n);
    changed();
}

void Clip::remember()
{
    if (! past.empty() && past.back() == melody)
        return;
    past.push_back (melody);
    if (past.size() > 100)
        past.erase (past.begin());
    future.clear();
}

void Clip::undo()
{
    // Skip steps that changed nothing in the end.
    while (! past.empty() && past.back() == melody)
        past.pop_back();
    if (past.empty())
        return;
    future.push_back (std::move (melody));
    melody = std::move (past.back());
    past.pop_back();
    changed();
}

void Clip::redo()
{
    if (future.empty())
        return;
    past.push_back (std::move (melody));
    melody = std::move (future.back());
    future.pop_back();
    changed();
}

// Projects ------------------------------------------------------------------

juce::File Clip::folderFor (const juce::String& id)
{
    // In the user's own Library, where no permission has to be asked for. Version 1 kept its clips here too.
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Application Support/Hiccup Audio/Conservative/Clips").getChildFile (id);
}

std::unique_ptr<juce::XmlElement> Clip::save() const
{
    const std::lock_guard<std::mutex> lock (door);
    if (waiting != nullptr || kept != nullptr)
        return std::make_unique<juce::XmlElement> (waiting != nullptr ? *waiting : *kept);
    auto xml = std::make_unique<juce::XmlElement> ("CLIP");
    xml->setAttribute ("version", 2);
    if (stored.key)
    {
        xml->setAttribute ("key", stored.key->root);
        xml->setAttribute ("scale", stored.key->scale);
        xml->setAttribute ("chosen", stored.chosen);
    }
    if (stored.id.isEmpty())
        return xml;
    xml->setAttribute ("uuid", stored.id);
    xml->setAttribute ("start", stored.start);
    juce::String text;
    for (const auto& n : stored.notes)
        text << n.start << ' ' << n.end << ' ' << juce::String (n.centre, 6) << ' ' << juce::String (n.shift, 6) << ' ' << juce::String (n.modulation, 5)
             << ' ' << juce::String (n.drift, 5) << ' ' << juce::String (n.formant, 4) << ' ' << juce::String (n.gain, 4) << ';';
    xml->createNewChildElement ("NOTES")->addTextElement (text);
    return xml;
}

void Clip::restore (const juce::XmlElement& xml, double oldFormant)
{
    if (! juce::MessageManager::existsAndIsCurrentThread() || hostRate.load() <= 0.0)
    {
        {
            const std::lock_guard<std::mutex> lock (door);
            waiting = std::make_unique<juce::XmlElement> (xml);
            waitingFormant = oldFormant;
        }
        triggerAsyncUpdate();
        return;
    }

    const auto id = xml.getStringAttribute ("uuid");
    Saved saved;
    saved.old = xml.getIntAttribute ("version", 1) < 2;
    saved.formant = (float) oldFormant;
    if (const auto* text = xml.getChildByName ("NOTES"))
    {
        juce::StringArray items;
        items.addTokens (text->getAllSubText(), ";", {});
        for (const auto& item : items)
        {
            juce::StringArray f;
            f.addTokens (item, " \n\r\t", {});
            f.removeEmptyStrings();
            if (f.size() != (saved.old ? 5 : 8))
                continue;
            Note n;
            n.start = std::max (0, f[0].getIntValue());
            n.end = f[1].getIntValue();
            n.centre = f[2].getFloatValue();
            n.shift = f[3].getFloatValue();
            if (saved.old)
                n.drift = f[4].getFloatValue();
            else
            {
                n.modulation = f[4].getFloatValue();
                n.drift = f[5].getFloatValue();
                n.formant = f[6].getFloatValue();
                n.gain = f[7].getFloatValue();
            }
            saved.notes.push_back (n);
        }
    }
    if (const auto* drawn = xml.getChildByName ("DRAWN"))
    {
        const int frames = juce::jlimit (0, (int) (longest / Track().hop) + 1, drawn->getIntAttribute ("frames"));
        saved.drawn.assign ((size_t) frames, std::numeric_limits<float>::quiet_NaN());
        for (const auto* run : drawn->getChildWithTagNameIterator ("RUN"))
        {
            juce::MemoryOutputStream data;
            const int first = run->getIntAttribute ("start");
            if (first >= 0 && juce::Base64::convertFromBase64 (data, run->getStringAttribute ("data")))
                for (size_t i = 0; (i + 1) * sizeof (float) <= data.getDataSize() && (size_t) first + i < saved.drawn.size(); ++i)
                    std::memcpy (&saved.drawn[(size_t) first + i], (const char*) data.getData() + i * sizeof (float), sizeof (float));
        }
    }

    // Until the vocal is back, the project still has to save what it came with.
    known.reset();
    melody.clear();
    lines = std::make_shared<Curves>();
    past.clear();
    future.clear();
    ++changes;
    const auto folder = folderFor (id);
    const auto file = folder.getChildFile (folder.getChildFile ("source.wav").existsAsFile() ? "source.wav" : "source.flac");
    const bool found = safe (id) && file.existsAsFile();
    const double seconds = xml.hasAttribute ("start") ? xml.getDoubleAttribute ("start") : -1.0;
    {
        const std::lock_guard<std::mutex> lock (door);
        stored = {};
        // Version 1 wrote C major into every project, even an empty one.
        if (xml.hasAttribute ("key") && ! (saved.old && id.isEmpty()))
        {
            stored.chosen = xml.getBoolAttribute ("chosen", saved.old);
            stored.key = scale = { juce::jlimit (0, 11, xml.getIntAttribute ("key")), juce::jlimit (0, (int) scales().size() - 1, xml.getIntAttribute ("scale")) };
        }
        ++ticket;
        job.reset();
        done.reset();
        order.reset();
        wipe = true;
        trouble.clear();
        waiting.reset();
        kept = id.isNotEmpty() ? std::make_unique<juce::XmlElement> (xml) : nullptr;
    }
    notify();
    if (! found)
    {
        state = id.isEmpty() ? Status::empty : Status::missing;
        return;
    }
    Job j;
    j.file = file;
    j.id = id;
    j.isStored = true;
    j.start = seconds;
    if (seconds < 0.0)      // version 1 counted samples, at the rate the vocal was recorded at
        j.start = -1.0 - (double) xml.getStringAttribute ("hostStart").getLargeIntValue();
    j.saved = std::move (saved);
    part = 0.0f;
    state = Status::loading;
    {
        const std::lock_guard<std::mutex> lock (door);
        j.ticket = ++ticket;
        job = std::move (j);
    }
    notify();
}

// Background ----------------------------------------------------------------

void Clip::run()
{
    while (! threadShouldExit())
    {
        std::optional<Job> next;
        bool hasOrder = false, clear = false;
        {
            const std::lock_guard<std::mutex> lock (door);
            clear = std::exchange (wipe, false);
            next = std::move (job);
            job.reset();
            hasOrder = order.has_value();
        }
        if (clear)
        {
            retire (current.exchange (nullptr));
            source.reset();
            studied.reset();
            applied.reset();
            sung.clear();
            rendering = false;
        }
        if (next)
            work (std::move (*next));
        else if (hasOrder)
            render();
        else
        {
            sweep (false);
            wait (retired.empty() ? -1 : 50);
        }
    }
}

void Clip::work (Job j)
{
    rendering = false;
    doing = j.ticket;
    const auto stale = [this] { return threadShouldExit() || doing != ticket.load(); };
    Sound s;
    juce::String problem;
    if (j.sound)
        s = std::move (*j.sound);
    else if (! readSound (j.file, s, problem))
    {
        if (stale())
            return;
        const std::lock_guard<std::mutex> lock (door);
        trouble = problem;
        state = studied != nullptr ? Status::ready : (kept != nullptr ? Status::missing : Status::empty);
        triggerAsyncUpdate();
        return;
    }
    if (j.isStored && j.start < 0.0)
        j.start = (-1.0 - j.start) / s.rate;
    tidy (s);
    if (! j.isStored && ! writeSound (folderFor (j.id), s))
        fail ("The vocal can't be saved to " + folderFor (j.id).getParentDirectory().getFullPathName() + ". It will be gone when you close the project.");
    const double rate = hostRate.load() > 0.0 ? hostRate.load() : s.rate;
    if (std::abs (rate - s.rate) > 0.5)
        s = resample (s, rate);
    s.rate = rate;

    if (stale())
        return;
    state = Status::analysing;
    triggerAsyncUpdate();
    const auto file = folderFor (j.id).getChildFile ("analysis.bin");
    std::shared_ptr<Analysis> a = j.isStored ? readAnalysis (file, s.rate, s.length) : nullptr;
    if (a == nullptr)
    {
        a = std::make_shared<Analysis>();
        a->rate = s.rate;
        a->length = s.length;
        const auto x = middle (s);
        const auto go = [this, stale] (float from, float to)
        {
            return [this, stale, from, to] (float p)
            {
                part = from + p * (to - from);
                return ! stale();
            };
        };
        a->track = trackPitch (x.data(), s.length, s.rate, go (0.0f, 0.2f));
        if (stale())
            return;
        a->phrases = findPhrases (x.data(), s.length, s.rate, a->track, go (0.2f, 1.0f));
        if (stale())
            return;
        writeAnalysis (file, *a);
    }

    {
        const std::lock_guard<std::mutex> lock (door);
        if (stale())
            return;     // and what was there before still plays, and can be edited
        source = std::make_shared<Sound> (std::move (s));
        studied = a;
        applied.reset();
        sung.assign (a->phrases.size(), {});
        takeStart = (int64_t) std::llround (j.start * a->rate);
        done = Done { a, j.id, j.start, std::move (j.saved) };
        order.reset();
    }
    triggerAsyncUpdate();
}

void Clip::render()
{
    Order now;
    {
        const std::lock_guard<std::mutex> lock (door);
        if (! order)
            return;
        now = std::move (*order);
        order.reset();
    }
    if (now.of != studied || source == nullptr)
        return;
    const int n = source->length, frames = studied->track.frames();
    const auto stop = [this]
    {
        if (threadShouldExit() || doing != ticket.load())
            return true;
        const std::lock_guard<std::mutex> lock (door);
        return order.has_value();
    };

    // What has been rendered so far, phrase by phrase, so that work that is interrupted isn't lost.
    auto held = std::make_shared<Curves>();
    if (applied != nullptr)
        *held = *applied;
    else
    {
        held->shift.assign ((size_t) frames, 0.0f);
        held->formant.assign ((size_t) frames, 0.0f);
        held->gain.assign ((size_t) frames, 0.0f);
    }
    const bool first = applied == nullptr;
    int from = n, to = 0;
    const auto touch = [&] (int a, int b)
    {
        from = std::min (from, std::max (0, a));
        to = std::max (to, std::min (n, b));
    };

    const auto& gain = now.curves->gain;
    if (! same (held->gain, gain, 0, frames))
    {
        int a = 0, b = frames;
        while (held->gain[(size_t) a] == gain[(size_t) a])
            ++a;
        while (held->gain[(size_t) b - 1] == gain[(size_t) b - 1])
            --b;
        held->gain = gain;
        const double hop = studied->track.hop * studied->rate;
        touch ((int) ((a - 1) * hop), b >= frames ? n : (int) ((b + 1) * hop) + 1);
    }

    double shown = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i < studied->phrases.size(); ++i)
    {
        const auto& p = studied->phrases[i];
        if (same (held->shift, now.curves->shift, p.first, p.last) && same (held->formant, now.curves->formant, p.first, p.last))
            continue;
        if (stop())
            break;
        rendering = true;
        int a = 0, b = 0;
        rangeOf (p, n, a, b);
        const bool edited = std::any_of (now.curves->shift.begin() + p.first, now.curves->shift.begin() + p.last, [] (float v) { return v != 0.0f; })
                         || std::any_of (now.curves->formant.begin() + p.first, now.curves->formant.begin() + p.last, [] (float v) { return v != 0.0f; });
        for (size_t c = 0; c < 2; ++c)
        {
            auto& out = sung[i][c];
            if (! edited || c >= source->sides.size())
            {
                std::vector<float>().swap (out);
                continue;
            }
            out.resize ((size_t) (b - a));
            renderPhrase (source->sides[c].data(), n, studied->rate, studied->track, p, now.curves->shift.data(), now.curves->formant.data(), out.data());
        }
        std::copy (now.curves->shift.begin() + p.first, now.curves->shift.begin() + p.last, held->shift.begin() + p.first);
        std::copy (now.curves->formant.begin() + p.first, now.curves->formant.begin() + p.last, held->formant.begin() + p.first);
        touch (a, b);
        // Edits to a long vocal are heard as they get ready. A project that opens is heard when all of it is.
        if (! first && juce::Time::getMillisecondCounterHiRes() - shown > 300.0)
        {
            applied = held;
            publish (from, to);
            held = std::make_shared<Curves> (*held);
            from = n;
            to = 0;
            shown = juce::Time::getMillisecondCounterHiRes();
        }
    }
    applied = held;
    if (first)
        touch (0, n);
    if (to > from)
        publish (from, to);
    if (! stop())
        rendering = false;
}

void Clip::publish (int from, int to)
{
    const int n = source->length, chunks = padded (n) >> Take::chunkBits;
    const auto* last = current.load();
    auto take = std::make_unique<Take>();
    take->serial = ++serial;
    take->rate = studied->rate;
    take->length = n;
    take->start = takeStart;
    const bool follows = last != nullptr && applied != nullptr && ! last->sung[0].empty() && last->sung[0][0].get() == source->sides[0].data();
    if (! follows)
    {
        from = 0;
        to = n;
    }
    else
    {
        take->past.push_back ({ last->serial, last->now });
        if (last->serial > heard.load())    // two edits within one block: what was heard is further back
            for (size_t i = 0; i < std::min<size_t> (7, last->past.size()); ++i)
                take->past.push_back (last->past[i]);
    }
    std::vector<float> level;       // one factor for each frame, only where there are any
    const auto& gain = applied->gain;
    if (std::any_of (gain.begin(), gain.end(), [] (float g) { return g != 0.0f; }))
    {
        level.resize (gain.size());
        for (size_t i = 0; i < gain.size(); ++i)
            level[i] = loudness (gain[i]);
    }
    const double perSample = 1.0 / (studied->track.hop * studied->rate);
    for (size_t c = 0; c < 2; ++c)
    {
        if (c >= source->sides.size())
        {
            take->now[c] = take->now[0];
            take->sung[c] = take->sung[0];
            continue;
        }
        const float* x = source->sides[c].data();
        const auto plain = [&] (int k) { return Take::Chunk (source, x + ((size_t) k << Take::chunkBits)); };
        if (follows)
        {
            take->now[c] = last->now[c];
            take->sung[c] = last->sung[c];
        }
        else
            for (int k = 0; k < chunks; ++k)
                take->sung[c].push_back (plain (k));
        take->now[c].resize ((size_t) chunks);
        for (int k = from >> Take::chunkBits; k <= (to - 1) >> Take::chunkBits; ++k)
        {
            const int a = k << Take::chunkBits, b = std::min (n, a + Take::chunkSize);
            std::shared_ptr<std::vector<float>> data;
            const auto own = [&]() -> std::vector<float>&
            {
                if (data == nullptr)
                    data = std::make_shared<std::vector<float>> (x + a, x + a + Take::chunkSize);
                return *data;
            };
            for (size_t i = 0; i < sung.size(); ++i)
            {
                const auto& s = sung[i][c];
                if (s.empty())
                    continue;
                int pa = 0, pb = 0;
                rangeOf (studied->phrases[i], n, pa, pb);
                const int u = std::max (a, pa), v = std::min (b, pb);
                if (u < v)
                    std::copy (s.begin() + (u - pa), s.begin() + (v - pa), own().begin() + (u - a));
            }
            if (! level.empty())
            {
                const int f0 = (int) (a * perSample), f1 = std::min ((int) level.size(), (int) (b * perSample) + 2);
                if (std::any_of (level.begin() + std::min (f0, f1), level.begin() + f1, [] (float g) { return g != 1.0f; }))
                    for (int i = a; i < b; ++i)
                    {
                        const double at = i * perSample;
                        const size_t f = std::min (level.size() - 1, (size_t) at), g = std::min (level.size() - 1, f + 1);
                        own()[(size_t) (i - a)] *= level[f] + (float) (at - (double) f) * (level[g] - level[f]);
                    }
            }
            take->now[c][(size_t) k] = data != nullptr ? Take::Chunk (data, data->data()) : plain (k);
        }
    }
    retire (current.exchange (take.release()));
}

void Clip::retire (Take* old)
{
    if (old != nullptr)
        retired.push_back ({ old, visits.load() });
    sweep (false);
}

void Clip::sweep (bool all)
{
    // If nobody was inside at the moment of the swap, nobody has the old one. Otherwise wait until that visit is over.
    const auto now = visits.load();
    retired.erase (std::remove_if (retired.begin(), retired.end(), [&] (const Old& o)
    {
        const bool gone = all || (o.visit & 1) == 0 || now != o.visit;
        if (gone)
            delete o.take;
        return gone;
    }), retired.end());
}
