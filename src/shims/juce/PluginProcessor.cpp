/*
    This file is part of Likyu — https://github.com/pob31/likyu

    Copyright (C) 2026 Pierre-Olivier Boulant

    Likyu is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, either version 3 of the License, or (at your option) any later
    version. Likyu is distributed in the hope that it will be useful, but
    WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
    or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
    (LICENSE, at the repository root) for more details.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "PluginProcessor.h"

#include "EditorWindow.h"

#include <core/ValueText.h>
#include <dsp/rt/RtCheck.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace likyu
{
    namespace
    {
        /*  Bumped only if a parameter is ever ADDED after the IDs freeze (AU
            orders parameters by this hint, then by ID). */
        constexpr int parameterVersionHint = 1;

        juce::AudioChannelSet setForChannels (int channels)
        {
            return channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        }

        /*  A continuous parameter's 0 to 1: the table's own mapping
            (dsp/Parameters.h) between the range's FLOAT bounds, which JUCE
            passes, so that the ends map to exactly 0 and 1 (0.1 as a float is
            a little above 0.1, and auval sets and reads back each end); and a
            snap that gives back a value within a millionth of a round number
            as that number, so that every default maps to itself through the
            float arithmetic (auval warned on 18 that did not, Phase 1). */
        juce::NormalisableRange<float> rangeFor (const dsp::ParamSpec& spec)
        {
            const auto skew = spec.skew;

            return { static_cast<float> (spec.minimum), static_cast<float> (spec.maximum),
                     [skew] (float lo, float hi, float proportion)
                     {
                         return static_cast<float> (dsp::fromNormalised (skew, lo, hi, static_cast<double> (proportion)));
                     },
                     [skew] (float lo, float hi, float value)
                     {
                         return static_cast<float> (dsp::toNormalised (skew, lo, hi, static_cast<double> (value)));
                     },
                     [] (float lo, float hi, float value)
                     {
                         const auto clamped = std::clamp (static_cast<double> (value), static_cast<double> (lo), static_cast<double> (hi));
                         return std::clamp (static_cast<float> (dsp::snapToRound (clamped)), lo, hi);
                     } };
        }

        std::unique_ptr<juce::RangedAudioParameter> makeParameter (const dsp::ParamSpec& spec)
        {
            const juce::ParameterID id { juce::String (spec.id), parameterVersionHint };
            const juce::String name (spec.name);

            switch (spec.kind)
            {
                case dsp::ParamKind::toggle:
                    return std::make_unique<juce::AudioParameterBool> (
                        id, name, spec.defaultValue > 0.5,
                        juce::AudioParameterBoolAttributes().withAutomatable (spec.automatable));

                case dsp::ParamKind::choice:
                {
                    juce::StringArray entries;

                    for (const auto& entry : spec.choices)
                        entries.add (juce::String (entry));

                    return std::make_unique<juce::AudioParameterChoice> (
                        id, name, entries, static_cast<int> (spec.defaultValue),
                        juce::AudioParameterChoiceAttributes().withAutomatable (spec.automatable));
                }

                case dsp::ParamKind::continuous:
                    break;
            }

            /*  The unit is in the value text (core/ValueText.h), where the
                hosts of Phase 1 show it; not also as a label, which some hosts
                print after the text. */
            const auto* s = &spec;

            // The reader below answers with the parameter's own value when a text names none.
            const auto self = std::make_shared<const juce::AudioParameterFloat*> (nullptr);

            auto parameter = std::make_unique<juce::AudioParameterFloat> (
                id, name, rangeFor (spec), static_cast<float> (spec.defaultValue),
                juce::AudioParameterFloatAttributes()
                    .withAutomatable (spec.automatable)
                    .withStringFromValueFunction ([s] (float value, int maximumLength)
                    {
                        const auto text = core::valueText (*s, static_cast<double> (value));
                        return maximumLength > 0 ? text.substring (0, maximumLength) : text;
                    })
                    .withValueFromStringFunction ([s, self] (const juce::String& text)
                    {
                        if (const auto value = core::valueFromText (*s, text))
                            return static_cast<float> (*value);

                        return *self != nullptr ? (*self)->get() : static_cast<float> (s->defaultValue);
                    }));

            *self = parameter.get();
            return parameter;
        }
    }

    //==========================================================================
    LikyuProcessor::LikyuProcessor (int defaultChannels)
        : juce::AudioProcessor (BusesProperties()
                                    .withInput ("Input", setForChannels (defaultChannels), true)
                                    .withOutput ("Output", setForChannels (defaultChannels), true)
                                    /*  Not enabled by default: JUCE's LV2 wrapper then marks its
                                        ports lv2:connectionOptional, and a host that never routes a
                                        sidechain never sees the plugin ask for one. */
                                    .withInput ("Sidechain", setForChannels (defaultChannels), false))
    {
        const auto& table = dsp::parameterTable();
        parameters.reserve (table.size());
        readers.reserve (table.size());

        for (const auto& spec : table)
        {
            auto parameter = makeParameter (spec);
            parameters.push_back (parameter.get());

            Reader reader;
            reader.continuous = dynamic_cast<juce::AudioParameterFloat*> (parameter.get());
            reader.choice = dynamic_cast<juce::AudioParameterChoice*> (parameter.get());
            reader.toggle = dynamic_cast<juce::AudioParameterBool*> (parameter.get());
            readers.push_back (reader);

            addParameter (parameter.release());
        }

        // TEMPORARY until the listening pass has set them: the transient shaper's constants, after the table.
        const auto& times = dsp::temporaryTransientSpecs();

        for (std::size_t i = 0; i < times.size() && i < transientTimeParameters.size(); ++i)
        {
            auto parameter = makeParameter (times[i]);
            transientTimeParameters[i] = dynamic_cast<juce::AudioParameterFloat*> (parameter.get());
            jassert (transientTimeParameters[i] != nullptr);
            addParameter (parameter.release());
        }

        parameterAt (dsp::indexOf (dsp::GlobalParam::lookahead)).addListener (this);

        /*  The layout from the start: JUCE calls processorLayoutsChanged only
            when a host asks for another than the default, and an editor may
            be used before the first prepareToPlay. */
        updateLayout();

        startTimer (latencyPollMs);
    }

    LikyuProcessor::~LikyuProcessor()
    {
        stopTimer();
        parameterAt (dsp::indexOf (dsp::GlobalParam::lookahead)).removeListener (this);
    }

    //==========================================================================
    juce::RangedAudioParameter& LikyuProcessor::parameterAt (int index) const
    {
        jassert (juce::isPositiveAndBelow (index, static_cast<int> (parameters.size())));
        return *parameters[static_cast<std::size_t> (index)];
    }

    double LikyuProcessor::valueOf (int index) const
    {
        const auto& parameter = parameterAt (index);
        return static_cast<double> (parameter.convertFrom0to1 (parameter.getValue()));
    }

    void LikyuProcessor::setValue (int index, double value)
    {
        auto& parameter = parameterAt (index);
        parameter.setValueNotifyingHost (parameter.convertTo0to1 (static_cast<float> (value)));
    }

    void LikyuProcessor::beginGesture (int index)
    {
        parameterAt (index).beginChangeGesture();
    }

    void LikyuProcessor::endGesture (int index)
    {
        parameterAt (index).endChangeGesture();
    }

    juce::AudioProcessorEditor* LikyuProcessor::createEditor()
    {
        return new EditorWindow (*this);
    }

    /*  JUCE's LV2 wrapper sets this parameter from the host's `enabled` port
        before every block (juce_audio_plugin_client_LV2.cpp, run(), at the
        pin), and a port that is not connected reads as enabled: the editor's
        Bypass, or one loaded with a session, was undone within a block.
        Without it the wrapper calls processBlockBypassed while the port is
        off, and leaves the parameter alone. */
    juce::AudioProcessorParameter* LikyuProcessor::getBypassParameter() const
    {
        if (wrapperType == wrapperType_LV2)
            return nullptr;

        return &parameterAt (dsp::indexOf (dsp::GlobalParam::bypass));
    }

    //==========================================================================
    bool LikyuProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
    {
        const auto main = layouts.getMainInputChannelSet();

        // The same layout both sides, any layout, up to 64 channels (PRD, non-goals).
        if (main != layouts.getMainOutputChannelSet() || main.isDisabled() || main.size() > maxChannels)
            return false;

        // The sidechain: absent, mono or stereo, whatever the main width.
        if (layouts.inputBuses.size() > 1)
        {
            const auto sidechain = layouts.getChannelSet (true, 1);

            if (! sidechain.isDisabled()
                && sidechain != juce::AudioChannelSet::mono()
                && sidechain != juce::AudioChannelSet::stereo())
                return false;
        }

        return true;
    }

    /*  Called often (twice per play in Samplitude, at a lookahead change in
        Live and Bitwig: Phase 1): with the same rate and width as before,
        the lookahead and the chain keep everything, so it neither costs nor
        clicks. */
    void LikyuProcessor::prepareToPlay (double sampleRate, int)
    {
        currentSampleRate = sampleRate;

        // The chain sizes its delay line for the longest lookahead at this rate (PRD, Realtime rules).
        chain.prepare (sampleRate, getMainBusNumInputChannels());

        updateLayout();
        updateLatency();
    }

    void LikyuProcessor::releaseResources() {}

    void LikyuProcessor::reset()
    {
        chain.reset();
    }

    void LikyuProcessor::processorLayoutsChanged()
    {
        updateLayout();
    }

    //==========================================================================
    juce::String LikyuProcessor::currentLayoutName() const
    {
        return getChannelLayoutOfBus (true, 0).getSpeakerArrangementAsString();
    }

    void LikyuProcessor::updateLayout()
    {
        {
            const juce::ScopedLock lock (layoutLock);
            layoutName = currentLayoutName();
            layoutChannels = getMainBusNumInputChannels();
        }

        updateBandMasks();
    }

    /*  The lists apply only to the layout they were made for (decided by the
        author 2026-11-20): a host's layout of a moment erases nothing. */
    void LikyuProcessor::updateBandMasks()
    {
        const juce::ScopedLock lock (layoutLock);

        for (int band = 0; band < dsp::numBands; ++band)
            bandMasks[static_cast<std::size_t> (band)].store (core::effectiveMask (bandChannels, band, layoutName, layoutChannels),
                                                              std::memory_order_relaxed);
    }

    core::BandChannels LikyuProcessor::getBandChannels() const
    {
        const juce::ScopedLock lock (layoutLock);
        return bandChannels;
    }

    void LikyuProcessor::setBandChannels (const core::BandChannels& lists)
    {
        {
            const juce::ScopedLock lock (layoutLock);
            bandChannels = lists;
        }

        updateBandMasks();
    }

    std::uint64_t LikyuProcessor::bandChannelsLeftOut (int band) const
    {
        return juce::isPositiveAndBelow (band, dsp::numBands)
                   ? bandMasks[static_cast<std::size_t> (band)].load (std::memory_order_relaxed) : 0;
    }

    void LikyuProcessor::setBandChannelsLeftOut (int band, std::uint64_t leftOut)
    {
        {
            const juce::ScopedLock lock (layoutLock);

            if (layoutChannels <= 0)
                return;

            const auto edited = core::withBand (bandChannels, band, leftOut, layoutName, layoutChannels);

            // Nothing changes here (Reset on a band that has every channel): the lists of another layout stay.
            if (core::effectiveMask (edited, band, layoutName, layoutChannels)
                == core::effectiveMask (bandChannels, band, layoutName, layoutChannels))
                return;

            bandChannels = edited;
        }

        updateBandMasks();

        // State, not a parameter: without this no host knows that there is something to save.
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    }

    juce::StringArray LikyuProcessor::channelNames() const
    {
        const auto layout = getChannelLayoutOfBus (true, 0);
        juce::StringArray names;

        for (int c = 0; c < layout.size(); ++c)
        {
            const auto name = juce::AudioChannelSet::getAbbreviatedChannelTypeName (layout.getTypeOfChannel (c));
            names.add (name.isNotEmpty() && ! name.startsWith ("Discrete") ? name : juce::String (c + 1));
        }

        return names;
    }

    //==========================================================================
    void LikyuProcessor::parameterValueChanged (int, float)
    {
        /*  The lookahead is not automatable, so this comes from a control or a
            state load, as a rule on the message thread. Where it does not (LV2
            sets every parameter from run()), the latency is reported from
            there all the same, a moment later. This may be the audio thread,
            so it only leaves word that there is something to report. */
        if (juce::MessageManager::existsAndIsCurrentThread())
            updateLatency();
        else
            latencyToReport.store (true, std::memory_order_release);
    }

    void LikyuProcessor::timerCallback()
    {
        if (latencyToReport.exchange (false, std::memory_order_acquire))
            updateLatency();
    }

    void LikyuProcessor::updateLatency()
    {
        const auto choice = static_cast<int> (std::lround (valueOf (dsp::indexOf (dsp::GlobalParam::lookahead))));
        const auto samples = dsp::lookaheadSamples (choice, currentSampleRate);

        // The only call of this in the plugin (PRD, Latency). JUCE tells the host when it changes.
        setLatencySamples (samples);
    }

    //==========================================================================
    float LikyuProcessor::Reader::read() const noexcept
    {
        if (continuous != nullptr)
            return continuous->get();

        if (choice != nullptr)
            return static_cast<float> (choice->getIndex());

        if (toggle != nullptr)
            return toggle->get() ? 1.0f : 0.0f;

        return 0.0f;
    }

    void LikyuProcessor::readParameters() noexcept
    {
        for (std::size_t i = 0; i < readers.size() && i < values.size(); ++i)
            values[i] = readers[i].read();
    }

    template <typename Sample>
    void LikyuProcessor::process (juce::AudioBuffer<Sample>& buffer, bool hostBypassed)
    {
        // One realtime region for the block; the chain's nests inside it.
        const dsp::rt::ScopedRealtimeCheck realtime;

        /*  The main bus is the buffer's first channels, input and output in
            place. A sidechain, when the host has it enabled, sits after them:
            absent or disabled, it has no channels, and a Sidechain band falls
            back to Self. Flush-to-zero is the chain's own (dsp/Denormals.h). */
        const auto channels = juce::jmin (getMainBusNumInputChannels(), buffer.getNumChannels(), maxChannels);
        const auto samples = buffer.getNumSamples();
        auto* const* audio = buffer.getArrayOfWritePointers();

        std::array<const Sample*, dsp::Chain::maxSidechainChannels> sidechain {};
        int sidechainChannels = 0;

        if (const auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
        {
            const auto count = juce::jmin (bus->getNumberOfChannels(), dsp::Chain::maxSidechainChannels);

            for (int s = 0; s < count; ++s)
            {
                const auto index = getChannelIndexInProcessBlockBuffer (true, 1, s);

                if (index >= channels && index < buffer.getNumChannels())
                    sidechain[static_cast<std::size_t> (sidechainChannels++)] = buffer.getReadPointer (index);
            }
        }

        readParameters();

        if (hostBypassed)
            values[static_cast<std::size_t> (dsp::indexOf (dsp::GlobalParam::bypass))] = 1.0f;

        dispatch.apply (values, chain);

        for (int band = 0; band < dsp::numBands; ++band)
            chain.setBandChannels (band, bandMasks[static_cast<std::size_t> (band)].load (std::memory_order_relaxed));
        chain.setListen (listenBand.load (std::memory_order_relaxed));

        // The block's own, not the message thread's: an offline render does not wait for that.
        const auto lookahead = values[static_cast<std::size_t> (dsp::indexOf (dsp::GlobalParam::lookahead))];
        chain.setLookahead (dsp::lookaheadSamples (static_cast<int> (std::lround (lookahead)), currentSampleRate));

        // TEMPORARY: the transient constants of the listening pass, for every band.
        dsp::TransientTimes times;
        times.fastAttackMs = static_cast<double> (transientTimeParameters[0]->get());
        times.slowAttackMs = static_cast<double> (transientTimeParameters[1]->get());
        times.fastReleaseMs = static_cast<double> (transientTimeParameters[2]->get());
        times.slowReleaseMs = static_cast<double> (transientTimeParameters[3]->get());
        chain.setTransientTimes (times);

        /*  The key is the main input itself, undelayed: the chain reads each
            stretch of it before it delays and writes that stretch (PRD,
            Signal flow). The whole block at once, however long. */
        dsp::Key<Sample> key;
        key.self = audio;
        key.selfChannels = channels;
        key.sidechain = sidechainChannels > 0 ? sidechain.data() : nullptr;
        key.sidechainChannels = sidechainChannels;

        // The analyser's tap, while the editor shows it: the input and the sidechain as they come in.
        analyserTap.write (core::AnalyserTap::input, audio, channels, samples);
        analyserTap.write (core::AnalyserTap::sidechain, sidechain.data(), sidechainChannels, samples);

        chain.process (audio, channels, key, samples);

        // The meters, for the editor.
        core::Meters meters;
        meters.block = ++blocksPublished;
        meters.listening = chain.getListenBand();

        for (int b = 0; b < dsp::numBands; ++b)
        {
            const auto m = chain.bandMeter (b);
            auto& out = meters.bands[static_cast<std::size_t> (b)];
            out.offsetDb = static_cast<float> (m.offsetDb);
            out.frequencyHz = static_cast<float> (m.frequencyHz);
            out.confidence = static_cast<float> (m.confidence);
            out.keyFellBack = m.keyFellBack;
        }

        meterSnapshot.publish (meters);
    }

    void LikyuProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        process (buffer, false);
    }

    void LikyuProcessor::processBlock (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&)
    {
        process (buffer, false);
    }

    /*  JUCE's wrappers call these only when the plugin offers no bypass
        parameter (checked at the pin: VST3, AU, LV2 all test
        getBypassParameter() first). In VST3 and AU a host's bypass arrives as
        the `bypass` parameter; in LV2, which is offered none, it comes here.
        Either way it is the same:
        the lookahead stays in the path (PRD, Latency) and the chain
        crossfades to the delayed dry signal. */
    void LikyuProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        process (buffer, true);
    }

    void LikyuProcessor::processBlockBypassed (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&)
    {
        process (buffer, true);
    }

    //==========================================================================
    void LikyuProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        std::vector<double> current (parameters.size());

        for (std::size_t i = 0; i < current.size(); ++i)
            current[i] = valueOf (static_cast<int> (i));

        const auto text = stateChunk.write (current, getBandChannels());
        destination.replaceAll (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    void LikyuProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        if (data == nullptr || sizeInBytes <= 0 || sizeInBytes > core::StateChunk::maximumBytes)
            return;

        /*  It may come before any prepareToPlay (Bitwig) or just after the
            first (Samplitude, Live): it only sets parameters, which the next
            block reads. */
        const auto text = juce::String::fromUTF8 (static_cast<const char*> (data), sizeInBytes);
        std::vector<double> loaded;
        core::BandChannels lists;

        if (! stateChunk.read (text, loaded, lists))
            return;

        for (std::size_t i = 0; i < loaded.size() && i < parameters.size(); ++i)
            setValue (static_cast<int> (i), loaded[i]);

        // Kept as loaded, whatever the layout now: they apply once the layout is their own.
        setBandChannels (lists);
    }
}
