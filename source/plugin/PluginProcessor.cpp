// Conservative by Hiccup Audio
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginProcessor.h"

#include "PluginEditor.h"

Processor::Processor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    // The same name inside as in version 1, so that automation of it still works.
    addParameter (bypass = new juce::AudioParameterBool (juce::ParameterID { "bypass", 1 }, "Bypass", false));
}

bool Processor::isBusesLayoutSupported (const BusesLayout& layout) const
{
    const auto in = layout.getMainInputChannelSet(), out = layout.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return (out == stereo && (in == stereo || in == mono)) || (out == mono && in == mono);
}

void Processor::prepareToPlay (double sampleRate, int)
{
    rate = sampleRate;
    step = (float) (1.0 / (0.006 * sampleRate));
    wet = 0.0f;
    heard = {};
    faded = fadeLength;
    setLatencySamples (0);
    clip.prepare (sampleRate);
}

void Processor::render (juce::AudioBuffer<float>& buffer, bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples(), ins = getTotalNumInputChannels(), outs = std::min (2, getTotalNumOutputChannels());
    if (n == 0 || outs == 0)
        return;
    if (ins == 1 && outs == 2)
        buffer.copyFrom (1, 0, buffer, 0, 0, n);

    bool playing = false, placed = false;
    int64_t position = 0;
    if (const auto* host = getPlayHead())
        if (const auto info = host->getPosition())
        {
            playing = info->getIsPlaying();
            if (const auto samples = info->getTimeInSamples())
            {
                position = *samples;
                placed = true;
                lastPosition.store (position, std::memory_order_relaxed);
            }
        }
    hostPlaying.store (playing, std::memory_order_relaxed);
    if (playing)
        clip.previewing.store (false, std::memory_order_relaxed);

    float* out[2] = { buffer.getWritePointer (0), buffer.getWritePointer (outs - 1) };
    const auto* take = clip.enter();
    if (placed)
        clip.record (out, std::min (outs, std::max (1, ins)), n, playing, position, isNonRealtime());

    const bool bypassed = forceBypass || bypass->get();
    const bool preview = clip.previewing.load (std::memory_order_relaxed);
    const bool fits = take != nullptr && std::abs (take->rate - rate) < 0.5;
    const bool inside = fits && ((playing && placed) || preview);
    const int64_t first = ! inside ? 0 : (preview ? (int64_t) clip.previewAt.load (std::memory_order_relaxed) : position - take->start);
    // Bypassed, you hear the track itself, and in a preview the recording without its edits.
    const bool use = inside && ! clip.isRecording() && (preview || ! bypassed);

    if (use || (wet > 0.0f && fits))
    {
        // An edit may arrive in the middle of a note. Slide into it, over as many blocks as that takes.
        const Heard current { take->serial, preview && bypassed };
        if (! (current == heard) && wet > 0.0f)
        {
            leaving = heard;
            faded = 0;
        }
        heard = current;
        clip.hear (take->serial);
        const auto& sides = *take->find (current.serial, current.plain);
        const auto* old = faded < fadeLength ? take->find (leaving.serial, leaving.plain) : nullptr;
        if (old == nullptr)
            faded = fadeLength;

        // At its end the clip makes way for the track in time, and after a stop it goes on for a moment, so that nothing breaks off.
        const int64_t from = inside ? first : tail, edge = take->length - (int64_t) std::ceil (1.0f / step);
        for (int i = 0; i < n; ++i)
        {
            const int64_t at = from + i;
            const bool there = at >= 0 && at < take->length;
            wet = use && there && (at < edge || preview) ? std::min (1.0f, wet + step) : std::max (0.0f, wet - step);
            float t = 1.0f;
            if (old != nullptr)
            {
                t = ((float) faded + 0.5f) / (float) fadeLength;
                t *= t * (3.0f - 2.0f * t);
                if (++faded == fadeLength)
                    old = nullptr;
            }
            if (wet <= 0.0f)
                continue;
            for (int c = 0; c < outs; ++c)
            {
                float v = there ? Take::read (sides[(size_t) c], (int) at) : 0.0f;
                if (old != nullptr && there)
                {
                    const float o = Take::read ((*old)[(size_t) c], (int) at);
                    v = o + t * (v - o);
                }
                out[c][i] += wet * (v - out[c][i]);
            }
        }
        tail = from + n;
        if (use && preview)
        {
            const bool ended = first + n >= take->length;
            clip.previewAt.store (ended ? 0 : (int) (first + n), std::memory_order_relaxed);
            if (ended)
                clip.previewing.store (false, std::memory_order_relaxed);
        }
    }
    else
        wet = 0.0f;
    head.store (inside && first >= 0 && first < take->length ? (double) first / rate : -1.0, std::memory_order_relaxed);
    clip.leave();
}

void Processor::getStateInformation (juce::MemoryBlock& data)
{
    // The outer shape is version 1's.
    juce::XmlElement xml ("CONSERVATIVE");
    xml.setAttribute ("version", 2);
    xml.setAttribute ("window", (double) windowScale.load());
    auto* parameter = xml.createNewChildElement ("STATE")->createNewChildElement ("PARAM");
    parameter->setAttribute ("id", bypass->paramID);
    parameter->setAttribute ("value", bypass->get() ? 1.0 : 0.0);
    xml.addChildElement (clip.save().release());
    copyXmlToBinary (xml, data);
}

void Processor::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("CONSERVATIVE"))
        return;
    windowScale = (float) juce::jlimit (0.75, 2.0, xml->getDoubleAttribute ("window", 1.0));

    bool off = false;
    double formant = 0.0;
    if (const auto* state = xml->getChildByName ("STATE"))
        for (const auto* p : state->getChildWithTagNameIterator ("PARAM"))
        {
            const auto id = p->getStringAttribute ("id");
            const double v = p->getDoubleAttribute ("value");
            if (id == bypass->paramID)
                off = off || v > 0.5;
            else if (id == "pt_on")             // version 1 could switch its pitch edits off on their own
                off = off || v < 0.5;
            else if (id == "pt_formant")
                formant = juce::jlimit (-12.0, 12.0, v);
        }
    bypass->setValueNotifyingHost (off ? 1.0f : 0.0f);
    if (const auto* saved = xml->getChildByName ("CLIP"))
        clip.restore (*saved, formant);
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
