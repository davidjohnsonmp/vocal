// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The look: black on white, square boxes, and nothing else. The same family as Pitchy and Noise Suppression.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace ink
{
const juce::Colour white { 0xffffffff }, box { 0xfff4f4f4 }, hover { 0xffe6e6e6 }, rule { 0xffcfcfcf }, black { 0xff000000 }, grey { 0xff606060 }, faint { 0xff8a8a8a };

juce::Font font (float size, bool bold = false);
juce::Font spaced (float size, bool bold, float tracking);
void write (juce::Graphics&, const juce::String&, juce::Rectangle<float>, const juce::Font&, juce::Justification);
} // namespace ink

// The typeface, shared by every open window.
struct Faces
{
    Faces();
    juce::Typeface::Ptr regular, bold;
};

class Look final : public juce::LookAndFeel_V4
{
public:
    Look();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    void fillTextEditorBackground (juce::Graphics&, int, int, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int, int, juce::TextEditor&) override {}
    juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;
    void drawTooltip (juce::Graphics&, const juce::String&, int, int) override;
    void drawPopupMenuBackground (juce::Graphics&, int, int) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>&, bool, bool, bool, bool, bool, const juce::String&, const juce::String&, const juce::Drawable*, const juce::Colour*) override;
    void getIdealPopupMenuItemSize (const juce::String&, bool, int, int&, int&) override;
    int getPopupMenuBorderSize() override { return 1; }
    int getMenuWindowFlags() override { return 0; }     // no shadow
};

// A box with a heading, a number and a line to set it with. Drag anywhere in it; double-click to type; Option-click for
// the normal value. The compact kind is one row of words over the line, to put inside another box.
class Amount final : public juce::Component, public juce::SettableTooltipClient
{
public:
    struct Range { double low, high, normal; int places; bool sign; };
    enum class Size { box, compact };
    Amount (juce::String title, juce::String unit, Range, Size = Size::box);
    ~Amount() override;

    void show (double value, const juce::String& note = {});
    double value() const noexcept { return now; }

    std::function<void()> onStart;              // before anything moves
    std::function<void (double)> onMove;        // by how much, since onStart
    std::function<void (double)> onSet;         // to exactly this

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }
    void enablementChanged() override { repaint(); }
    bool keyPressed (const juce::KeyPress&) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void startTyping();
    juce::TextEditor* typing() const noexcept { return entry.get(); }
    juce::String text() const;

private:
    void set (double);
    void finishTyping (bool keep);
    juce::Rectangle<float> numberArea() const;

    juce::String title, unit, note;
    Range range;
    Size size;
    double now, from = 0.0, moved = 0.0;
    float lastX = 0.0f;
    bool dragging = false;
    std::unique_ptr<juce::TextEditor> entry;
};
