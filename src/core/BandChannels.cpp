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

#include "BandChannels.h"

#include <cmath>
#include <optional>

namespace likyu::core
{
    namespace
    {
        const juce::Identifier layoutKey { "layout" };
        const juce::Identifier channelsKey { "channels" };
        const juce::Identifier bandsKey { "bands" };

        constexpr int maxIndex = 64;

        /** A whole number from 0 to `most`, or none. Compared as a double,
            before any conversion: 4294967298 is not 2, and 1e300 is no int. */
        std::optional<int> wholeUpTo (const juce::var& v, int most)
        {
            if (! (v.isInt() || v.isInt64() || v.isDouble()))
                return std::nullopt;

            const auto d = static_cast<double> (v);

            if (! (d >= 0.0 && d <= static_cast<double> (most)) || ! juce::exactlyEqual (d, std::round (d)))
                return std::nullopt;

            return static_cast<int> (d);
        }

        std::uint64_t allOf (int channels) noexcept
        {
            return channels >= maxIndex ? ~std::uint64_t (0) : (std::uint64_t (1) << channels) - 1u;
        }
    }

    std::uint64_t effectiveMask (const BandChannels& lists, int band, const juce::String& currentLayout,
                                 int currentChannels) noexcept
    {
        if (band < 0 || band >= dsp::numBands || currentChannels <= 0
            || lists.channels != currentChannels || lists.layout != currentLayout)
            return 0;

        return lists.leftOut[static_cast<std::size_t> (band)] & allOf (currentChannels);
    }

    BandChannels withBand (const BandChannels& lists, int band, std::uint64_t leftOut,
                           const juce::String& currentLayout, int currentChannels)
    {
        BandChannels result;
        result.layout = currentLayout;
        result.channels = currentChannels;

        if (currentChannels <= 0)
            return result;

        for (int b = 0; b < dsp::numBands; ++b)
            result.leftOut[static_cast<std::size_t> (b)] = effectiveMask (lists, b, currentLayout, currentChannels);

        if (band >= 0 && band < dsp::numBands)
            result.leftOut[static_cast<std::size_t> (band)] = leftOut & allOf (currentChannels);

        if (lists.layout == currentLayout && lists.channels == currentChannels)
        {
            result.surplusBands = lists.surplusBands;
            result.unknownMembers = lists.unknownMembers;
        }

        return result;
    }

    juce::var toVar (const BandChannels& lists)
    {
        juce::Array<juce::var> bands;

        for (const auto mask : lists.leftOut)
        {
            juce::Array<juce::var> indices;

            for (int c = 0; c < maxIndex; ++c)
                if (((mask >> c) & 1u) != 0)
                    indices.add (c);

            bands.add (juce::var (indices));
        }

        bands.addArray (lists.surplusBands);

        juce::DynamicObject::Ptr object = new juce::DynamicObject();
        object->setProperty (layoutKey, lists.layout);
        object->setProperty (channelsKey, lists.channels);
        object->setProperty (bandsKey, bands);

        for (const auto& member : lists.unknownMembers)
            object->setProperty (member.name, member.value);

        return juce::var (object.get());
    }

    bool fromVar (const juce::var& v, BandChannels& lists)
    {
        if (! v.isObject())
            return false;

        const auto layout = v.getProperty (layoutKey, juce::var());
        const auto channels = wholeUpTo (v.getProperty (channelsKey, juce::var()), maxIndex);
        const auto bands = v.getProperty (bandsKey, juce::var());

        if (! layout.isString() || ! channels.has_value() || ! bands.isArray())
            return false;

        BandChannels read;
        read.layout = layout.toString();
        read.channels = *channels;

        const auto& array = *bands.getArray();

        for (int b = 0; b < dsp::numBands && b < array.size(); ++b)
        {
            const auto& indices = array.getReference (b);

            if (! indices.isArray())
                continue;

            for (const auto& index : *indices.getArray())
                if (const auto c = wholeUpTo (index, maxIndex - 1))
                    read.leftOut[static_cast<std::size_t> (b)] |= std::uint64_t (1) << *c;
        }

        for (int b = dsp::numBands; b < array.size(); ++b)
            read.surplusBands.add (array.getReference (b));

        if (const auto* object = v.getDynamicObject())
            for (const auto& member : object->getProperties())
                if (member.name != layoutKey && member.name != channelsKey && member.name != bandsKey)
                    read.unknownMembers.set (member.name, member.value);

        lists = read;
        return true;
    }
}
