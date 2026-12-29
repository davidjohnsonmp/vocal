// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Look.h"
#include "PluginProcessor.h"
#include "Roll.h"

class Panel final : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit Panel (Processor&);
    ~Panel() override;

    static constexpr int width = 1000, height = 600;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    void refresh();
    Roll& notes() noexcept { return roll; }
    const juce::String& message() const noexcept { return words; }

    // The controls, in the order that they are on screen.
    Amount centre { "Centre", "%", { 0, 100, 100, 0, false }, Amount::Size::compact };
    Amount steady { "Drift", "%", { 0, 100, 0, 0, false }, Amount::Size::compact };
    Amount pitch { "Pitch", "st", { -12, 12, 0, 2, true } };
    Amount modulation { "Vibrato", "%", { 0, 200, 100, 0, false } };
    Amount drift { "Drift", "%", { 0, 200, 100, 0, false } };
    Amount formant { "Formant", "st", { -12, 12, 0, 1, true } };
    Amount level { "Level", "dB", { -24, 12, 0, 1, true } };
    juce::TextButton import { "Import" }, transfer { "Transfer" }, bypass { "Bypass" };
    juce::TextButton play { "Play" }, split { "Split" }, merge { "Merge" }, reset { "Reset" }, undo { "Undo" }, redo { "Redo" };
    juce::TextButton root { "C" }, scale { "Chromatic" }, correct { "Correct" };

private:
    void timerCallback() override;
    using Field = float conservative::Note::*;
    void connect (Amount&, Field, float perUnit, float low, float high);
    void showChoice();
    void showStatus();
    void apply (std::vector<int>, bool remember);
    void change (const std::function<void (conservative::Notes&, const std::vector<int>&)>&);
    void mergeChosen();
    void resetChosen();
    void splitAt (int note, int frame);
    void chooseRoot();
    void chooseScale();
    void openMenu (juce::Point<int>, int note, int frame);
    void openFile();
    void bring (const juce::File&);
    juce::PopupMenu::Options under (juce::Component&);

    Processor& processor;
    Clip& clip;
    juce::SharedResourcePointer<Faces> faces;
    Look look;
    Roll roll;
    juce::ParameterAttachment bypassAttachment;
    conservative::Notes before;
    std::shared_ptr<const Analysis> beforeOf;
    juce::String words;
    double dragFrom = 0.0;
    std::unique_ptr<juce::FileChooser> chooser;
    int seen = -1, pace = 0;
    bool over = false;
    juce::TooltipWindow tips;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Panel)
};

class Editor final : public juce::AudioProcessorEditor
{
public:
    explicit Editor (Processor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    Panel& content() noexcept { return panel; }

private:
    Processor& owner;
    Panel panel;
    juce::ComponentBoundsConstrainer limits;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
