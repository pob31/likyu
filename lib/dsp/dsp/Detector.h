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

#pragma once

/*
    THE DETECTOR (PRD, Detection): one TPT SVF per band per key channel,
    reading the key and never the audio between stages, and giving a POWER
    per sample, the square of the envelope, which dsp/FastLog.h turns into a
    level in dB.

    THE FILTER. Follow band: a band-pass at the band's current frequency and
    1/Q, unscaled: not the k / A of a proportional bell nor the g / sqrt(A) of
    a shelf, so the detector's bandwidth never depends on the offset it
    produces. Own: the band's dtype (band-pass, high-pass, low-pass) at its
    dfreq and dq. dsp/Band.h works out which, on the control grid.

    BAND-PASS: THE QUADRATURE ENVELOPE (PRD, corrected 2026-11-16, confirmed
    by the Phase 0 spike to 0.0001 dB). With hp = x - k v1 - v2, the high-pass
    output,

        env^2 = k^2 max(0, v1^2 - v2 hp)

    is the unity-peak band-pass magnitude of a sine at any frequency, with no
    ripple: in the TPT form LP HP = BP^2 holds exactly. With several
    components the cross terms can go negative for an instant, hence the max.

    HIGH-PASS AND LOW-PASS: A PEAK FOLLOWER on the output squared, instant
    attack, its release bounded to a few periods of the detector frequency
    (PRD): tau = followerPeriods / f, so the power falls as exp(-2 t / tau).
    Decided by the author 2026-11-20: as the PRD writes it, 4 periods, for
    high-pass and low-pass alike, to be judged by ear. A low-pass set far
    above its content ripples between the content's peaks; the band's own
    attack and release, on the offset, smooth what is left.

    PRECISION. Float, as the PRD decided for the detection path (eight lanes
    to an AVX2 register, Phase 7). States are kept by the caller,
    structure-of-arrays (dsp/Chain.h).

    Standard library only; plain arithmetic in the tick.
*/

#include "Svf.h"

#include "simd/Vec.h"

#include <algorithm>
#include <cmath>

namespace likyu::dsp
{
    /** The parameter table's choices, in order (dsp/Parameters.cpp). */
    enum class KeySource { self, sidechain };
    inline constexpr int numKeySources = 2;

    enum class DetectorFilter { follow, own };
    inline constexpr int numDetectorFilters = 2;

    enum class DetectorType { bandPass, highPass, lowPass };
    inline constexpr int numDetectorTypes = 3;

    /** The peak follower's release, in periods of the detector frequency. */
    inline constexpr double followerPeriods = 4.0;

    /** One detector's coefficients, shared by every key channel of a band. */
    struct DetectorCoefficients
    {
        DetectorType type = DetectorType::bandPass;
        float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        float k = 1.0f;
        float release = 0.0f;   // the peak follower's power factor per sample

        bool operator== (const DetectorCoefficients&) const noexcept = default;
    };

    /** For a warped frequency g = tan(pi f / fs), a damping k = 1 / Q, and
        the frequency itself in Hz for the follower's release. Computed in
        double and rounded once. */
    inline DetectorCoefficients makeDetectorCoefficients (DetectorType type, double g, double k,
                                                          double hz, double sampleRate) noexcept
    {
        const auto c = makeSvfCoefficients (g, k, 0.0, 0.0, 0.0);

        DetectorCoefficients d;
        d.type = type;
        d.a1 = static_cast<float> (c.a1);
        d.a2 = static_cast<float> (c.a2);
        d.a3 = static_cast<float> (c.a3);
        d.k = static_cast<float> (k);
        // The follower's release, for the types that have one.
        d.release = type != DetectorType::bandPass && sampleRate > 0.0 && hz > 0.0
                        ? static_cast<float> (std::exp (-2.0 * hz / (followerPeriods * sampleRate)))
                        : 0.0f;
        return d;
    }

    /** One key sample through one detector: returns its power. `output` is
        the detector's own signal (band-pass at unity peak, high-pass or
        low-pass), which Listen plays. `peak` is the follower's state, unused
        by a band-pass. */
    inline float detectorTick (float x, float& s1, float& s2, float& peak,
                               const DetectorCoefficients& c, float& output) noexcept
    {
        // The tick of dsp/Svf.h, in float; then the high-pass output and the
        // quadrature power, each product and sum that has the shape fused.
        const float v3 = x - s2;
        const float v1 = mulAdd (c.a1, s1, c.a2 * v3);
        const float v2 = mulAdd (c.a3, v3, mulAdd (c.a2, s1, s2));
        s1 = mulAdd (2.0f, v1, -s1);
        s2 = mulAdd (2.0f, v2, -s2);

        const float hp = mulAdd (-c.k, v1, x) - v2;

        switch (c.type)
        {
            case DetectorType::bandPass:
                output = c.k * v1;
                return c.k * c.k * std::max (0.0f, mulAdd (v1, v1, -(v2 * hp)));

            case DetectorType::highPass:
                output = hp;
                break;

            case DetectorType::lowPass:
                output = v2;
                break;
        }

        peak = std::max (output * output, peak * c.release);
        return peak;
    }

    /** The detectors of one key channel, the eight bands its lanes (PRD,
        Architecture: layout for speed; devplan, Phase 7): each band's
        coefficients, its type as two flags, and whether it reads this key
        channel now. A band that does not has coefficients of 0 here and its
        state is left as it was. */
    struct DetectorLanes
    {
        static constexpr int lanes = 8;

        float a1[lanes] {}, a2[lanes] {}, a3[lanes] {}, k[lanes] {}, kSquared[lanes] {}, release[lanes] {};
        std::int32_t bandPass[lanes] {}, highPass[lanes] {}, active[lanes] {};

        void set (int lane, const DetectorCoefficients& c) noexcept
        {
            a1[lane] = c.a1;
            a2[lane] = c.a2;
            a3[lane] = c.a3;
            k[lane] = c.k;
            kSquared[lane] = c.k * c.k;
            release[lane] = c.release;
            bandPass[lane] = c.type == DetectorType::bandPass ? -1 : 0;
            highPass[lane] = c.type == DetectorType::highPass ? -1 : 0;
            active[lane] = -1;
        }
    };

    /** One key channel's part in runDetectorLanes: its key, the eight bands'
        states of it, side by side (dsp/Chain.h), their coefficients, and
        where their powers go, eight a sample, the bands side by side; and
        their signals, the same way, for Listen, when `output` is not null. */
    struct DetectorSlot
    {
        const float* key = nullptr;
        float* s1 = nullptr;
        float* s2 = nullptr;
        float* peak = nullptr;
        const DetectorLanes* c = nullptr;
        float* power = nullptr;
        float* output = nullptr;
    };

    /** `n` samples of `S` key channels through the eight bands' detectors at
        once, over the register type `V` (dsp/simd/Vec.h): a lane does what
        detectorTick does for its band, operation for operation, the types
        blended where the scalar code branches. Two key channels together
        (a stereo key) are two recurrences side by side in one loop, which a
        processor runs at once; they share nothing, so the bits are each
        channel's own. */
    template <typename V = simd::F32x8, int S = 1>
    inline void runDetectorLanes (const DetectorSlot* slots, int n) noexcept
    {
        static_assert (V::lanes == DetectorLanes::lanes);
        using Mask = typename V::Mask;

        constexpr auto size = static_cast<std::size_t> (S);
        const auto two = splat<V> (2.0), zero = splat<V> (0.0);
        V a1[size], a2[size], a3[size], k[size], kSquared[size], release[size], start1[size], start2[size], startPeak[size],
          x1[size], x2[size], p[size];
        Mask bandPass[size], highPass[size], active[size];

        for (int s = 0; s < S; ++s)
        {
            const auto& c = *slots[s].c;
            a1[s] = V::load (c.a1);
            a2[s] = V::load (c.a2);
            a3[s] = V::load (c.a3);
            k[s] = V::load (c.k);
            kSquared[s] = V::load (c.kSquared);
            release[s] = V::load (c.release);
            bandPass[s] = Mask::load (c.bandPass);
            highPass[s] = Mask::load (c.highPass);
            active[s] = Mask::load (c.active);
            x1[s] = start1[s] = V::load (slots[s].s1);
            x2[s] = start2[s] = V::load (slots[s].s2);
            p[s] = startPeak[s] = V::load (slots[s].peak);
        }

        for (int i = 0; i < n; ++i)
        {
            for (int s = 0; s < S; ++s)
            {
                const auto x = splat<V> (slots[s].key[i]);
                const auto v3 = x - x2[s];
                const auto v1 = mulAdd (a1[s], x1[s], a2[s] * v3);
                const auto v2 = mulAdd (a3[s], v3, mulAdd (a2[s], x1[s], x2[s]));
                x1[s] = mulAdd (two, v1, -x1[s]);
                x2[s] = mulAdd (two, v2, -x2[s]);

                const auto hp = mulAdd (-k[s], v1, x) - v2;
                const auto followed = select (highPass[s], hp, v2);
                const auto follower = max (followed * followed, p[s] * release[s]);
                const auto quadrature = kSquared[s] * max (zero, mulAdd (v1, v1, -(v2 * hp)));

                p[s] = select (bandPass[s], p[s], follower);
                select (bandPass[s], quadrature, follower).store (slots[s].power + i * V::lanes);

                if (slots[s].output != nullptr)
                    select (bandPass[s], k[s] * v1, followed).store (slots[s].output + i * V::lanes);
            }
        }

        for (int s = 0; s < S; ++s)
        {
            select (active[s], x1[s], start1[s]).store (slots[s].s1);
            select (active[s], x2[s], start2[s]).store (slots[s].s2);
            select (active[s], p[s], startPeak[s]).store (slots[s].peak);
        }
    }

    /** One key channel: runDetectorLanes on that alone. */
    template <typename V = simd::F32x8>
    inline void runDetectorLanes (const float* key, int n, float* s1, float* s2, float* peak, const DetectorLanes& c,
                                  float* power, float* output) noexcept
    {
        const DetectorSlot slot { key, s1, s2, peak, &c, power, output };
        runDetectorLanes<V, 1> (&slot, n);
    }
}
