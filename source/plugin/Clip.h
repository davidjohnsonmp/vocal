// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The vocal: recorded from the host, analysed, edited and rendered. All the work happens on one quiet thread
// in the background, and only when something has changed. The audio thread just copies finished samples: it
// never waits, never allocates, and adds no delay.
#pragma once

#include "Notes.h"
#include "Voice.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

struct Sound
{
    double rate = 0.0;
    int length = 0;
    std::vector<std::vector<float>> sides;      // one or two, with silence after length up to a whole chunk
};

struct Analysis
{
    double rate = 0.0;
    int length = 0;
    conservative::Track track;
    std::vector<conservative::Phrase> phrases;
};

// What the audio thread plays. Finished once it is handed over, and never changed after that.
struct Take
{
    static constexpr int chunkBits = 15, chunkSize = 1 << chunkBits, chunkMask = chunkSize - 1;
    using Chunk = std::shared_ptr<const float>;     // where nothing is edited, it points into the recording itself
    using Sides = std::array<std::vector<Chunk>, 2>;

    uint32_t serial = 0;
    double rate = 0.0;
    int length = 0;
    int64_t start = 0;                              // on the host's timeline, in samples
    Sides now, sung;                                // with the edits, and the recording as it was
    struct Past { uint32_t serial; Sides sides; };
    std::vector<Past> past;                         // the takes that may have been heard last, to fade from

    const Sides* find (uint32_t which, bool plain) const noexcept
    {
        if (plain)
            return &sung;
        if (which == serial)
            return &now;
        for (const auto& p : past)
            if (p.serial == which)
                return &p.sides;
        return nullptr;
    }

    static float read (const std::vector<Chunk>& chunks, int i) noexcept { return chunks[(size_t) (i >> chunkBits)].get()[i & chunkMask]; }
};

class Clip final : private juce::Thread, private juce::AsyncUpdater, private juce::Timer
{
public:
    enum class Status { empty, armed, recording, loading, analysing, ready, missing };

    Clip();
    ~Clip() override;

    void prepare (double hostRate);
    void tend();        // does now what the message loop would do soon. For tests, which have none

    // Audio thread. Everything read from the take has to happen between enter and leave.
    const Take* enter() noexcept;
    void leave() noexcept;
    void hear (uint32_t which) noexcept { heard.store (which); }     // says which take is being played
    void record (const float* const* sides, int sideCount, int n, bool playing, int64_t position, bool offline) noexcept;

    // Message thread from here on.
    bool arm();                                     // false when the host has not started the plug-in yet
    void disarm();
    bool isRecording() const noexcept { const auto s = tape.load(); return s == Tape::armed || s == Tape::running; }
    double recordedSeconds() const noexcept;
    void import (const juce::File&, int64_t start);
    void load (Sound, int64_t start);
    static bool canRead (const juce::File&);

    Status status() const noexcept { return state.load(); }
    float progress() const noexcept { return part.load(); }
    bool isRendering() const noexcept { return rendering.load(); }
    juce::String problem() const;                   // what went wrong last, or nothing
    int revision() const noexcept { return changes; }   // goes up whenever there is something new to draw

    std::shared_ptr<const Analysis> analysis() const noexcept { return known; }
    const conservative::Notes& notes() const noexcept { return melody; }
    const conservative::Curves& curves() const noexcept { return *lines; }
    conservative::Key key() const noexcept { return scale; }
    conservative::Key guessed() const noexcept { return guess; }
    void setKey (conservative::Key);                // stays when another vocal comes in

    void setNotes (conservative::Notes);            // as often as you like; only the newest is rendered
    void remember();                                // call before a change that undo should take back
    bool canUndo() const noexcept { return ! past.empty(); }
    bool canRedo() const noexcept { return ! future.empty(); }
    void undo();
    void redo();

    // Any thread.
    std::unique_ptr<juce::XmlElement> save() const;
    void restore (const juce::XmlElement&, double oldFormant);   // oldFormant: the knob that version 1 had for the whole clip

    // Playing the clip while the host stands still.
    std::atomic<bool> previewing { false };
    std::atomic<int> previewAt { 0 };

    static juce::File folderFor (const juce::String& id);

private:
    // What an older or newer project knows about its notes. Applied once the pitch is known again.
    struct Saved
    {
        conservative::Notes notes;
        std::vector<float> drawn;                   // version 1's pencil: MIDI for each frame, or NaN
        float formant = 0.0f;
        bool old = false;
    };
    struct Job
    {
        juce::File file;
        std::optional<Sound> sound;
        juce::String id;
        double start = 0.0;                         // seconds
        std::optional<Saved> saved;
        bool isStored = false;
        uint32_t ticket = 0;
    };
    struct Done
    {
        std::shared_ptr<const Analysis> analysis;
        juce::String id;
        double start = 0.0;
        std::optional<Saved> saved;
    };
    struct Order
    {
        std::shared_ptr<const Analysis> of;
        std::shared_ptr<const conservative::Curves> curves;
    };

    void run() override;
    void handleAsyncUpdate() override;
    void timerCallback() override;
    void settle();
    void submit (Job);
    void adopt (Done);
    void changed();
    conservative::Notes revive (const Analysis&, const Saved&) const;
    void fail (const juce::String&);

    void work (Job);
    void render();
    void publish (int from, int to);
    void retire (Take*);
    void sweep (bool all);

    // Between the audio thread and the rest
    std::atomic<Take*> current { nullptr };
    std::atomic<uint64_t> visits { 0 };             // odd while the audio thread is inside
    std::atomic<uint32_t> heard { 0 };
    struct Old { Take* take; uint64_t visit; };
    std::vector<Old> retired;

    enum class Tape { idle, armed, running, full };
    static constexpr int reelSeconds = 5, mostReels = 1200 / reelSeconds, reelsAhead = 4;
    struct Reel { std::array<std::vector<float>, 2> sides; };
    std::atomic<Tape> tape { Tape::idle };
    std::array<std::atomic<Reel*>, (size_t) mostReels> reels {};
    std::atomic<int> tapeLength { 0 };
    int reelLength = 0, tapeSides = 1;
    double tapeRate = 0.0;
    int64_t tapeStart = 0, tapeNext = 0;
    void addReels (int upTo);
    void dropReels();
    void waitForAudio() const noexcept;
    void takeTape();

    // Between the message thread and the background
    mutable std::mutex door;
    std::optional<Job> job;
    std::optional<Done> done;
    std::optional<Order> order;
    bool wipe = false;                              // stop playing what was there
    std::atomic<uint32_t> ticket { 0 };             // goes up with every request, which makes the ones before it stale
    std::unique_ptr<juce::XmlElement> waiting;      // a project that came before the sample rate did
    std::unique_ptr<juce::XmlElement> kept;         // a project whose vocal isn't back yet. Until then it is saved as it came
    double waitingFormant = 0.0;
    juce::String trouble;
    struct Stored { conservative::Notes notes; std::optional<conservative::Key> key; bool chosen = false; juce::String id; double start = 0.0; } stored;

    std::atomic<Status> state { Status::empty };
    std::atomic<float> part { 0.0f };
    std::atomic<bool> rendering { false };
    std::atomic<double> hostRate { 0.0 };

    // Message thread only
    std::shared_ptr<const Analysis> known;
    conservative::Notes melody;
    std::shared_ptr<const conservative::Curves> lines = std::make_shared<conservative::Curves>();
    conservative::Key scale, guess;
    std::vector<conservative::Notes> past, future;
    int changes = 0;

    // Background thread only
    std::shared_ptr<const Sound> source;
    std::shared_ptr<const Analysis> studied;
    std::shared_ptr<const conservative::Curves> applied;
    std::vector<std::array<std::vector<float>, 2>> sung;    // each phrase that is edited, at its new pitch
    int64_t takeStart = 0;
    uint32_t serial = 0, doing = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Clip)
};
