#pragma once

// Offline signal generation and analysis helpers for DSP tests.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

namespace choirsix::test
{
    inline constexpr double twoPi = 2.0 * std::numbers::pi;

    [[nodiscard]] inline std::vector<float> sine (double freq, double sampleRate, std::size_t n, float amp = 0.5f)
    {
        std::vector<float> out (n);
        for (std::size_t i = 0; i < n; ++i)
            out[i] = amp * static_cast<float> (std::sin (twoPi * freq * static_cast<double> (i) / sampleRate));
        return out;
    }

    // Band-limited (PolyBLEP) rising sawtooth.
    [[nodiscard]] inline std::vector<float> saw (double freq, double sampleRate, std::size_t n, float amp = 0.5f)
    {
        const double dt = freq / sampleRate;
        const auto blep = [dt] (double t)
        {
            if (t < dt)       { t /= dt;             return t + t - t * t - 1.0; }
            if (t > 1.0 - dt) { t = (t - 1.0) / dt;  return t * t + t + t + 1.0; }
            return 0.0;
        };

        std::vector<float> out (n);
        double phase = 0.0;
        for (std::size_t i = 0; i < n; ++i)
        {
            out[i] = amp * static_cast<float> (2.0 * phase - 1.0 - blep (phase));
            phase += dt;
            phase -= std::floor (phase);
        }
        return out;
    }

    enum class Wave { Sine, Saw };

    // A sequence of notes with continuous phase (like a legato line), each
    // `secondsEach` long. Saw is PolyBLEP band-limited.
    [[nodiscard]] inline std::vector<float> noteSequence (std::span<const double> freqs, double secondsEach,
                                                          double sampleRate, Wave wave, float amp = 0.5f)
    {
        const auto perNote = static_cast<std::size_t> (secondsEach * sampleRate);
        std::vector<float> out (perNote * freqs.size());
        double phase = 0.0;

        for (std::size_t n = 0; n < freqs.size(); ++n)
        {
            const double dt = freqs[n] / sampleRate;
            const auto blep = [dt] (double t)
            {
                if (t < dt)       { t /= dt;            return t + t - t * t - 1.0; }
                if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
                return 0.0;
            };

            for (std::size_t i = 0; i < perNote; ++i)
            {
                const double v = wave == Wave::Sine ? std::sin (twoPi * phase) : 2.0 * phase - 1.0 - blep (phase);
                out[n * perNote + i] = amp * static_cast<float> (v);
                phase += dt;
                phase -= std::floor (phase);
            }
        }
        return out;
    }

    // Short-term pitch, as a listener or pitch detector would hear it: YIN-style
    // cumulative-mean-normalised difference on frames of two expected periods,
    // one estimate per hop, then the median across frames.
    //
    // A long-window FFT peak is the wrong measure for granular shifters. They are
    // periodic time-varying systems whose spectrum only has lines at
    // f_in + k * (grain rate), so f_in * ratio usually falls between two lines.
    [[nodiscard]] inline std::vector<double> shortTermPitches (std::span<const float> x, double sampleRate,
                                                              double expectedHz)
    {
        const double expectedPeriod = sampleRate / expectedHz;
        const auto frame = std::max<std::size_t> (256, static_cast<std::size_t> (2.0 * expectedPeriod));
        const auto tauMax = static_cast<std::size_t> (expectedPeriod * 1.5) + 2;
        const auto tauMin = std::max<std::size_t> (2, static_cast<std::size_t> (expectedPeriod * 0.67));
        const auto hop = std::max<std::size_t> (16, static_cast<std::size_t> (expectedPeriod));

        // 4-point Hermite read at a fractional index.
        const auto at = [&x] (double pos)
        {
            const auto i = static_cast<std::size_t> (pos);
            const double t = pos - static_cast<double> (i);
            const double xm1 = x[i - 1], x0 = x[i], x1 = x[i + 1], x2 = x[i + 2];
            const double c1 = 0.5 * (x1 - xm1);
            const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
            const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
            return ((c3 * t + c2) * t + c1) * t + x0;
        };

        std::vector<double> estimates;
        std::vector<double> d (tauMax + 2, 0.0); // cumulative-mean-normalised d'(tau)

        for (std::size_t start = 0; start + frame + tauMax + 2 < x.size(); start += hop)
        {
            double running = 0.0;
            for (std::size_t tau = 1; tau <= tauMax + 1; ++tau)
            {
                double sum = 0.0;
                for (std::size_t j = 0; j < frame; ++j)
                {
                    const double diff = static_cast<double> (x[start + j]) - x[start + j + tau];
                    sum += diff * diff;
                }
                running += sum;
                d[tau] = running > 0.0 ? sum * static_cast<double> (tau) / running : 1.0;
            }

            std::size_t best = tauMin;
            for (std::size_t tau = tauMin; tau <= tauMax; ++tau)
                if (d[tau] < d[best])
                    best = tau;

            // Pick the integer lag on d' (robust against octave errors), then
            // refine it with a golden-section search on the squared difference
            // at fractional lags. Three-point parabolic fits are biased by a few
            // cents at short periods, where d(tau) isn't parabolic.
            const auto diffAt = [&] (double tau)
            {
                double sum = 0.0;
                for (std::size_t j = 0; j < frame; ++j)
                {
                    const double diff = static_cast<double> (x[start + j]) - at (static_cast<double> (start + j) + tau);
                    sum += diff * diff;
                }
                return sum;
            };

            constexpr double invPhi = 0.6180339887498949;
            double lo = static_cast<double> (best) - 1.0, hi = static_cast<double> (best) + 1.0;
            double m1 = hi - invPhi * (hi - lo), m2 = lo + invPhi * (hi - lo);
            double f1 = diffAt (m1), f2 = diffAt (m2);
            for (int it = 0; it < 40 && hi - lo > 1e-6; ++it)
            {
                if (f1 < f2) { hi = m2; m2 = m1; f2 = f1; m1 = hi - invPhi * (hi - lo); f1 = diffAt (m1); }
                else         { lo = m1; m1 = m2; f1 = f2; m2 = lo + invPhi * (hi - lo); f2 = diffAt (m2); }
            }
            estimates.push_back (sampleRate / (0.5 * (lo + hi)));
        }
        return estimates;
    }

    [[nodiscard]] inline double medianOf (std::vector<double> v)
    {
        if (v.empty())
            return 0.0;
        const auto mid = v.begin() + static_cast<std::ptrdiff_t> (v.size() / 2);
        std::ranges::nth_element (v, mid);
        return *mid;
    }

    [[nodiscard]] inline double centsBetween (double measuredHz, double expectedHz)
    {
        return 1200.0 * std::log2 (measuredHz / expectedHz);
    }

    // Amplitude of one frequency component (Goertzel, Hann window).
    [[nodiscard]] inline double toneAmplitude (std::span<const float> x, double sampleRate, double freq)
    {
        const double w = twoPi * freq / sampleRate;
        const double coeff = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0, windowSum = 0.0;
        const auto n = static_cast<double> (x.size());
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double hann = 0.5 - 0.5 * std::cos (twoPi * static_cast<double> (i) / n);
            windowSum += hann;
            const double s = hann * x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 2.0 * std::sqrt (std::max (0.0, power)) / windowSum;
    }

    [[nodiscard]] inline double rms (std::span<const float> x)
    {
        double sum = 0.0;
        for (const float v : x)
            sum += static_cast<double> (v) * v;
        return std::sqrt (sum / static_cast<double> (std::max<std::size_t> (1, x.size())));
    }
} // namespace choirsix::test
