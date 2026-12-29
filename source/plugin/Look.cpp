// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Look.h"

#include "BinaryData.h"

using namespace ink;

juce::Font ink::font (float size, bool bold)
{
    const juce::SharedResourcePointer<Faces> faces;
    return juce::Font (juce::FontOptions (bold ? faces->bold : faces->regular).withHeight (size));
}
juce::Font ink::spaced (float size, bool bold, float tracking) { return font (size, bold).withExtraKerningFactor (tracking); }

void ink::write (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> area, const juce::Font& f, juce::Justification j)
{
    g.setFont (f);
    // The face sits high in its line, so capitals and figures need a nudge to look centred.
    g.drawText (t, area.translated (0.0f, f.getHeight() * 0.09f), j, false);
}

Faces::Faces()
    : regular (juce::Typeface::createSystemTypefaceFor (ConservativeData::FaceRegular_ttf, ConservativeData::FaceRegular_ttfSize)),
      bold (juce::Typeface::createSystemTypefaceFor (ConservativeData::FaceBold_ttf, ConservativeData::FaceBold_ttfSize))
{
}

// Look ----------------------------------------------------------------------

Look::Look()
{
    setColour (juce::TextEditor::textColourId, black);
    setColour (juce::TextEditor::highlightColourId, rule);
    setColour (juce::TextEditor::highlightedTextColourId, black);
    setColour (juce::CaretComponent::caretColourId, black);
    setColour (juce::PopupMenu::backgroundColourId, white);
}

void Look::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto area = b.getLocalBounds().toFloat();
    const bool on = b.getToggleState();
    g.setColour (on ? black : (! b.isEnabled() ? white : (down ? rule : (over ? hover : white))));
    g.fillRect (area);
    g.setColour (b.isEnabled() ? black : rule);
    g.drawRect (area, 1.0f);
    if (b.hasKeyboardFocus (false))
    {
        g.setColour (on ? white : black);
        g.drawRect (area.reduced (4.0f), 1.0f);
    }
}

void Look::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    // Tall buttons speak in capitals. A button that opens a list shows what is chosen, and a mark.
    const bool list = b.getProperties()["list"];
    const auto area = b.getLocalBounds().toFloat();
    g.setColour (b.getToggleState() ? white : (b.isEnabled() ? black : faint));
    if (! list)
    {
        write (g, b.getButtonText().toUpperCase(), area, spaced (b.getHeight() > 30 ? 13.5f : 12.0f, true, 0.05f), juce::Justification::centred);
        return;
    }
    write (g, b.getButtonText(), area.withTrimmedLeft (10.0f), font (16.0f), juce::Justification::centredLeft);
    juce::Path mark;
    const float x = area.getRight() - 15.0f, y = area.getCentreY();
    mark.addTriangle (x - 4.0f, y - 2.0f, x + 4.0f, y - 2.0f, x, y + 3.0f);
    g.fillPath (mark);
}

void Look::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor&)
{
    g.setColour (white);
    g.fillRect (0, 0, w, h);
    g.setColour (black);
    g.drawRect (0, 0, w, h);
}

juce::Rectangle<int> Look::getTooltipBounds (const juce::String& t, juce::Point<int> at, juce::Rectangle<int> parent)
{
    juce::GlyphArrangement glyphs;
    glyphs.addJustifiedText (font (16.0f), t, 0.0f, 0.0f, 250.0f, juce::Justification::left);
    const auto size = glyphs.getBoundingBox (0, -1, true).getSmallestIntegerContainer();
    return juce::Rectangle<int> (at.x + 12, at.y + 18, size.getWidth() + 22, size.getHeight() + 16).constrainedWithin (parent);
}

void Look::drawTooltip (juce::Graphics& g, const juce::String& t, int, int)
{
    g.fillAll (black);
    g.setColour (white);
    juce::GlyphArrangement glyphs;
    const auto f = font (16.0f);
    glyphs.addJustifiedText (f, t, 10.0f, 8.0f + f.getAscent(), 250.0f, juce::Justification::left);
    glyphs.draw (g);
}

void Look::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (white);
    g.setColour (black);
    g.drawRect (0, 0, w, h);
}

void Look::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool separator, bool active, bool lit, bool ticked, bool, const juce::String& t,
                              const juce::String& keys, const juce::Drawable*, const juce::Colour*)
{
    if (separator)
    {
        g.setColour (rule);
        g.fillRect (area.getX(), area.getCentreY(), area.getWidth(), 1);
        return;
    }
    const bool on = lit && active;
    if (on || ticked)
    {
        g.setColour (ticked ? black : hover);
        g.fillRect (area);
    }
    g.setColour (ticked ? white : (active ? black : faint));
    write (g, t, area.toFloat().withTrimmedLeft (12.0f), font (16.5f), juce::Justification::centredLeft);
    g.setColour (ticked ? white : grey);
    write (g, keys, area.toFloat().withTrimmedRight (12.0f), font (14.0f), juce::Justification::centredRight);
}

void Look::getIdealPopupMenuItemSize (const juce::String& t, bool separator, int, int& w, int& h)
{
    w = separator ? 40 : juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (16.5f), t)) + 32;
    h = separator ? 9 : 28;
}

// Amount --------------------------------------------------------------------

Amount::Amount (juce::String t, juce::String u, Range r, Size s) : title (std::move (t)), unit (std::move (u)), range (r), size (s), now (r.normal)
{
    setTitle (title);
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

Amount::~Amount() { entry.reset(); }

void Amount::show (double value, const juce::String& words)
{
    value = juce::jlimit (range.low, range.high, value);
    if (std::abs (value - now) < 1e-6 && words == note)
        return;
    const bool different = std::abs (value - now) >= 1e-6;
    now = value;
    note = words;
    repaint();
    if (auto* h = different ? getAccessibilityHandler() : nullptr)
        h->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
}

juce::String Amount::text() const
{
    const double v = std::abs (now) < 0.5 * std::pow (10.0, -range.places) ? 0.0 : now;
    return (range.sign && v > 0.0 ? "+" : "") + juce::String (v, range.places);
}

juce::Rectangle<float> Amount::numberArea() const
{
    if (size == Size::compact)
        return { (float) getWidth() - 62.0f, 0.0f, 62.0f, 22.0f };
    return { 14.0f, 37.0f, (float) getWidth() - 20.0f, 36.0f };
}

void Amount::paint (juce::Graphics& g)
{
    const bool small = size == Size::compact;
    const float left = small ? 0.0f : 14.0f, w = (float) getWidth() - 2.0f * left;
    const auto strong = isEnabled() ? black : faint;
    if (! small)
        g.fillAll (box);
    if (hasKeyboardFocus (true) && entry == nullptr)
    {
        g.setColour (black);
        g.drawRect (small ? getLocalBounds().reduced (0, 0) : getLocalBounds(), 1);
    }

    g.setColour (strong);
    if (small)
        write (g, title, { left + (hasKeyboardFocus (true) ? 4.0f : 0.0f), 0.0f, w, 22.0f }, font (16.0f), juce::Justification::centredLeft);
    else
        write (g, title, { left, 11.0f, w, 22.0f }, font (17.0f, true), juce::Justification::centredLeft);

    if (entry == nullptr)
    {
        const auto t = text();
        if (small)
        {
            g.setColour (isEnabled() ? grey : faint);
            write (g, t + unit, numberArea().withTrimmedRight (hasKeyboardFocus (true) ? 4.0f : 0.0f), font (16.0f), juce::Justification::centredRight);
        }
        else
        {
            const auto big = font (31.0f);
            g.setColour (isEnabled() && std::abs (now - range.normal) > 1e-3 ? black : faint);
            write (g, t, numberArea(), big, juce::Justification::centredLeft);
            const float used = juce::GlyphArrangement::getStringWidth (big, t);
            g.setColour (grey);
            write (g, unit, numberArea().withTrimmedLeft (used + 4.0f).translated (0.0f, 4.0f), font (16.0f), juce::Justification::centredLeft);
        }
    }

    const float y = small ? 31.0f : 84.0f, thumb = small ? 11.0f : 13.0f;
    const auto place = [&] (double v) { return left + (w - thumb) * (float) ((v - range.low) / (range.high - range.low)); };
    const float at = place (now), rest = range.sign ? place (0.0) : left;
    g.setColour (rule);
    g.fillRect (left, y - 1.0f, w, 2.0f);
    if (! isEnabled())
        return;
    if (range.sign || std::abs (range.normal - range.low) > 1e-9)       // where it is normally
        g.fillRect (place (range.normal) + thumb * 0.5f - 1.0f, y - 5.0f, 2.0f, 10.0f);
    g.setColour (black);
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (std::min (at, rest) + (range.sign ? thumb * 0.5f : 0.0f), y - 1.0f, std::max (at, rest) + (range.sign ? thumb * 0.5f : 0.0f), y + 1.0f));
    g.fillRect (juce::Rectangle<float> (at, y - thumb * 0.5f, thumb, thumb).expanded (isMouseOverOrDragging() ? 1.5f : 0.0f));
    if (! small)
    {
        g.setColour (grey);
        write (g, note, { left, 95.0f, w + 6.0f, 18.0f }, font (14.5f), juce::Justification::centredLeft);
    }
}

void Amount::resized()
{
    if (entry != nullptr)
        entry->setBounds (numberArea().toNearestInt().withWidth (size == Size::compact ? 62 : getWidth() - 28));
}

void Amount::set (double v)
{
    if (onSet)
        onSet (juce::jlimit (range.low, range.high, v));
}

void Amount::mouseDown (const juce::MouseEvent& e)
{
    finishTyping (true);
    dragging = false;
    if (! isEnabled())
        return;
    if (e.mods.isAltDown())
    {
        set (range.normal);
        return;
    }
    dragging = true;
    from = now;
    moved = 0.0;
    lastX = e.position.x;
}

void Amount::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging || (moved == 0.0 && std::abs (e.getDistanceFromDragStartX()) < 2))
        return;
    if (moved == 0.0 && onStart)
        onStart();
    // The number moves by how far you drag. It never jumps to the pointer. Shift is ten times finer.
    const double perPoint = (range.high - range.low) / 260.0 * (e.mods.isShiftDown() ? 0.1 : 1.0);
    moved = juce::jlimit (range.low - range.high, range.high - range.low, moved + (e.position.x - lastX) * perPoint);
    if (moved == 0.0)
        moved = 1e-9;
    lastX = e.position.x;
    if (onMove)
        onMove (moved);
}

void Amount::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    repaint();
}

void Amount::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isEnabled() && ! e.mods.isAltDown())
        startTyping();
}

bool Amount::keyPressed (const juce::KeyPress& key)
{
    if (! isEnabled())
        return false;
    const double big = std::pow (10.0, 1 - range.places), step = key.getModifiers().isShiftDown() ? 0.1 * big : big;
    if (key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::rightKey))
        set (now + step);
    else if (key.isKeyCode (juce::KeyPress::downKey) || key.isKeyCode (juce::KeyPress::leftKey))
        set (now - step);
    else if (key == juce::KeyPress::returnKey)
        startTyping();
    else
        return false;
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> Amount::createAccessibilityHandler()
{
    struct Value final : public juce::AccessibilityValueInterface
    {
        explicit Value (Amount& a) : owner (a) {}
        bool isReadOnly() const override { return ! owner.isEnabled(); }
        double getCurrentValue() const override { return owner.now; }
        juce::String getCurrentValueAsString() const override { return owner.text() + " " + owner.unit; }
        void setValue (double v) override { owner.set (v); }
        void setValueAsString (const juce::String& s) override { owner.set (s.getDoubleValue()); }
        AccessibleValueRange getRange() const override { return { { owner.range.low, owner.range.high }, std::pow (10.0, -owner.range.places) }; }
        Amount& owner;
    };
    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

void Amount::startTyping()
{
    if (entry != nullptr)
        return;
    const float height = size == Size::compact ? 15.0f : 24.0f;
    entry = std::make_unique<juce::TextEditor>();
    entry->setFont (font (height));
    entry->setJustification (juce::Justification::centredLeft);
    entry->setIndents (5, 0);
    entry->setInputRestrictions (7, "+-0123456789.,");
    entry->setText (text(), false);
    entry->setSelectAllWhenFocused (true);
    entry->onReturnKey = [this] { finishTyping (true); };
    entry->onEscapeKey = [this] { finishTyping (false); };
    entry->onFocusLost = [this] { finishTyping (true); };
    addAndMakeVisible (*entry);
    resized();
    entry->grabKeyboardFocus();
    entry->selectAll();
    repaint();
}

void Amount::finishTyping (bool keep)
{
    if (entry == nullptr)
        return;
    const auto typed = entry->getText().replaceCharacter (',', '.').trim();
    entry->onFocusLost = nullptr;
    removeChildComponent (entry.get());
    // The editor may be what called this, so let it finish before it goes.
    juce::MessageManager::callAsync ([old = std::shared_ptr<juce::TextEditor> (entry.release())] {});
    if (keep && typed.containsAnyOf ("0123456789"))
        set (typed.trimCharactersAtStart ("+").getDoubleValue());
    repaint();
}
