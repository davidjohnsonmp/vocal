// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginEditor.h"

using namespace conservative;
using namespace ink;

namespace
{
constexpr int left = 28, right = Panel::width - 28, rollTop = 72, tools = 44, boxTop = 456, boxHeight = 120;
const char* const roots[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

Panel::Panel (Processor& p)
    : processor (p), clip (p.vocal()), roll (p.vocal()),
      bypassAttachment (p.bypassSwitch(), [this] (float v) { bypass.setToggleState (v > 0.5f, juce::dontSendNotification); }), tips (this, 700)
{
    setLookAndFeel (&look);
    tips.setLookAndFeel (&look);
    setWantsKeyboardFocus (true);
    for (juce::Component* c : { (juce::Component*) &roll, (juce::Component*) &centre, (juce::Component*) &steady, (juce::Component*) &pitch, (juce::Component*) &modulation,
                                (juce::Component*) &drift, (juce::Component*) &formant, (juce::Component*) &level })
        addAndMakeVisible (*c);
    for (juce::Button* b : { (juce::Button*) &import, (juce::Button*) &transfer, (juce::Button*) &bypass, (juce::Button*) &play, (juce::Button*) &split, (juce::Button*) &merge,
                             (juce::Button*) &reset, (juce::Button*) &undo, (juce::Button*) &redo, (juce::Button*) &root, (juce::Button*) &scale, (juce::Button*) &correct })
    {
        b->setWantsKeyboardFocus (true);
        b->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    for (juce::Button* b : { (juce::Button*) &transfer, (juce::Button*) &bypass, (juce::Button*) &play, (juce::Button*) &split })
        b->setToggleable (true);
    for (juce::Button* b : { (juce::Button*) &root, (juce::Button*) &scale })
        b->getProperties().set ("list", true);

    import.setTooltip ("Loads an audio file, to start where the playhead is. You can also drop one here.");
    transfer.setTooltip ("Records the vocal from the track. Press it, play the vocal once, and stop.");
    bypass.setTooltip ("Plays the track as it was. In a preview, the vocal without your changes.");
    play.setTooltip ("Plays the vocal from the mark, without starting Logic. Click above the notes to set the mark.");
    split.setTooltip ("Cuts a note in two where you click it.");
    merge.setTooltip ("Makes the chosen notes that touch into one.");
    reset.setTooltip ("Puts the chosen notes back as they were sung.");
    root.setTooltip ("The key. It is found by itself when a vocal comes in.");
    scale.setTooltip ("Which pitches notes are put on. Chromatic allows all twelve.");
    correct.setTooltip ("Puts the chosen notes on the key, by the amounts below. All notes, if you haven't chosen any.");
    centre.setTooltip ("How far notes go to the right pitch.");
    steady.setTooltip ("How much slow wandering is taken out. Vibrato stays.");
    pitch.setTooltip ("Moves the notes, in semitones.");
    modulation.setTooltip ("How wide the vibrato is.");
    drift.setTooltip ("How much a held note wanders. Zero holds it still.");
    formant.setTooltip ("Makes the voice smaller or larger. The pitch stays.");
    level.setTooltip ("How loud the notes are.");

    bypass.onClick = [this] { bypassAttachment.setValueAsCompleteGesture (bypass.getToggleState() ? 0.0f : 1.0f); };
    transfer.onClick = [this]
    {
        if (clip.isRecording())
            clip.disarm();
        else
            clip.arm();
        refresh();
    };
    import.onClick = [this] { openFile(); };
    play.onClick = [this]
    {
        if (clip.previewing)
            clip.previewing = false;
        else if (clip.status() == Clip::Status::ready)
        {
            if (clip.analysis() != nullptr && clip.previewAt >= clip.analysis()->length)
                clip.previewAt = 0;
            clip.previewing = true;
        }
        timerCallback();
    };
    split.onClick = [this]
    {
        split.setToggleState (! split.getToggleState(), juce::dontSendNotification);
        roll.setSplitting (split.getToggleState());
    };
    merge.onClick = [this] { mergeChosen(); };
    reset.onClick = [this] { resetChosen(); };
    undo.onClick = [this]
    {
        clip.undo();
        refresh();
    };
    redo.onClick = [this]
    {
        clip.redo();
        refresh();
    };
    correct.onClick = [this] { apply (roll.chosenOrAll(), true); };
    root.onClick = [this] { chooseRoot(); };
    scale.onClick = [this] { chooseScale(); };

    // Correct Pitch works while you drag. It always starts from what was sung, so it can't pile up.
    for (Amount* a : { &centre, &steady })
    {
        a->onStart = [this, a]
        {
            before.clear();
            dragFrom = a->value();
            clip.remember();
        };
        a->onMove = [this, a] (double by)
        {
            a->show (dragFrom + by);
            apply (roll.chosenOrAll(), false);
        };
        a->onSet = [this, a] (double v)
        {
            a->show (v);
            apply (roll.chosenOrAll(), true);
        };
    }
    connect (pitch, &Note::shift, 1.0f, -24.0f, 24.0f);
    connect (modulation, &Note::modulation, 0.01f, 0.0f, 2.0f);
    connect (drift, &Note::drift, 0.01f, 0.0f, 2.0f);
    connect (formant, &Note::formant, 1.0f, -12.0f, 12.0f);
    connect (level, &Note::gain, 1.0f, -24.0f, 12.0f);

    roll.onChoose = [this]
    {
        showChoice();
        showStatus();
    };
    roll.onSnap = [this] (std::vector<int> which)
    {
        auto n = clip.notes();
        for (const int i : which)
            n[(size_t) i].shift = snap (n[(size_t) i].centre, clip.key()) - n[(size_t) i].centre;
        clip.remember();
        clip.setNotes (std::move (n));
        refresh();
    };
    roll.onSplit = [this] (int note, int frame) { splitAt (note, frame); };
    roll.onMenu = [this] (juce::Point<int> at, int note, int frame) { openMenu (at, note, frame); };

    setSize (width, height);
    bypassAttachment.sendInitialUpdate();
    refresh();
    startTimerHz (10);
}

Panel::~Panel()
{
    tips.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

// What the controls do ------------------------------------------------------

void Panel::connect (Amount& a, Field field, float perUnit, float low, float high)
{
    a.onStart = [this]
    {
        before = clip.notes();
        beforeOf = clip.analysis();
        clip.remember();
    };
    a.onMove = [this, field, perUnit, low, high] (double by)
    {
        if (beforeOf != clip.analysis() || before.size() != clip.notes().size())
            return;     // another vocal came in
        auto n = before;
        for (const int i : roll.chosenOrAll())
            n[(size_t) i].*field = juce::jlimit (low, high, n[(size_t) i].*field + (float) by * perUnit);
        clip.setNotes (std::move (n));
        refresh();
    };
    a.onSet = [this, field, perUnit, low, high] (double v)
    {
        change ([=] (Notes& n, const std::vector<int>& which)
        {
            for (const int i : which)
                n[(size_t) i].*field = juce::jlimit (low, high, (float) v * perUnit);
        });
    };
}

void Panel::change (const std::function<void (Notes&, const std::vector<int>&)>& edit)
{
    auto n = clip.notes();
    edit (n, roll.chosenOrAll());
    clip.remember();
    clip.setNotes (std::move (n));
    refresh();
}

void Panel::apply (std::vector<int> which, bool rememberIt)
{
    auto n = clip.notes();
    correctPitch (n, which, (float) centre.value() * 0.01f, (float) steady.value() * 0.01f, clip.key());
    if (rememberIt)
        clip.remember();
    clip.setNotes (std::move (n));
    refresh();
}

void Panel::splitAt (int note, int frame)
{
    auto n = clip.notes();
    if (clip.analysis() == nullptr || ! splitNote (n, clip.analysis()->track, note, frame))
        return;
    clip.remember();
    clip.setNotes (std::move (n));
    refresh();
    roll.choose ({ note + 1 });
}

void Panel::mergeChosen()
{
    const auto which = roll.chosen();
    auto n = clip.notes();
    int first = -1;
    if (clip.analysis() == nullptr)
        return;
    for (size_t k = which.size(); k-- > 1;)
        if (which[k] == which[k - 1] + 1 && mergeNote (n, clip.analysis()->track, which[k - 1]))
            first = which[k - 1];
    if (first < 0)
        return;
    clip.remember();
    clip.setNotes (std::move (n));
    refresh();
    roll.choose ({ first });
}

void Panel::resetChosen()
{
    change ([] (Notes& n, const std::vector<int>& which)
    {
        for (const int i : which)
        {
            auto& note = n[(size_t) i];
            Note plain;
            plain.start = note.start;
            plain.end = note.end;
            plain.centre = note.centre;
            note = plain;
        }
    });
}

juce::PopupMenu::Options Panel::under (juce::Component& c)
{
    return juce::PopupMenu::Options().withParentComponent (this).withTargetComponent (c).withMinimumWidth (c.getWidth());
}

void Panel::chooseRoot()
{
    juce::PopupMenu m;
    for (int i = 0; i < 12; ++i)
        m.addItem (i + 1, roots[i], true, clip.key().root == i);
    m.showMenuAsync (under (root).withMaximumNumColumns (1), [safe = juce::Component::SafePointer<Panel> (this)] (int r)
    {
        if (r > 0 && safe != nullptr)
        {
            safe->clip.setKey ({ r - 1, safe->clip.key().scale });
            safe->refresh();
        }
    });
}

void Panel::chooseScale()
{
    juce::PopupMenu m;
    if (clip.analysis() != nullptr)
    {
        const auto g = clip.guessed();
        m.addItem (100, "Use " + juce::String (roots[g.root]) + " " + juce::String (scales()[(size_t) g.scale].name).toLowerCase() + ", as it sounds");
        m.addSeparator();
    }
    for (int i = 0; i < (int) scales().size(); ++i)
        m.addItem (i + 1, scales()[(size_t) i].name, true, clip.key().scale == i);
    m.showMenuAsync (under (scale), [safe = juce::Component::SafePointer<Panel> (this)] (int r)
    {
        if (r <= 0 || safe == nullptr)
            return;
        safe->clip.setKey (r == 100 ? safe->clip.guessed() : Key { safe->clip.key().root, r - 1 });
        safe->refresh();
    });
}

void Panel::openMenu (juce::Point<int> at, int note, int frame)
{
    const auto which = roll.chosen();
    bool together = false;
    for (size_t k = 1; k < which.size(); ++k)
        together = together || (which[k] == which[k - 1] + 1 && canMerge (clip.notes(), which[k - 1]));
    juce::PopupMenu m;
    m.addItem (1, "Correct pitch", ! clip.notes().empty());
    m.addItem (2, "Split here", note >= 0 && canSplit (clip.notes()[(size_t) note], frame));
    m.addItem (3, "Merge", together);
    m.addItem (4, "Reset", ! clip.notes().empty());
    m.addSeparator();
    m.addItem (5, "Choose all", ! clip.notes().empty());
    m.showMenuAsync (juce::PopupMenu::Options().withParentComponent (this).withTargetScreenArea (roll.localAreaToGlobal (juce::Rectangle<int> (at.x, at.y, 1, 1))),
                     [safe = juce::Component::SafePointer<Panel> (this), of = clip.analysis(), note, frame] (int r)
    {
        if (safe == nullptr || safe->clip.analysis() != of)
            return;
        switch (r)
        {
            case 1: safe->apply (safe->roll.chosenOrAll(), true); break;
            case 2: safe->splitAt (note, frame); break;
            case 3: safe->mergeChosen(); break;
            case 4: safe->resetChosen(); break;
            case 5: safe->roll.chooseAll(); break;
            default: break;
        }
    });
}

// Files ---------------------------------------------------------------------

void Panel::openFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a vocal", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a;*.caf;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (const auto f = c.getResult(); f.existsAsFile())
            bring (f);
    });
}

void Panel::bring (const juce::File& f)
{
    clip.import (f, processor.hostPosition());
    refresh();
}

bool Panel::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1 && Clip::canRead (juce::File (files[0])); }
void Panel::fileDragEnter (const juce::StringArray&, int, int)
{
    over = true;
    repaint();
}
void Panel::fileDragExit (const juce::StringArray&)
{
    over = false;
    repaint();
}
void Panel::filesDropped (const juce::StringArray& files, int, int)
{
    over = false;
    repaint();
    bring (juce::File (files[0]));
}

// What the window shows -----------------------------------------------------

void Panel::timerCallback()
{
    const bool playing = processor.isHostPlaying() || clip.previewing;
    const int want = playing && isShowing() ? 40 : 10;
    if (want != pace)
        startTimerHz (pace = want);
    if (seen != clip.revision())
        refresh();
    else
        showStatus();
    const double at = processor.isHostPlaying() ? processor.playhead() : (clip.analysis() != nullptr ? clip.previewAt.load() / clip.analysis()->rate : -1.0);
    roll.follow (at, playing);
    play.setToggleState (clip.previewing, juce::dontSendNotification);
    play.setButtonText (clip.previewing ? "Stop" : "Play");
}

void Panel::refresh()
{
    seen = clip.revision();
    roll.refresh();
    showChoice();
    showStatus();
}

void Panel::showChoice()
{
    const auto which = roll.chosenOrAll();
    const auto chosen = roll.chosen();
    const auto& notes = clip.notes();
    const bool any = ! which.empty();
    const auto mean = [&] (Field f)
    {
        double sum = 0.0;
        for (const int i : which)
            sum += notes[(size_t) i].*f;
        return any ? sum / (double) which.size() : 0.0;
    };
    const auto whose = [&]() -> juce::String { return ! any ? "" : (chosen.empty() ? "all notes" : (chosen.size() == 1 ? "" : juce::String (chosen.size()) + " notes")); }();
    pitch.show (mean (&Note::shift), chosen.size() == 1 ? pitchName (notes[(size_t) chosen[0]].pitch(), true) : whose);
    modulation.show (any ? 100.0 * mean (&Note::modulation) : 100.0, whose);
    drift.show (any ? 100.0 * mean (&Note::drift) : 100.0, whose);
    formant.show (mean (&Note::formant), whose);
    level.show (mean (&Note::gain), whose);
    for (Amount* a : { &centre, &steady, &pitch, &modulation, &drift, &formant, &level })
        a->setEnabled (any);
    bool together = false;
    for (size_t k = 1; k < chosen.size(); ++k)
        together = together || (chosen[k] == chosen[k - 1] + 1 && canMerge (notes, chosen[k - 1]));
    merge.setEnabled (together);
    split.setEnabled (any);
    reset.setEnabled (any);
    correct.setEnabled (any);
    play.setEnabled (clip.analysis() != nullptr);
    undo.setEnabled (clip.canUndo());
    redo.setEnabled (clip.canRedo());
    root.setButtonText (roots[clip.key().root]);
    scale.setButtonText (scales()[(size_t) clip.key().scale].name);
}

void Panel::showStatus()
{
    const auto status = clip.status();
    const bool there = clip.analysis() != nullptr;
    juce::String loud, quiet;
    switch (status)
    {
        case Clip::Status::empty:
            loud = "Press Transfer and play your vocal";
            quiet = "or drop an audio file here";
            break;
        case Clip::Status::armed:
            loud = "Now press play in Logic";
            quiet = "and stop when the vocal ends";
            break;
        case Clip::Status::recording:
            loud = "Recording " + clock (clip.recordedSeconds());
            quiet = "Stop Logic when the vocal ends";
            break;
        case Clip::Status::loading: loud = "Loading the vocal"; break;
        case Clip::Status::analysing: loud = "Finding the notes " + juce::String (juce::roundToInt (100.0f * clip.progress())) + "%"; break;
        case Clip::Status::missing:
            loud = "This vocal isn't on this computer";
            quiet = "Press Transfer and play it again";
            break;
        case Clip::Status::ready: break;
    }
    const auto problem = clip.problem();
    if (problem.isNotEmpty())
    {
        quiet = problem;
        if (status == Clip::Status::missing)
            loud = "The vocal can't be opened";
    }
    roll.say (loud, quiet);
    transfer.setToggleState (clip.isRecording(), juce::dontSendNotification);

    // Over the notes: the same, or what there is to see.
    juce::String now;
    if (problem.isNotEmpty() && there)
        now = problem;
    else if (status != Clip::Status::ready)
        now = there ? loud : juce::String();
    else if (bypass.getToggleState())
        now = "Bypassed";
    else if (clip.isRendering())
        now = "Rendering";
    else
    {
        const auto count = (int) clip.notes().size(), chosen = (int) roll.chosen().size();
        now = count == 0 ? juce::String ("No sung notes found") : (chosen > 0 ? juce::String (chosen) + " of " : juce::String()) + juce::String (count) + (count == 1 ? " note" : " notes");
    }
    if (now != words)
    {
        if (now.isNotEmpty() && status != Clip::Status::ready)
            juce::AccessibilityHandler::postAnnouncement (now, juce::AccessibilityHandler::AnnouncementPriority::medium);
        words = now;
        repaint (left, rollTop, right - left, tools);
    }
}

bool Panel::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const auto is = [&] (int code) { return key.isKeyCode (code); };
    if (mods.isCommandDown() && (is ('z') || is ('Z')))
    {
        if (mods.isShiftDown())
            clip.redo();
        else
            clip.undo();
        refresh();
        return true;
    }
    if (mods.isCommandDown() && (is ('a') || is ('A')))
    {
        roll.chooseAll();
        return true;
    }
    if (mods.isCommandDown())
        return false;
    if (is (juce::KeyPress::escapeKey))
    {
        if (split.getToggleState())
            split.onClick();
        else
            roll.choose ({});
        return true;
    }
    if (is (juce::KeyPress::upKey) || is (juce::KeyPress::downKey))
    {
        const bool done = roll.nudge (is (juce::KeyPress::upKey) ? 1 : -1, mods.isAltDown());
        refresh();
        return done;
    }
    if (is (juce::KeyPress::leftKey) || is (juce::KeyPress::rightKey))
        return roll.walk (is (juce::KeyPress::rightKey) ? 1 : -1);
    return false;       // the space bar stays Logic's
}

void Panel::mouseDown (const juce::MouseEvent&) { grabKeyboardFocus(); }

void Panel::paint (juce::Graphics& g)
{
    g.fillAll (white);
    const auto wordmark = spaced (23.5f, true, 0.27f);
    g.setColour (black);
    write (g, "CONSERVATIVE", { (float) left, 20.0f, 360.0f, 34.0f }, wordmark, juce::Justification::centredLeft);
    const float used = juce::GlyphArrangement::getStringWidth (wordmark, "CONSERVATIVE");
    g.setColour (grey);
    write (g, "by hiccup audio  " JucePlugin_VersionString, { (float) left + used + 12.0f, 21.5f, 260.0f, 34.0f }, font (17.0f), juce::Justification::centredLeft);

    g.setColour (box);
    g.fillRect (left, rollTop, right - left, boxTop - 12 - rollTop);
    g.fillRect (centre.getX() - 16, boxTop, 288, boxHeight);
    g.setColour (black);
    write (g, words, { (float) left + 16.0f, (float) rollTop + 11.0f, 420.0f, 22.0f }, font (17.0f, true), juce::Justification::centredLeft);
    write (g, "Correct pitch", { (float) left + 16.0f, (float) boxTop + 11.0f, 160.0f, 22.0f }, font (17.0f, true), juce::Justification::centredLeft);
    if (over)
        g.drawRect (roll.getBounds().getUnion ({ left, rollTop, right - left, tools }), 2);
}

void Panel::resized()
{
    auto top = juce::Rectangle<int> (left, 19, right - left, 36);
    bypass.setBounds (top.removeFromRight (96));
    top.removeFromRight (12);
    transfer.setBounds (top.removeFromRight (108));
    top.removeFromRight (12);
    import.setBounds (top.removeFromRight (92));

    auto bar = juce::Rectangle<int> (left, rollTop + 9, right - left - 12, 26);
    for (juce::TextButton* b : { &redo, &undo })
    {
        b->setBounds (bar.removeFromRight (58));
        bar.removeFromRight (6);
    }
    bar.removeFromRight (10);
    for (juce::TextButton* b : { &reset, &merge, &split })
    {
        b->setBounds (bar.removeFromRight (62));
        bar.removeFromRight (6);
    }
    bar.removeFromRight (10);
    play.setBounds (bar.removeFromRight (62));

    roll.setBounds (left, rollTop + tools, right - left, boxTop - 12 - rollTop - tools);

    const int boxWidth = 288, gap = 12, each = (right - left - boxWidth - 5 * gap) / 5;
    root.setBounds (left + 16, boxTop + 42, 60, 27);
    scale.setBounds (left + 82, boxTop + 42, boxWidth - 82 - 16, 27);
    correct.setBounds (left + boxWidth - 16 - 84, boxTop + 9, 84, 26);
    centre.setBounds (left + 16, boxTop + 76, 121, 40);
    steady.setBounds (left + boxWidth - 16 - 121, boxTop + 76, 121, 40);
    int x = left + boxWidth + gap;
    for (Amount* a : { &pitch, &modulation, &drift, &formant, &level })
    {
        a->setBounds (x, boxTop, a == &level ? right - x : each, boxHeight);
        x += each + gap;
    }
}

// Editor --------------------------------------------------------------------

Editor::Editor (Processor& p) : AudioProcessorEditor (p), owner (p), panel (p)
{
    addAndMakeVisible (panel);
    limits.setFixedAspectRatio ((double) Panel::width / Panel::height);
    limits.setSizeLimits (Panel::width * 9 / 10, Panel::height * 9 / 10, Panel::width * 2, Panel::height * 2);
    setConstrainer (&limits);
    setResizable (true, true);
    const float scale = juce::jlimit (0.9f, 2.0f, owner.windowScale.load());
    setSize (juce::roundToInt ((float) Panel::width * scale), juce::roundToInt ((float) Panel::height * scale));
}

void Editor::paint (juce::Graphics& g) { g.fillAll (white); }

void Editor::resized()
{
    const float scale = (float) getWidth() / (float) Panel::width;
    panel.setTransform (juce::AffineTransform::scale (scale));
    panel.setBounds (0, 0, Panel::width, Panel::height);
    owner.windowScale = scale;
}
