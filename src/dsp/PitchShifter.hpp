#pragma once

// Pitch-synchronous delay-line pitch shifter (phase 5).
//
// One read head sweeps through a circular delay line at the shifted rate. Its
// delay shrinks when shifting up and grows when shifting down. Before it runs
// out of range, a second head starts one splice jump J away and a short
// crossfade hands over to it.
//
// The phase 1 shifter used a fixed jump, so the two heads were generally out
// of phase. Their sum then had a phase that slid during each crossfade, which
// you hear as warble on pure tones, plus level dips. Here, when the input is
// pitched:
//   1. J is a whole number of input periods (k * T, close to kGrainSeconds).
//   2. J is refined by matching the waveform (least squared difference) at
//      the actual read position. This absorbs detector error and pitch drift.
// The two heads then read near-identical waveforms, so the crossfade is
// seamless and there's no amplitude dip. Without a period hint (unpitched
// input), it falls back to the nominal jump.
//
// Pure C++23, no JUCE. No allocation after prepare().

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "dsp/Config.hpp"

namespace choirsix
{
    class PitchShifter
    {
    public:
        // Smallest read delay, so the 4-point interpolator never reads ahead of the write head.
        static constexpr double kMinDelaySamples = 3.0;

        // Allocates. Call from prepareToPlay, never from the audio thread.
        void prepare (double sampleRate)
        {
            nominalJump = kGrainSeconds * sampleRate;
            maxJump = kMaxSpliceSeconds * sampleRate;
            maxDelay = kMinDelaySamples + 1.5 * maxJump + 2.0;
            smoothingCoeff = 1.0 - std::exp (-1.0 / (kRatioSmoothingSeconds * sampleRate));

            const auto needed = static_cast<std::size_t> (std::ceil (maxDelay)) + kMaxMatchLength + 8;
            buffer.assign (std::bit_ceil (needed), 0.0f);
            mask = buffer.size() - 1;

            reset();
        }

        void reset() noexcept
        {
            std::ranges::fill (buffer, 0.0f);
            writePos = 0;
            activeDelay = getNominalDelaySamples();
            fadingDelay = activeDelay;
            fadeLength = 0.0;
            fadePos = 0.0;
            ratio = targetRatio;
        }

        void setSemitones (double semitones) noexcept { targetRatio = std::exp2 (semitones / 12.0); }
        void setRatio (double newRatio) noexcept { targetRatio = newRatio; }

        // Input period in samples, from the pitch detector. Use 0 for unpitched input.
        void setPeriodHint (double periodSamples) noexcept { period = periodSamples; }

        [[nodiscard]] double getRatio() const noexcept { return ratio; }

        // Starting delay, and the exact delay at unity ratio.
        [[nodiscard]] double getNominalDelaySamples() const noexcept
        {
            return kMinDelaySamples + std::round (0.75 * nominalJump);
        }

        [[nodiscard]] float processSample (float input) noexcept
        {
            buffer[writePos] = input;

            ratio += (targetRatio - ratio) * smoothingCoeff;
            const double rate = 1.0 - ratio; // change in delay per sample

            activeDelay = std::clamp (activeDelay + rate, kMinDelaySamples, maxDelay);

            double out;
            if (fadeLength > 0.0)
            {
                fadingDelay = std::clamp (fadingDelay + rate, kMinDelaySamples, maxDelay);

                const double g = (fadePos + 1.0) / (fadeLength + 1.0);
                // Smoothstep: within 1% of a raised cosine, also sums to 1 with
                // its complement, and avoids a cos() call on every crossfade sample.
                const double gIn = g * g * (3.0 - 2.0 * g);
                out = gIn * read (activeDelay) + (1.0 - gIn) * read (fadingDelay);

                if (++fadePos >= fadeLength)
                    fadeLength = 0.0;
            }
            else
            {
                out = read (activeDelay);
                maybeSplice (rate);
            }

            writePos = (writePos + 1) & mask;
            return static_cast<float> (out);
        }

        void process (const float* input, float* output, std::size_t numSamples) noexcept
        {
            for (std::size_t i = 0; i < numSamples; ++i)
                output[i] = processSample (input[i]);
        }

    private:
        static constexpr std::size_t kMaxMatchLength = 256;

        [[nodiscard]] double estimatedJump() const noexcept
        {
            if (period <= 0.0)
                return nominalJump;
            const double k = std::max (1.0, std::round (nominalJump / period));
            return std::min (k * period, maxJump);
        }

        void maybeSplice (double rate) noexcept
        {
            if (std::abs (rate) < 1.0e-9)
                return; // unity ratio: a plain delay, never splice

            const double jump = estimatedJump();
            const double fade = std::clamp (0.5 * jump / std::abs (rate), 16.0, 0.5 * jump);

            // Shifting up, the delay shrinks: hand over before the fade would hit
            // the minimum. Shifting down, it grows: hand over once a full jump back
            // still stays above the minimum. Both keep delays within [min, min + 1.5 * jump].
            const bool shiftingUp = rate < 0.0;
            const bool due = shiftingUp ? activeDelay + rate * fade <= kMinDelaySamples
                                        : activeDelay >= kMinDelaySamples + jump;
            if (! due)
                return;

            const double refined = refineJump (jump, shiftingUp);

            fadingDelay = activeDelay;
            activeDelay = std::clamp (shiftingUp ? activeDelay + refined : activeDelay - refined, kMinDelaySamples, maxDelay);
            fadeLength = std::round (fade);
            fadePos = 0.0;
        }

        // Search lags around the estimated jump for the best waveform match
        // between the current read position and the candidate one.
        [[nodiscard]] double refineJump (double estimate, bool shiftingUp) const noexcept
        {
            if (period <= 0.0)
                return estimate;

            const auto radius = static_cast<int> (std::clamp (std::ceil (0.01 * estimate) + 2.0, 2.0, std::floor (0.5 * period)));
            const auto length = static_cast<std::size_t> (std::clamp (2.0 * period, 64.0, static_cast<double> (kMaxMatchLength)));
            const auto centre = static_cast<int> (std::lround (estimate));
            const auto base = static_cast<std::int64_t> (writePos) - static_cast<std::int64_t> (std::floor (activeDelay));

            const auto cost = [&] (int lag)
            {
                const std::int64_t other = shiftingUp ? base - lag : base + lag;
                double sum = 0.0;
                for (std::size_t m = 0; m < length; ++m)
                {
                    const auto o = static_cast<std::int64_t> (m);
                    const double d = static_cast<double> (buffer[static_cast<std::size_t> (base - o) & mask])
                                   - buffer[static_cast<std::size_t> (other - o) & mask];
                    sum += d * d;
                }
                return sum;
            };

            // Keep candidates inside the valid delay range.
            const double floorDelay = std::floor (activeDelay);
            const int lo = std::max (centre - radius, 1);
            const int hi = shiftingUp ? std::min (centre + radius, static_cast<int> (maxDelay - floorDelay))
                                      : std::min (centre + radius, static_cast<int> (floorDelay - kMinDelaySamples));
            if (hi - lo < 2)
                return estimate;

            int best = std::clamp (centre, lo + 1, hi - 1);
            double bestCost = cost (best);
            for (int lag = lo + 1; lag <= hi - 1; ++lag)
                if (const double c = cost (lag); c < bestCost)
                {
                    bestCost = c;
                    best = lag;
                }

            const double a = cost (best - 1), c = cost (best + 1);
            const double denom = a - 2.0 * bestCost + c;
            const double frac = denom > 0.0 ? std::clamp (0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
            return static_cast<double> (best) + frac;
        }

        // 4-point, 3rd-order Hermite interpolated read at (writePos - delay).
        [[nodiscard]] double read (double delay) const noexcept
        {
            const double pos = static_cast<double> (writePos) - delay;
            const double base = std::floor (pos);
            const double t = pos - base;
            const auto i = static_cast<std::int64_t> (base);

            const auto at = [this, i] (std::int64_t offset) noexcept
            { return static_cast<double> (buffer[static_cast<std::size_t> (i + offset) & mask]); };

            const double xm1 = at (-1), x0 = at (0), x1 = at (1), x2 = at (2);
            const double c1 = 0.5 * (x1 - xm1);
            const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
            const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
            return ((c3 * t + c2) * t + c1) * t + x0;
        }

        std::vector<float> buffer;
        std::size_t mask = 0;
        std::size_t writePos = 0;

        double nominalJump = 1440.0, maxJump = 2112.0, maxDelay = 3200.0;
        double smoothingCoeff = 1.0;
        double ratio = 1.0, targetRatio = 1.0;
        double period = 0.0;

        double activeDelay = 0.0, fadingDelay = 0.0;
        double fadeLength = 0.0, fadePos = 0.0;
    };
} // namespace choirsix
