// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Clip.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

class Processor final : public juce::AudioProcessor
{
public:
    Processor();
    ~Processor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;

    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { render (b, false); }
    void processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { render (b, true); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Conservative"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypass; }

    juce::AudioParameterBool& bypassSwitch() const noexcept { return *bypass; }
    Clip& vocal() noexcept { return clip; }

    // For the window: where playback is in the vocal, in seconds, or less than 0 outside it.
    double playhead() const noexcept { return head.load (std::memory_order_relaxed); }
    bool isHostPlaying() const noexcept { return hostPlaying.load (std::memory_order_relaxed); }
    int64_t hostPosition() const noexcept { return lastPosition.load (std::memory_order_relaxed); }

    std::atomic<float> windowScale { 1.0f };

private:
    void render (juce::AudioBuffer<float>&, bool forceBypass);

    juce::AudioParameterBool* bypass = nullptr;     // the host owns it
    Clip clip;
    double rate = 0.0;
    float wet = 0.0f, step = 0.01f;                 // how much of the output is the clip
    int64_t tail = 0;                               // where in the clip the last block ended
    struct Heard { uint32_t serial = 0; bool plain = false; bool operator== (const Heard& o) const noexcept { return serial == o.serial && plain == o.plain; } };
    Heard heard, leaving;                           // what was played last, and what it is fading out of
    static constexpr int fadeLength = 512;
    int faded = fadeLength;

    std::atomic<double> head { -1.0 };
    std::atomic<bool> hostPlaying { false };
    std::atomic<int64_t> lastPosition { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
