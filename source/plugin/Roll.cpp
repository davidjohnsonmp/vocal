// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Roll.h"

using namespace conservative;
using namespace ink;

namespace
{
const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const juce::Colour outside { 0xffeeeeee }, blob { 0xffc4c4c4 };
constexpr double closest = 0.4;     // seconds across
constexpr float fewest = 6.0f, most = 60.0f;
}

juce::String pitchName (float midi, bool withCents)
{
    const int m = juce::roundToInt (midi), cents = juce::roundToInt (100.0f * (midi - (float) m));
    const auto name = juce::String (names[((m % 12) + 12) % 12]) + juce::String ((int) std::floor (m / 12.0) - 2);    // C3 is middle C, as in Logic
    return ! withCents ? name : name + (cents == 0 ? "" : (cents > 0 ? " +" : " ") + juce::String (cents));
}

juce::String clock (double seconds)
{
    const int s = (int) seconds;
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

Roll::Roll (Clip& c) : clip (c)
{
    setTitle ("Notes");
    addAndMakeVisible (sheet);
    addChildComponent (head);
    refresh();
}

void Roll::resized()
{
    sheet.setBounds (getLocalBounds());
}

juce::Rectangle<float> Roll::paper() const noexcept { return { (float) side, (float) top, (float) (getWidth() - side), (float) (getHeight() - top - strip) }; }
double Roll::length() const noexcept { return seen != nullptr ? seen->length / seen->rate : 0.0; }
float Roll::xAt (double s) const noexcept { return (float) (side + (s - viewFrom) / viewSpan * (getWidth() - side)); }
double Roll::secondsAt (float x) const noexcept { return viewFrom + (x - (float) side) / (float) (getWidth() - side) * viewSpan; }
float Roll::yAt (float m) const noexcept { return paper().getY() + (viewTop - m) / viewLanes * paper().getHeight(); }
float Roll::midiAt (float y) const noexcept { return viewTop - (y - paper().getY()) / paper().getHeight() * viewLanes; }

void Roll::redraw() { sheet.repaint(); }

void Roll::refresh()
{
    const auto now = clip.analysis();
    if (now != seen)
    {
        seen = now;
        marked.clear();
        loudest = -200.0f;
        if (seen != nullptr)
            for (int i = 0; i < seen->track.frames(); ++i)
                if (seen->track.voiced (i))
                    loudest = std::max (loudest, seen->track.level[(size_t) i]);
        fit();
    }
    if (marked.size() != clip.notes().size())
    {
        marked.assign (clip.notes().size(), false);
        if (onChoose)
            onChoose();
    }
    redraw();
}

// Another vocal may have come in since the window last looked.
bool Roll::isBehind() const noexcept { return seen != clip.analysis() || marked.size() != clip.notes().size(); }

void Roll::fit()
{
    float low = 200.0f, high = -200.0f;
    for (const auto& n : clip.notes())
    {
        low = std::min (low, n.pitch());
        high = std::max (high, n.pitch());
    }
    if (low > high)
        low = 53.0f, high = 65.0f;
    const float lanes = juce::jlimit (16.0f, most, high - low + 5.0f);
    viewLanes = lanes;
    viewTop = 0.5f * (low + high) + 0.5f * lanes;
    viewFrom = 0.0;
    viewSpan = std::max (closest, length());
    // A long vocal opens on its beginning, near enough to work on.
    if (viewSpan > 14.0)
    {
        viewSpan = 14.0;
        if (! clip.notes().empty() && seen != nullptr)
            viewFrom = std::max (0.0, clip.notes().front().start * seen->track.hop - 0.5);
    }
    look (viewFrom, viewSpan);
}

void Roll::look (double from, double span)
{
    const double all = std::max (closest, length());
    viewSpan = juce::jlimit (closest, all, span);
    viewFrom = juce::jlimit (0.0, all - viewSpan, from);
    redraw();
}

void Roll::lookAt (float highest, float lanes)
{
    viewLanes = juce::jlimit (fewest, most, lanes);
    viewTop = juce::jlimit (20.0f + viewLanes, 110.0f, highest);
    redraw();
}

void Roll::say (const juce::String& a, const juce::String& b)
{
    if (loud == a && quiet == b)
        return;
    loud = a;
    quiet = b;
    redraw();
}

void Roll::Head::paint (juce::Graphics& g)
{
    g.setColour (black);
    g.fillRect (getLocalBounds().toFloat().withSizeKeepingCentre (1.5f, (float) getHeight()));
    g.fillRect (0.0f, 0.0f, (float) getWidth(), (float) getWidth());
}

void Roll::follow (double seconds, bool playing)
{
    if (seen == nullptr || seconds < 0.0)
    {
        head.setVisible (false);
        return;
    }
    if (playing && doing == Doing::nothing && (seconds < viewFrom || seconds > viewFrom + 0.97 * viewSpan))
        look (seconds - 0.03 * viewSpan, viewSpan);
    const float x = xAt (seconds);
    head.setVisible (x >= (float) side && x <= (float) getWidth());
    head.setBounds (juce::roundToInt (x) - 4, top - 9, 9, getHeight() - top - strip + 9);
}

// The choice ----------------------------------------------------------------

std::vector<int> Roll::chosen() const
{
    std::vector<int> v;
    if (! isBehind())
        for (size_t i = 0; i < marked.size(); ++i)
            if (marked[i])
                v.push_back ((int) i);
    return v;
}

std::vector<int> Roll::chosenOrAll() const
{
    auto v = chosen();
    if (v.empty())
        for (size_t i = 0; i < clip.notes().size(); ++i)
            v.push_back ((int) i);
    return v;
}

void Roll::choose (std::vector<int> which)
{
    std::vector<bool> next (clip.notes().size(), false);
    for (const int i : which)
        if (i >= 0 && i < (int) next.size())
            next[(size_t) i] = true;
    if (next == marked)
        return;
    marked = std::move (next);
    redraw();
    if (onChoose)
        onChoose();
}

void Roll::chooseAll()
{
    std::vector<int> all (clip.notes().size());
    for (size_t i = 0; i < all.size(); ++i)
        all[i] = (int) i;
    choose (std::move (all));
}

bool Roll::walk (int by)
{
    const auto now = chosen();
    const int count = (int) clip.notes().size();
    if (count == 0 || seen == nullptr)
        return false;
    int next = now.empty() ? (by > 0 ? 0 : count - 1) : (by > 0 ? now.back() + 1 : now.front() - 1);
    if (now.empty())        // start with what is in view
        for (int i = 0; i < count; ++i)
            if (clip.notes()[(size_t) i].end * seen->track.hop > viewFrom)
            {
                next = i;
                break;
            }
    next = juce::jlimit (0, count - 1, next);
    choose ({ next });
    const auto& n = clip.notes()[(size_t) next];
    const double a = n.start * seen->track.hop, b = n.end * seen->track.hop;
    if (a < viewFrom || b > viewFrom + viewSpan)
        look (0.5 * (a + b) - 0.5 * viewSpan, viewSpan);
    if (n.pitch() > viewTop - 1.0f || n.pitch() < viewTop - viewLanes + 1.0f)
        lookAt (n.pitch() + 0.5f * viewLanes, viewLanes);
    return true;
}

bool Roll::nudge (int steps, bool fine)
{
    const auto which = chosen();
    if (which.empty())
        return false;
    auto notes = clip.notes();
    for (const int i : which)
    {
        auto& n = notes[(size_t) i];
        float to = n.pitch() + 0.1f * (float) steps;
        if (! fine)
            // The next pitch of the key in that direction.
            for (float d = 0.5f; d < 12.0f; d += 0.5f)
                if (to = snap (n.pitch() + (float) steps * d, clip.key()); (to - n.pitch()) * (float) steps > 0.02f)
                    break;
        n.shift = juce::jlimit (-24.0f, 24.0f, to - n.centre);
    }
    clip.remember();
    clip.setNotes (std::move (notes));
    return true;
}

void Roll::setSplitting (bool b)
{
    splitting = b;
    splitNote = -1;
    setMouseCursor (b ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
    redraw();
}

int Roll::noteAt (juce::Point<float> p) const
{
    if (seen == nullptr || ! paper().contains (p))
        return -1;
    const double s = secondsAt (p.x) / seen->track.hop;
    const float reach = std::max (0.5f, 7.0f * viewLanes / paper().getHeight()), m = midiAt (p.y);
    int best = -1;
    float distance = reach;
    for (size_t i = 0; i < clip.notes().size(); ++i)
    {
        const auto& n = clip.notes()[i];
        if (s >= n.start && s < n.end && std::abs (m - n.pitch()) < distance)
        {
            distance = std::abs (m - n.pitch());
            best = (int) i;
        }
    }
    return best;
}

// The mouse -----------------------------------------------------------------

void Roll::mouseMove (const juce::MouseEvent& e)
{
    if (isBehind())
        refresh();
    const int note = noteAt (e.position);
    if (! splitting)
    {
        const auto w = window();
        const bool strip0 = e.position.y > (float) (getHeight() - strip) && seen != nullptr;
        const bool edge = strip0 && (std::abs (e.position.x - w.getX()) < 5.0f || std::abs (e.position.x - w.getRight()) < 5.0f);
        setMouseCursor (note >= 0 ? juce::MouseCursor::UpDownResizeCursor : (edge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor));
        return;
    }
    const bool can = note >= 0 && canSplit (clip.notes()[(size_t) note], juce::roundToInt (secondsAt (e.position.x) / seen->track.hop));
    const int was = splitNote;
    splitNote = can ? note : -1;
    splitAt = secondsAt (e.position.x);
    if (was >= 0 || splitNote >= 0)
        redraw();
}

void Roll::mouseExit (const juce::MouseEvent&)
{
    if (splitNote >= 0)
    {
        splitNote = -1;
        redraw();
    }
}

void Roll::mouseDown (const juce::MouseEvent& e)
{
    if (isBehind())
        refresh();
    doing = Doing::nothing;
    moved = false;
    single = false;
    if (seen == nullptr)
        return;
    const auto p = e.position;
    if (p.y > (float) (getHeight() - strip) && p.x >= (float) side)
    {
        const auto w = window();
        doing = std::abs (p.x - w.getX()) < 5.0f ? Doing::stretchingLeft : (std::abs (p.x - w.getRight()) < 5.0f ? Doing::stretchingRight : Doing::scrolling);
        if (doing == Doing::scrolling && ! w.contains (p))
            look ((p.x - (float) side) / (float) (getWidth() - side) * length() - 0.5 * viewSpan, viewSpan);
        grabbedFrom = viewFrom;
        grabbedSpan = viewSpan;
        return;
    }
    if (p.y < (float) top)
    {
        doing = Doing::placing;
        mouseDrag (e);
        return;
    }
    held = noteAt (p);
    const int frame = juce::roundToInt (secondsAt (p.x) / seen->track.hop);
    if (e.mods.isPopupMenu())
    {
        if (held >= 0 && ! marked[(size_t) held])
            choose ({ held });
        if (onMenu)
            onMenu (e.getPosition(), held, frame);
        return;
    }
    if (splitting)
    {
        if (held >= 0 && onSplit)
            onSplit (held, frame);
        splitNote = -1;
        return;
    }
    const bool more = e.mods.isShiftDown() || e.mods.isCommandDown();
    if (held >= 0)
    {
        auto now = chosen();
        if (more)
        {
            const auto at = std::find (now.begin(), now.end(), held);
            if (at != now.end())
                now.erase (at);
            else
                now.push_back (held);
            choose (now);
        }
        else if (! marked[(size_t) held])
            choose ({ held });
        else
            single = true;      // if it stays a click, it will be the only one
        doing = marked[(size_t) held] ? Doing::moving : Doing::nothing;
        before = clip.notes();
        return;
    }
    markedBefore = more ? marked : std::vector<bool> (marked.size(), false);
    if (! more)
        choose ({});
    doing = Doing::choosing;
    net = {};
}

void Roll::mouseDrag (const juce::MouseEvent& e)
{
    if (isBehind())
        doing = Doing::nothing;     // what was held is gone
    if (seen == nullptr)
        return;
    const double perPoint = length() / (double) (getWidth() - side);
    switch (doing)
    {
        case Doing::nothing: break;
        case Doing::scrolling: look (grabbedFrom + e.getDistanceFromDragStartX() * perPoint, viewSpan); break;
        case Doing::stretchingLeft:
        {
            const double end = grabbedFrom + grabbedSpan, from = juce::jlimit (0.0, end - closest, grabbedFrom + e.getDistanceFromDragStartX() * perPoint);
            look (from, end - from);
            break;
        }
        case Doing::stretchingRight: look (grabbedFrom, juce::jlimit (closest, std::max (closest, length() - grabbedFrom), grabbedSpan + e.getDistanceFromDragStartX() * perPoint)); break;
        case Doing::placing:
            clip.previewAt = (int) (juce::jlimit (0.0, length(), secondsAt (e.position.x)) * seen->rate);
            follow (clip.previewAt.load() / seen->rate, false);
            break;
        case Doing::moving:
        {
            if (! moved && std::abs (e.getDistanceFromDragStartY()) < 3)
                break;
            if (! moved)
                clip.remember();
            moved = true;
            // To the pitches of the key, or anywhere with Option held.
            const auto& grabbed = before[(size_t) held];
            const float raw = grabbed.pitch() - (float) e.getDistanceFromDragStartY() / paper().getHeight() * viewLanes;
            const float by = (e.mods.isAltDown() ? raw : snap (raw, clip.key())) - grabbed.pitch();
            auto notes = before;
            for (const int i : chosen())
                notes[(size_t) i].shift = juce::jlimit (-24.0f, 24.0f, notes[(size_t) i].shift + by);
            clip.setNotes (std::move (notes));
            break;
        }
        case Doing::choosing:
        {
            net = juce::Rectangle<float> (e.mouseDownPosition, e.position).getIntersection (paper());
            const double a = secondsAt (net.getX()) / seen->track.hop, b = secondsAt (net.getRight()) / seen->track.hop;
            const float high = midiAt (net.getY()) + 0.4f, low = midiAt (net.getBottom()) - 0.4f;
            std::vector<int> which;
            for (size_t i = 0; i < clip.notes().size(); ++i)
            {
                const auto& n = clip.notes()[i];
                if ((i < markedBefore.size() && markedBefore[i]) || (n.end > a && n.start < b && n.pitch() < high && n.pitch() > low))
                    which.push_back ((int) i);
            }
            choose (std::move (which));
            redraw();
            break;
        }
    }
}

void Roll::mouseUp (const juce::MouseEvent&)
{
    if (doing == Doing::moving && single && ! moved)
        choose ({ held });
    if (doing == Doing::choosing)
        redraw();
    net = {};
    doing = Doing::nothing;
}

void Roll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isBehind())
        refresh();
    if (seen == nullptr || splitting || e.mods.isPopupMenu())
        return;
    if (e.position.y > (float) (getHeight() - strip))
    {
        look (0.0, length());
        return;
    }
    if (const int note = noteAt (e.position); note >= 0 && onSnap)
        onSnap (marked[(size_t) note] ? chosen() : std::vector<int> { note });
}

void Roll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (seen == nullptr)
        return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        mouseMagnify (e, std::exp2 (1.5f * w.deltaY));
        return;
    }
    const bool across = e.mods.isShiftDown() && w.deltaX == 0.0f;
    const float x = across ? w.deltaY : w.deltaX, y = across ? 0.0f : w.deltaY;
    if (x != 0.0f)
        look (viewFrom - x * 1.2 * viewSpan, viewSpan);
    if (y != 0.0f)
        lookAt (viewTop + y * 0.8f * viewLanes, viewLanes);
}

void Roll::mouseMagnify (const juce::MouseEvent& e, float by)
{
    if (seen == nullptr || by <= 0.0f)
        return;
    if (e.mods.isAltDown())     // taller instead of wider
    {
        const float m = midiAt (e.position.y), lanes = juce::jlimit (fewest, most, viewLanes / by);
        lookAt (m + (viewTop - m) * lanes / viewLanes, lanes);
        return;
    }
    const double s = secondsAt (e.position.x), span = juce::jlimit (closest, std::max (closest, length()), viewSpan / by);
    look (s - (s - viewFrom) * span / viewSpan, span);
}

// The drawing ---------------------------------------------------------------

void Roll::draw (juce::Graphics& g)
{
    g.fillAll (box);
    const auto p = paper();
    if (seen == nullptr)
    {
        const auto middle = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 60.0f).translated (0.0f, -(float) top);
        g.setColour (black);
        write (g, loud, middle.withHeight (30.0f), font (22.0f, true), juce::Justification::centred);
        g.setColour (grey);
        write (g, quiet, middle.withTop (middle.getY() + 32.0f), font (16.5f), juce::Justification::centred);
        return;
    }
    const Key key = clip.key();
    const int mask = scales()[(size_t) key.scale].mask;
    const float lane = p.getHeight() / viewLanes;
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (p.withLeft (0.0f).getSmallestIntegerContainer());
        for (int m = (int) std::floor (viewTop - viewLanes); m <= (int) std::ceil (viewTop); ++m)
        {
            const auto row = juce::Rectangle<float> (p.getX(), yAt ((float) m + 0.5f), p.getWidth(), lane);
            const int step = (((m - key.root) % 12) + 12) % 12;
            const bool in = ((mask >> step) & 1) != 0;
            g.setColour (in ? white : outside);
            g.fillRect (row);
            if ((in || lane > 26.0f) && (lane > 11.0f || step == 0) && row.getCentreY() > p.getY() + 5.0f && row.getCentreY() < p.getBottom() - 5.0f)
            {
                g.setColour (step == 0 ? black : grey);
                write (g, pitchName ((float) m, false), row.withX (0.0f).withWidth ((float) side - 8.0f), font (std::min (14.0f, lane * 0.95f), step == 0), juce::Justification::centredRight);
            }
        }
        g.setColour (box);
        for (int m = (int) std::floor (viewTop - viewLanes); m <= (int) std::ceil (viewTop); ++m)
            g.fillRect (p.getX(), yAt ((float) m + 0.5f), p.getWidth(), 1.0f);
    }

    // Time
    double step = 0.1;
    for (const double s : { 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0 })
    {
        step = s;
        if (s / viewSpan * p.getWidth() > 62.0)
            break;
    }
    for (int i = (int) std::ceil (viewFrom / step); i * step <= viewFrom + viewSpan; ++i)
    {
        const double s = i * step;
        const float x = xAt (s);
        g.setColour (hover);
        g.fillRect (x, p.getY(), 1.0f, p.getHeight());
        g.setColour (grey);
        if (x + 40.0f < (float) getWidth())
            write (g, step < 1.0 ? clock (s + 1e-6) + "." + juce::String (juce::roundToInt (s * 10.0) % 10) : clock (s + 1e-6), { x + 4.0f, 2.0f, 60.0f, (float) top - 4.0f }, font (13.0f), juce::Justification::centredLeft);
        g.setColour (rule);
        g.fillRect (x, 6.0f, 1.0f, (float) top - 6.0f);
    }

    if (seen != clip.analysis())
        return;     // the next look is due any moment
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (p.getSmallestIntegerContainer());
        drawNotes (g);
    }
    drawStrip (g);
}

// As thick as it is loud.
juce::Path Roll::shapeOf (const Note& n) const
{
    const auto& level = seen->track.level;
    const float lane = paper().getHeight() / viewLanes, y = yAt (n.pitch());
    const float a = xAt (n.start * seen->track.hop), b = xAt (n.end * seen->track.hop), step = std::max (1.0f, (b - a) / 400.0f);
    const auto thick = [&] (float x)
    {
        const double f = secondsAt (x) / seen->track.hop;
        const int i = juce::jlimit (0, (int) level.size() - 1, (int) f), j = juce::jlimit (0, (int) level.size() - 1, i + 1);
        const float t = (float) (f - std::floor (f)), dB = level[(size_t) i] + t * (level[(size_t) j] - level[(size_t) i]) + n.gain - loudest;
        const float size = juce::jlimit (0.0f, 1.25f, std::pow (10.0f, dB / 32.0f));
        const float end = std::min (1.0f, std::min (x - a, b - x) / 5.0f);      // rounded off
        return std::max (1.5f, lane * (0.14f + 0.46f * size)) * std::sqrt (std::max (0.0f, 1.0f - (1.0f - end) * (1.0f - end)));
    };
    juce::Path p;
    p.startNewSubPath (a, y);
    for (float x = a; x < b; x += step)
        p.lineTo (x, y - thick (x));
    p.lineTo (b, y);
    for (float x = b; x > a; x -= step)
        p.lineTo (x, y + thick (x));
    p.closeSubPath();
    return p;
}

// The line of the voice, as it is heard or as it was sung.
juce::Path Roll::lineOf (int from, int to, bool asSung) const
{
    const auto& track = seen->track;
    const auto& shift = clip.curves().shift;
    const double perFrame = track.hop / viewSpan * (getWidth() - side);
    const int skip = std::max (1, (int) (0.8 / perFrame));
    juce::Path p;
    bool pen = false;
    from = std::max (0, from);
    to = std::min (std::min (to, track.frames()), (int) shift.size());
    for (int i = from; i < to; i += skip)
    {
        if (! track.voiced (i))
        {
            pen = false;
            continue;
        }
        const float x = xAt (i * track.hop), y = yAt (track.midi[(size_t) i] + (asSung ? 0.0f : shift[(size_t) i]));
        if (pen)
            p.lineTo (x, y);
        else
            p.startNewSubPath (x, y);
        pen = true;
    }
    return p;
}

void Roll::drawNotes (juce::Graphics& g)
{
    const auto& notes = clip.notes();
    const double hop = seen->track.hop;
    const int first = (int) (viewFrom / hop) - 2, last = (int) ((viewFrom + viewSpan) / hop) + 3;
    const auto stroke = juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    std::vector<std::pair<size_t, juce::Path>> dark;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        if (n.end < first || n.start > last)
            continue;
        auto shape = shapeOf (n);
        const bool on = i < marked.size() && marked[i];
        g.setColour (on ? black : blob);
        g.fillPath (shape);
        if (on)
            dark.emplace_back (i, std::move (shape));
    }
    // What has been moved shows where it came from.
    g.setColour (faint);
    for (const auto& n : notes)
        if (n.end >= first && n.start <= last && (std::abs (n.shift) > 0.02f || n.drift != 1.0f || n.modulation != 1.0f))
            g.strokePath (lineOf (n.start, n.end, true), juce::PathStrokeType (1.0f));
    g.setColour (black);
    g.strokePath (lineOf (first, last, false), stroke);
    for (const auto& [i, shape] : dark)
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        g.setColour (white);
        g.strokePath (lineOf (notes[i].start - 2, notes[i].end + 2, false), stroke);
    }
    if (splitting && splitNote >= 0 && splitNote < (int) notes.size())
    {
        const float x = xAt (splitAt), y = yAt (notes[(size_t) splitNote].pitch()), lane = paper().getHeight() / viewLanes;
        g.setColour (white);
        g.fillRect (x - 2.0f, y - lane * 0.8f, 4.0f, lane * 1.6f);
        g.setColour (black);
        g.fillRect (x - 0.75f, y - lane * 0.8f, 1.5f, lane * 1.6f);
    }
    if (! net.isEmpty())
    {
        g.setColour (black);
        g.drawRect (net, 1.0f);
    }
}

juce::Rectangle<float> Roll::window() const noexcept
{
    const double all = std::max (closest, length());
    const float w = (float) (getWidth() - side);
    return { (float) (side + viewFrom / all * w), (float) (getHeight() - strip + 6), std::max (12.0f, (float) (viewSpan / all * w)), (float) (strip - 6) };
}

// The whole vocal in small. The box is what you see above.
void Roll::drawStrip (juce::Graphics& g)
{
    const double all = std::max (closest, length()), hop = seen->track.hop;
    const float w = (float) (getWidth() - side), y = (float) (getHeight() - strip) + 6.0f + 0.5f * (float) (strip - 6);
    float low = 200.0f, high = -200.0f;
    for (const auto& n : clip.notes())
    {
        low = std::min (low, n.pitch());
        high = std::max (high, n.pitch());
    }
    const float spread = std::max (6.0f, high - low), centre = 0.5f * (low + high);
    g.setColour (faint);
    for (const auto& n : clip.notes())
        g.fillRect ((float) (side + n.start * hop / all * w), y - (n.pitch() - centre) / spread * 9.0f - 0.75f, std::max (1.0f, (float) ((n.end - n.start) * hop / all * w)), 1.5f);
    g.setColour (black);
    g.drawRect (window().withTrimmedRight (window().getRight() > (float) getWidth() ? 1.0f : 0.0f), 1.0f);
}
