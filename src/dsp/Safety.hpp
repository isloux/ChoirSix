#pragma once

// Small building blocks that keep recirculating paths (feedback, loop delay)
// stable, click-free and denormal-free. Pure C++23, no JUCE.

#include <cmath>
#include <numbers>

#include "dsp/Config.hpp"

namespace choirsix
{
    [[nodiscard]] inline float flushDenormal (float x) noexcept
    {
        return std::abs (x) < kDenormalThreshold ? 0.0f : x;
    }

    // Replaces NaN and infinity with silence, so one bad sample from a host
    // can't poison the feedback paths forever.
    [[nodiscard]] inline float sanitise (float x) noexcept
    {
        return std::isfinite (x) ? x : 0.0f;
    }

    // Smooth saturation: tanh-like (Pade approximant), unity slope at zero,
    // output always within [-1, 1]. Gain is about 1 - 8x^2/27: within 2% of
    // linear up to 0.25, 7% at 0.5.
    [[nodiscard]] constexpr float softClip (float x) noexcept
    {
        if (x >= 3.0f)
            return 1.0f;
        if (x <= -3.0f)
            return -1.0f;
        // Evaluated in double: in float, rounding near the flat top (|x| = 3)
        // gave 1.0000001 and broke monotonicity. Rounding the exact value is monotonic.
        const double xd = x;
        const double x2 = xd * xd;
        return static_cast<float> (xd * (27.0 + x2) / (27.0 + 9.0 * x2));
    }

    // First-order DC blocker (high-pass at about kDcBlockerHz).
    class DcBlocker
    {
    public:
        void prepare (double sampleRate) noexcept
        {
            r = static_cast<float> (1.0 - 2.0 * std::numbers::pi * kDcBlockerHz / sampleRate);
            reset();
        }

        void reset() noexcept { x1 = y1 = 0.0f; }

        [[nodiscard]] float process (float x) noexcept
        {
            const float y = flushDenormal (x - x1 + r * y1);
            x1 = x;
            y1 = y;
            return y;
        }

    private:
        float r = 0.9987f, x1 = 0.0f, y1 = 0.0f;
    };

    // First-order low-pass, used to damp the feedback path.
    class OnePoleLowpass
    {
    public:
        void prepare (double sampleRate, double cutoffHz) noexcept
        {
            a = static_cast<float> (1.0 - std::exp (-2.0 * std::numbers::pi * cutoffHz / sampleRate));
            reset();
        }

        void reset() noexcept { y = 0.0f; }

        [[nodiscard]] float process (float x) noexcept
        {
            y = flushDenormal (y + a * (x - y));
            return y;
        }

    private:
        float a = 1.0f, y = 0.0f;
    };

    static_assert (softClip (0.0f) == 0.0f);
    static_assert (softClip (10.0f) == 1.0f && softClip (-10.0f) == -1.0f);
    static_assert (softClip (3.0f) == 1.0f); // continuous at the knee: 3*(27+9)/(27+81) = 1
} // namespace choirsix
