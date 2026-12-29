// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The notes. Each is as thick as it is loud, sits at the pitch the ear gives it, and has the sung line running
// through it. Drag a note up or down to move it.
#pragma once

#include "Clip.h"
#include "Look.h"

juce::String pitchName (float midi, bool withCents);     // A3, or A3 -12
juce::String clock (double seconds);

class Roll final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Roll (Clip&);

    void refresh();                                 // after the clip has changed
    void follow (double seconds, bool playing);     // the playhead; less than 0 when it isn't here
    void say (const juce::String& loud, const juce::String& quiet);     // in the middle, while there are no notes

    // Which notes the controls are for: the chosen ones, or all of them if none is.
    std::vector<int> chosen() const;
    std::vector<int> chosenOrAll() const;
    void choose (std::vector<int>);
    void chooseAll();

    void setSplitting (bool);
    bool isSplitting() const noexcept { return splitting; }
    void fit();                                     // everything in view
    bool nudge (int steps, bool fine);              // the chosen notes, along the key or by 10 cents
    bool walk (int by);                             // to the note before or after

    std::function<void()> onChoose;                 // the choice has changed
    std::function<void (std::vector<int>)> onSnap;  // a double-click: put these right
    std::function<void (int note, int frame)> onSplit;
    std::function<void (juce::Point<int>, int note, int frame)> onMenu;

    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float) override;

    // Where things are, for the window and for tests.
    float xAt (double seconds) const noexcept;
    float yAt (float midi) const noexcept;
    double secondsAt (float x) const noexcept;
    float midiAt (float y) const noexcept;
    int noteAt (juce::Point<float>) const;

    static constexpr int side = 44, top = 22, strip = 22;

private:
    // Everything but the playhead, kept as a picture until something changes.
    struct Sheet final : public juce::Component
    {
        explicit Sheet (Roll& r) : roll (r) { setInterceptsMouseClicks (false, false); setBufferedToImage (true); setOpaque (true); }
        void paint (juce::Graphics& g) override { roll.draw (g); }
        Roll& roll;
    };
    struct Head final : public juce::Component
    {
        Head() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics&) override;
    };

    void draw (juce::Graphics&);
    void drawNotes (juce::Graphics&);
    void drawStrip (juce::Graphics&);
    juce::Path shapeOf (const conservative::Note&) const;
    juce::Path lineOf (int from, int to, bool asSung) const;
    juce::Rectangle<float> paper() const noexcept;
    juce::Rectangle<float> window() const noexcept;     // the part in view, in the strip
    double length() const noexcept;
    void look (double from, double span);
    void lookAt (float highest, float lanes);
    void redraw();

    Clip& clip;
    Sheet sheet { *this };
    Head head;
    juce::String loud, quiet;

    std::shared_ptr<const Analysis> seen;
    float loudest = -20.0f;
    std::vector<bool> marked;
    bool isBehind() const noexcept;
    double viewFrom = 0.0, viewSpan = 10.0;             // seconds
    float viewTop = 72.0f, viewLanes = 18.0f;           // semitones

    enum class Doing { nothing, moving, choosing, scrolling, stretchingLeft, stretchingRight, placing } doing = Doing::nothing;
    conservative::Notes before;
    int held = -1;
    bool moved = false, splitting = false, single = false;
    juce::Rectangle<float> net;
    std::vector<bool> markedBefore;
    double grabbedFrom = 0.0, grabbedSpan = 0.0, splitAt = -1.0;
    int splitNote = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Roll)
};
