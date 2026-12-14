#pragma once

// Per-voice anti-alias low-pass for upward shifts.
//
// The shifter reads its delay line `ratio` times faster than it's written, so
// input above fs / (2 * ratio) would fold back below Nyquist (an octave up at
// 48 kHz folds everything above 12 kHz). Before an upward shift, the input goes
// through an 8th-order Butterworth low-pass at kAntiAliasFraction * fs / ratio.
//
// For ratios <= 1 nothing can fold, so the filter fades to an exact bypass
// (output == input, bit for bit). Switching fades over a few milliseconds
// instead of jumping, because the filter's group delay would otherwise click.
//
// Pure C++23, no JUCE. No allocation.

#include <algorithm>
#include <array>
#include <cmath>

#include "dsp/Config.hpp"
#include "dsp/Safety.hpp"

namespace choirsix
{
    class AntiAliasFilter
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            fadeStep = static_cast<float> (1.0 / std::max (1.0, kAntiAliasFadeSeconds * sampleRate));
            cutoff = 0.0;
            design (kAntiAliasFraction * sampleRate);
            reset();
        }

        void reset() noexcept
        {
            for (auto& s : stages)
                s.z1 = s.z2 = 0.0f;
            mix = targetMix;
        }

        // Call when the shift changes (not per sample).
        void setRatio (double ratio) noexcept
        {
            if (ratio <= 1.0 + 1.0e-6)
            {
                targetMix = 0.0f; // nothing can alias: fade to an exact bypass
                return;
            }

            targetMix = 1.0f;
            const double wanted = std::max (kAntiAliasMinCutoffHz, kAntiAliasFraction * sampleRate / ratio);
            if (std::abs (wanted - cutoff) > 0.005 * cutoff)
                design (wanted);
        }

        [[nodiscard]] float process (float x) noexcept
        {
            float y = x;
            for (auto& s : stages)
                y = s.process (y);

            if (mix != targetMix)
                mix = mix < targetMix ? std::min (targetMix, mix + fadeStep) : std::max (targetMix, mix - fadeStep);

            return mix == 0.0f ? x : x + mix * (y - x);
        }

        [[nodiscard]] double getCutoffHz() const noexcept { return cutoff; }
        [[nodiscard]] bool isActive() const noexcept { return targetMix > 0.0f; }

    private:
        struct Stage // transposed direct form II biquad
        {
            float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

            [[nodiscard]] float process (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = flushDenormal (b1 * x - a1 * y + z2);
                z2 = flushDenormal (b2 * x - a2 * y);
                return y;
            }
        };

        void design (double newCutoff) noexcept
        {
            cutoff = std::min (newCutoff, 0.49 * sampleRate);

            // 8th-order Butterworth = four biquads with these Qs.
            static constexpr std::array<double, 4> qs { 0.50979558, 0.60134489, 0.89997622, 2.56291545 };
            const double w0 = 2.0 * std::numbers::pi * cutoff / sampleRate;
            const double cosw = std::cos (w0), sinw = std::sin (w0);

            for (std::size_t i = 0; i < stages.size(); ++i)
            {
                const double alpha = sinw / (2.0 * qs[i]);
                const double a0 = 1.0 + alpha;
                auto& s = stages[i];
                s.b0 = static_cast<float> ((1.0 - cosw) * 0.5 / a0);
                s.b1 = static_cast<float> ((1.0 - cosw) / a0);
                s.b2 = s.b0;
                s.a1 = static_cast<float> (-2.0 * cosw / a0);
                s.a2 = static_cast<float> ((1.0 - alpha) / a0);
            }
        }

        std::array<Stage, 4> stages {};
        double sampleRate = 48000.0, cutoff = 0.0;
        float mix = 0.0f, targetMix = 0.0f, fadeStep = 0.01f;
    };
} // namespace choirsix
