#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cmath>
#include <random>

#include "TestUtils.hpp"
#include "dsp/DiatonicMapper.hpp"
#include "dsp/PitchDetector.hpp"

using namespace choirsix;
using namespace choirsix::test;

namespace
{
    struct DetectionStats
    {
        std::size_t estimates = 0, voiced = 0;
        double worstCents = 0.0;
        double worstPeriodConsistency = 0.0; // |period * f / sr - 1|
    };

    DetectionStats detect (const std::vector<float>& signal, double sampleRate, double expectedHz, double skipSeconds = 0.1)
    {
        PitchDetector detector;
        detector.prepare (sampleRate);

        DetectionStats s;
        const auto skip = static_cast<std::size_t> (skipSeconds * sampleRate);
        for (std::size_t i = 0; i < signal.size(); ++i)
        {
            if (! detector.processSample (signal[i]) || i < skip)
                continue;

            const auto& e = detector.getEstimate();
            ++s.estimates;
            if (! e.voiced)
                continue;

            ++s.voiced;
            if (expectedHz > 0.0)
                s.worstCents = std::max (s.worstCents, std::abs (centsBetween (e.frequencyHz, expectedHz)));
            s.worstPeriodConsistency = std::max (s.worstPeriodConsistency, std::abs (e.periodSamples * e.frequencyHz / sampleRate - 1.0));
        }
        return s;
    }
} // namespace

TEST_CASE ("Detector: every estimate on steady tones is within 10 cents", "[detector]")
{
    const double sr = GENERATE (44100.0, 48000.0, 96000.0);
    const double freq = GENERATE (55.0, 82.41, 110.0, 196.0, 261.63, 440.0, 659.25, 1000.0);
    const auto wave = GENERATE (Wave::Sine, Wave::Saw);

    const std::array<double, 1> freqs { freq };
    const auto signal = noteSequence (freqs, 0.5, sr, wave);
    const auto s = detect (signal, sr, freq);

    INFO ((wave == Wave::Sine ? "sine " : "saw ") << freq << " Hz at " << sr << ": " << s.voiced << "/" << s.estimates
                                                  << " voiced, worst " << s.worstCents << " cents");
    REQUIRE (s.estimates > 50);
    CHECK (s.voiced == s.estimates);
    CHECK (s.worstCents <= 10.0); // note tracking only needs < 35 cents
    CHECK (s.worstPeriodConsistency < 1e-9);
}

TEST_CASE ("Detector: silence is unvoiced", "[detector]")
{
    const std::vector<float> silence (48000, 0.0f);
    const auto s = detect (silence, 48000.0, 0.0);
    REQUIRE (s.estimates > 50);
    CHECK (s.voiced == 0);
}

TEST_CASE ("Detector: white noise is (almost always) unvoiced", "[detector]")
{
    std::mt19937 rng { 42 };
    std::uniform_real_distribution<float> dist { -0.5f, 0.5f };
    std::vector<float> noise (48000);
    for (auto& v : noise)
        v = dist (rng);

    const auto s = detect (noise, 48000.0, 0.0);
    INFO (s.voiced << " of " << s.estimates << " noise frames reported as voiced");
    CHECK (static_cast<double> (s.voiced) <= 0.05 * static_cast<double> (s.estimates));
}

TEST_CASE ("Detector: follows a note change within 40 ms", "[detector]")
{
    constexpr double sr = 48000.0;
    const std::array freqs { 220.0, 329.63 };
    const auto signal = noteSequence (freqs, 0.4, sr, Wave::Saw);

    PitchDetector detector;
    detector.prepare (sr);

    const auto change = static_cast<std::size_t> (0.4 * sr);
    std::size_t firstCorrect = 0;
    for (std::size_t i = 0; i < signal.size(); ++i)
        if (detector.processSample (signal[i]) && i > change && firstCorrect == 0)
            if (const auto& e = detector.getEstimate(); e.voiced && std::abs (centsBetween (e.frequencyHz, freqs[1])) < 30.0)
                firstCorrect = i;

    REQUIRE (firstCorrect > 0);
    const double latency = static_cast<double> (firstCorrect - change) / sr;
    INFO ("note change detected after " << latency * 1000.0 << " ms");
    CHECK (latency < 0.040);
    WARN ("Detector note-change latency: " << latency * 1000.0 << " ms");
}
