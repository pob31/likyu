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

/*
    What the audit of 0.1.1 found in lib/dsp (docs/audits/2026-12-24-audit.md):
    a sample that is not a number, on the input and on a key; a Track band at
    the edge of its range, at rest, and held while its range moves; and the
    delay line of the other sample type.
*/

#include <doctest/doctest.h>

#include "DspTestSupport.h"

#include <dsp/Chain.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace likyu::dsp;
using namespace likyutest::dsp;

namespace
{
    constexpr double rate = 48000.0;
    constexpr double notANumber = std::numeric_limits<double>::quiet_NaN();
    constexpr double infinite = std::numeric_limits<double>::infinity();

    int notFinite (const std::vector<double>& x, std::size_t from, std::size_t to)
    {
        auto count = 0;

        for (auto n = from; n < to; ++n)
            count += std::isfinite (x[n]) ? 0 : 1;

        return count;
    }

    double centsApart (double a, double b)
    {
        return std::abs (1200.0 * std::log2 (a / b));
    }

    /** Main audio and a mono sidechain through `chain`, a control step at a
        time; the frequency of band 1 after each. */
    std::vector<double> runKeyed (Chain& chain, std::vector<double>& audio, const std::vector<double>& side)
    {
        std::vector<double> hz;
        constexpr auto step = static_cast<std::size_t> (controlStep);

        for (std::size_t n = 0; n + step <= audio.size(); n += step)
        {
            double* p = audio.data() + n;
            const double* s = side.data() + n;
            const Key<double> key { &p, 1, &s, 1 };
            chain.process (&p, 1, key, controlStep);
            hz.push_back (chain.frequencyHz (0, 0));
        }

        return hz;
    }
}

TEST_CASE ("a sample that is not finite: every band mode is finite again within a control step, whatever the width")
{
    auto confident = trackBand (BandType::bell, 700.0, 6.0, 300.0, 3000.0);
    confident.confidenceScalesGain = true;

    const std::vector<BandSettings> modes {
        band (true, BandType::bell, 1000.0, 1.0, 6.0),
        band (true, BandType::bell, 1000.0, 1.0, 0.0),
        band (true, BandType::highPass, 100.0, 0.7, 0.0),
        dynamicBand (BandType::bell, 1000.0, 1.0, 3.0, -30.0, -12.0),
        transientBand (BandType::lowShelf, 500.0, 0.7, 3.0, 100.0, -100.0, 12.0),
        envBand (BandType::bell, 6.0, 300.0, 1200.0, -50.0, 30.0, 500.0),
        trackBand (BandType::bell, 700.0, 6.0, 300.0, 3000.0),
        confident,
    };

    constexpr std::size_t length = 4800, bad = 2405;   // the sixth sample of a control step

    for (const auto value : { notANumber, infinite, -infinite, 1.0e300 })
        for (std::size_t m = 0; m < modes.size(); ++m)
            for (const auto channels : { 1, 2, 3, 4, 7, 8 })
                for (const auto linked : { true, false })
                {
                    std::vector<std::vector<double>> audio (static_cast<std::size_t> (channels),
                                                            tone<double> (static_cast<int> (length), 1000.0, 0.25, rate));
                    audio.back()[bad] = value;

                    // The gain moves afterwards: a bell at 0 dB would hide a bad state until then.
                    const auto settings = modes[m];
                    auto moved = settings;
                    moved.gainDb = 9.0;

                    const std::vector<Event> events {
                        { 0, [&] (Chain& c) { c.setBand (0, settings); c.setBand (1, modes[0]); c.setChain ({ false, 0.0, linked }); } },
                        { 3200, [&] (Chain& c) { c.setBand (0, moved); } },
                    };

                    const auto out = render (rate, audio, events, fixedBlocks (64));

                    INFO ("value " << value << ", mode " << m << ", " << channels << " channels, linked " << linked);

                    for (const auto& channel : out)
                    {
                        REQUIRE (notFinite (channel, 0, bad) == 0);
                        REQUIRE (notFinite (channel, 2416, length) == 0);
                    }
                }
}

TEST_CASE ("a key sample that is not finite: a Track band locks again, and never puts it on clean audio")
{
    constexpr int length = 48000;
    constexpr std::size_t bad = 24005;

    // 1e25 is finite, and its square is not, as a float.
    for (const auto value : { notANumber, infinite, 1.0e25, 1.0e300 })
        for (const auto bands : { 1, 2, 3, 8 })
            for (const auto threshold : { 0.0, 30.0 })
            {
                Chain chain;
                chain.prepare (rate, 1);

                for (int b = 0; b < bands; ++b)
                {
                    // Band 1 has the sine; the others wait elsewhere for a component that never comes,
                    // high enough that what 1e25 leaves ringing in them is gone in half a second.
                    auto s = b == 0 ? trackBand (BandType::bell, 800.0, 6.0, 500.0, 2000.0)
                                    : trackBand (BandType::bell, 3000.0 + 500.0 * b, 6.0, 2900.0 + 500.0 * b, 3100.0 + 500.0 * b);
                    s.key = KeySource::sidechain;
                    s.confidencePercent = threshold;
                    chain.setBand (b, s);
                }

                auto audio = noise<double> (length, 3, 0.25);
                auto side = tone<double> (length, 1000.0, 0.5, rate);
                side[bad] = value;
                const auto hz = runKeyed (chain, audio, side);

                INFO ("value " << value << ", " << bands << " Track bands, threshold " << threshold << " %: "
                               << hz[bad / 16 - 1] << " Hz before, " << hz.back() << " Hz half a second after");
                CHECK (centsApart (hz[bad / 16 - 1], 1000.0) < 20.0);
                CHECK (centsApart (hz.back(), 1000.0) < 20.0);
                CHECK (notFinite (audio, 0, audio.size()) == 0);
            }
}

TEST_CASE ("track: a component between the last third octave and the end of the range is locked, at any threshold")
{
    // Each in a region of the seeding bank whose centre is outside the range.
    struct Case { double hz, low, high; };

    for (const auto& c : { Case { 5850.0, 1500.0, 6000.0 }, Case { 2300.0, 600.0, 2400.0 }, Case { 1150.0, 1130.0, 4000.0 } })
        for (const auto threshold : { 30.0, 60.0, 80.0 })
            for (const auto speed : { 5.0, 20.0, 50.0 })
            {
                Chain chain;
                chain.prepare (rate, 1);
                auto s = trackBand (BandType::bell, 0.5 * (c.low + c.high), 6.0, c.low, c.high, speed);
                s.confidencePercent = threshold;
                chain.setBand (0, s);

                auto key = tone<double> (72000, c.hz, 0.5, rate);
                const auto quiet = noise<double> (72000, 5, 0.005);

                for (std::size_t n = 0; n < key.size(); ++n)
                    key[n] += quiet[n];

                double* p = key.data();
                chain.process (&p, 1, 72000);

                INFO (c.hz << " Hz in " << c.low << " to " << c.high << ", threshold " << threshold << " %, Speed " << speed
                           << " ms: " << chain.frequencyHz (0, 0) << " Hz");
                CHECK (centsApart (chain.frequencyHz (0, 0), c.hz) < 20.0);
            }
}

TEST_CASE ("track: something quieter outside the range does not hold a tracker against its end")
{
    Chain chain;
    chain.prepare (rate, 1);
    chain.setBand (0, trackBand (BandType::bell, 5900.0, 6.0, 1500.0, 6000.0));

    auto key = tone<double> (72000, 6500.0, 0.05, rate);
    const auto inside = tone<double> (72000, 2000.0, 0.5, rate);

    for (std::size_t n = 0; n < key.size(); ++n)
        key[n] += inside[n];

    double* p = key.data();
    chain.process (&p, 1, 72000);
    INFO (chain.frequencyHz (0, 0) << " Hz");
    CHECK (centsApart (chain.frequencyHz (0, 0), 2000.0) < 20.0);
}

TEST_CASE ("track, at rest: the band follows its Frequency, and a Low that passes it, as a Fixed band follows its own")
{
    Chain tracking, fixed;
    tracking.prepare (rate, 1);
    fixed.prepare (rate, 1);

    const auto set = [&] (double hz)
    {
        tracking.setBand (0, trackBand (BandType::bell, hz, 6.0, 20.0, 20000.0));
        fixed.setBand (0, band (true, BandType::bell, hz, 2.0, 6.0));
    };

    set (500.0);
    std::vector<double> silence (16, 0.0);
    double* p = silence.data();

    for (int step = 0; step < 400; ++step)
    {
        if (step == 100)
            set (5000.0);

        if (step == 250)
            set (300.0);

        tracking.process (&p, 1, controlStep);
        fixed.process (&p, 1, controlStep);
        REQUIRE (centsApart (tracking.appliedFrequencyHz (0, 0), fixed.appliedFrequencyHz (0, 0)) < 1.0e-6);
    }

    // Low raised past the rest: up, and never back.
    tracking.setBand (0, trackBand (BandType::bell, 300.0, 6.0, 1000.0, 20000.0));
    auto last = tracking.appliedFrequencyHz (0, 0);

    for (int step = 0; step < 400; ++step)
    {
        tracking.process (&p, 1, controlStep);
        REQUIRE (tracking.appliedFrequencyHz (0, 0) >= last - 1.0e-9);
        last = tracking.appliedFrequencyHz (0, 0);
    }

    CHECK (centsApart (last, 1000.0) < 1.0e-6);
}

TEST_CASE ("track, held: a range that moves away takes the band with it, without a jump")
{
    Chain chain;
    chain.prepare (rate, 1);
    auto s = trackBand (BandType::bell, 700.0, 6.0, 500.0, 2000.0);
    s.holdMs = 2000.0;
    chain.setBand (0, s);

    auto key = tone<double> (48000, 900.0, 0.5, rate);
    double* p = key.data();
    chain.process (&p, 1, 48000);
    REQUIRE (centsApart (chain.frequencyHz (0, 0), 900.0) < 20.0);

    std::vector<double> silence (4800, 0.0);
    p = silence.data();
    chain.process (&p, 1, 4800);

    s.lowHz = 1500.0;
    s.highHz = 4000.0;
    s.frequency = 3000.0;
    chain.setBand (0, s);

    auto last = chain.frequencyHz (0, 0), largest = 0.0;

    for (int step = 0; step < 1500; ++step)     // half a second, a quarter of the Hold
    {
        std::vector<double> quiet (16, 0.0);
        p = quiet.data();
        chain.process (&p, 1, controlStep);
        largest = std::max (largest, centsApart (chain.frequencyHz (0, 0), last));
        last = chain.frequencyHz (0, 0);
    }

    INFO (last << " Hz, at most " << largest << " cents in a step");
    CHECK (centsApart (last, 1500.0) < 1.0);     // at Low, and still held: the rest is 3000 Hz
    CHECK (largest < 100.0);
}

TEST_CASE ("lookahead: a change of sample type plays nothing of what the other type's line held")
{
    Chain chain;
    chain.prepare (rate, 1);
    chain.setLookahead (144);

    std::vector<double> loud (512, 0.5), silentDouble (512, 0.0);
    double* d = loud.data();
    chain.process (&d, 1, 512);

    for (int block = 0; block < 10; ++block)
    {
        std::vector<float> silentFloat (512, 0.0f);
        float* f = silentFloat.data();
        chain.process (&f, 1, 512);
    }

    d = silentDouble.data();
    chain.process (&d, 1, 512);

    for (const auto x : silentDouble)
        REQUIRE (x == 0.0);
}
