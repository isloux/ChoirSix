#pragma once

// Real-time monophonic pitch detector (YIN).
//
// The input is low-passed (4th-order Butterworth) and decimated to about
// kDetectorTargetRate. Every kDetectorHopSeconds, YIN runs on the last
// (one longest period + longest lag) decimated samples. The analysis costs
// about 60k multiply-adds per estimate, roughly 12 M/s.
//
// Pure C++23, no JUCE. No allocation after prepare().

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "dsp/Config.hpp"

namespace choirsix
{
    struct PitchEstimate
    {
        bool voiced = false;
        double frequencyHz = 0.0;
        double periodSamples = 0.0; // at the full (host) sample rate
        double aperiodicity = 1.0;  // YIN d' at the chosen lag: 0 = perfectly periodic
    };

    class PitchDetector
    {
    public:
        static constexpr double kYinThreshold = 0.15;
        static constexpr double kSilenceRms = 1.0e-3; // -60 dBFS

        // Allocates. Call from prepareToPlay.
        void prepare (double sampleRate)
        {
            hostRate = sampleRate;
            decimation = std::max (1, static_cast<int> (std::lround (sampleRate / kDetectorTargetRate)));
            decimatedRate = sampleRate / decimation;

            tauMax = static_cast<std::size_t> (std::ceil (decimatedRate / kMinDetectHz));
            tauMin = std::max<std::size_t> (2, static_cast<std::size_t> (std::floor (decimatedRate / kMaxDetectHz)));
            window = tauMax;
            hop = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (kDetectorHopSeconds * decimatedRate)));
            historyLength = window + tauMax + 2;

            history.assign (2 * historyLength, 0.0f);
            diff.assign (tauMax + 2, 0.0);
            cmnd.assign (tauMax + 2, 1.0);

            const double cutoff = std::min (0.3 * decimatedRate, 0.45 * sampleRate);
            lowpass[0].design (cutoff, sampleRate, 0.54119610);
            lowpass[1].design (cutoff, sampleRate, 1.30656296);

            reset();
        }

        void reset() noexcept
        {
            std::ranges::fill (history, 0.0f);
            for (auto& f : lowpass)
                f.reset();
            writeIndex = 0;
            filled = 0;
            decimationCount = 0;
            hopCount = 0;
            estimate = {};
        }

        // Returns true when this sample completed a new estimate.
        bool processSample (float input) noexcept
        {
            const double filtered = lowpass[1].process (lowpass[0].process (input));

            if (++decimationCount < decimation)
                return false;
            decimationCount = 0;

            const auto y = static_cast<float> (filtered);
            history[writeIndex] = y;
            history[writeIndex + historyLength] = y;
            writeIndex = (writeIndex + 1) % historyLength;
            filled = std::min (filled + 1, historyLength);

            if (++hopCount < hop || filled < historyLength)
                return false;
            hopCount = 0;

            analyse (&history[writeIndex]); // contiguous, oldest first
            return true;
        }

        [[nodiscard]] const PitchEstimate& getEstimate() const noexcept { return estimate; }
        [[nodiscard]] int getDecimation() const noexcept { return decimation; }

    private:
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

            void design (double cutoff, double sampleRate, double q) noexcept
            {
                const double w0 = 2.0 * std::numbers::pi * cutoff / sampleRate;
                const double alpha = std::sin (w0) / (2.0 * q);
                const double cosw = std::cos (w0);
                const double a0 = 1.0 + alpha;
                b0 = (1.0 - cosw) * 0.5 / a0;
                b1 = (1.0 - cosw) / a0;
                b2 = b0;
                a1 = -2.0 * cosw / a0;
                a2 = (1.0 - alpha) / a0;
            }

            void reset() noexcept { z1 = z2 = 0.0; }

            double process (double x) noexcept // transposed direct form II
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        // `history` is oldest first. The difference function compares the newest
        // `window` samples with the ones tau earlier, so a new note is picked up
        // after about one window plus one period, not after the whole history.
        void analyse (const float* oldestFirst) noexcept
        {
            const float* x = oldestFirst + (historyLength - window); // newest `window` samples

            double energy = 0.0;
            for (std::size_t j = 0; j < window; ++j)
                energy += static_cast<double> (x[j]) * x[j];

            if (energy < kSilenceRms * kSilenceRms * static_cast<double> (window))
            {
                estimate = {};
                return;
            }

            // Squared difference at one lag. Four independent float lanes let the
            // compiler vectorise (a single double accumulator is a serial chain).
            const auto differenceAt = [x, this] (std::size_t tau) noexcept
            {
                const float* lagged = x - static_cast<std::ptrdiff_t> (tau);
                float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
                std::size_t j = 0;
                for (; j + 4 <= window; j += 4)
                {
                    const float d0 = x[j] - lagged[j], d1 = x[j + 1] - lagged[j + 1];
                    const float d2 = x[j + 2] - lagged[j + 2], d3 = x[j + 3] - lagged[j + 3];
                    s0 += d0 * d0;
                    s1 += d1 * d1;
                    s2 += d2 * d2;
                    s3 += d3 * d3;
                }
                for (; j < window; ++j)
                {
                    const float d = x[j] - lagged[j];
                    s0 += d * d;
                }
                return static_cast<double> ((s0 + s1) + (s2 + s3));
            };

            // YIN takes the first dip under the threshold, walked down to its local
            // minimum. The cumulative mean only needs shorter lags, so lags are
            // computed in order and the search stops once that minimum is passed.
            // For mid and high notes this skips most of the work.
            double running = 0.0;
            std::size_t dipStart = 0, best = 0;
            for (std::size_t tau = 1; tau <= tauMax + 1; ++tau)
            {
                const double sum = differenceAt (tau);
                diff[tau] = sum;
                running += sum;
                cmnd[tau] = running > 0.0 ? sum * static_cast<double> (tau) / running : 1.0;

                if (dipStart == 0)
                {
                    if (tau >= tauMin && tau <= tauMax && cmnd[tau] < kYinThreshold)
                        dipStart = tau;
                }
                else if (cmnd[tau] >= cmnd[tau - 1] || tau > tauMax)
                {
                    best = tau - 1; // diff[best + 1] is computed, for the interpolation below
                    break;
                }
            }
            if (dipStart != 0 && best == 0)
                best = dipStart; // (only if the loop ended exactly at the dip)

            if (best == 0)
            {
                estimate = {};
                return;
            }

            // Parabolic refinement on the raw difference function.
            const double a = diff[best - 1], b = diff[best], c = diff[best + 1];
            const double denom = a - 2.0 * b + c;
            const double shift = denom > 0.0 ? std::clamp (0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
            const double periodDecimated = static_cast<double> (best) + shift;

            estimate.voiced = true;
            estimate.periodSamples = periodDecimated * decimation;
            estimate.frequencyHz = hostRate / estimate.periodSamples;
            estimate.aperiodicity = cmnd[best];
        }

        double hostRate = 48000.0, decimatedRate = 12000.0;
        int decimation = 4, decimationCount = 0;
        std::size_t tauMin = 10, tauMax = 240, window = 240, hop = 60, historyLength = 482;
        std::size_t writeIndex = 0, filled = 0, hopCount = 0;

        std::vector<float> history;
        std::vector<double> diff, cmnd;
        Biquad lowpass[2];
        PitchEstimate estimate;
    };
} // namespace choirsix
