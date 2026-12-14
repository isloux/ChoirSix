// Hidden benchmarks (not run by ctest): choirsix_tests "[.bench]"
// Each reports the share of one CPU core needed for real-time at 48 kHz.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstdio>

#include "TestUtils.hpp"
#include "dsp/HarmonizerEngine.hpp"

using namespace choirsix;
using namespace choirsix::test;

namespace
{
    constexpr double kSr = 48000.0;
    constexpr double kSeconds = 20.0;

    const std::vector<float>& benchInput()
    {
        static const auto input = []
        {
            const std::array<double, 4> freqs { 196.0, 220.0, 246.94, 261.63 };
            return noteSequence (freqs, kSeconds / 4.0, kSr, Wave::Saw);
        }();
        return input;
    }

    template <typename Fn>
    double percentOfCore (Fn&& processAll)
    {
        // Best of 3 runs, to reduce noise from other processes.
        double best = 1e9;
        for (int run = 0; run < 3; ++run)
        {
            const auto t0 = std::chrono::steady_clock::now();
            processAll();
            best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
        }
        return 100.0 * best / kSeconds;
    }

    double engineCost (int voices, bool delays, bool feedback)
    {
        const auto& input = benchInput();
        HarmonizerEngine engine;
        engine.prepare (kSr);
        constexpr std::array<int, kNumVoices> steps { 2, 4, -3, 7, -7, 5 };
        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            engine.setVoiceInterval (v, steps[v]);
            engine.setVoiceMute (v, static_cast<int> (v) >= voices);
            engine.setVoiceDelaySeconds (v, delays ? 0.1 * static_cast<double> (v + 1) : 0.0);
            engine.setVoicePan (v, -1.0f + 0.4f * static_cast<float> (v));
        }
        if (feedback)
        {
            engine.setFeedback (0.5f);
            engine.setLoopFeedback (0.5f);
            engine.setLoopDelaySeconds (0.5);
        }

        std::vector<float> outL (input.size()), outR (input.size());
        constexpr std::size_t block = 128;
        return percentOfCore ([&]
        {
            for (std::size_t s = 0; s < input.size(); s += block)
                engine.process (input.data() + s, outL.data() + s, outR.data() + s, std::min (block, input.size() - s));
        });
    }
} // namespace

TEST_CASE ("Benchmark: engine with all voices enabled", "[.bench]")
{
    WARN (kNumVoices << " voices + detector at 48 kHz: " << engineCost (6, true, false) << "% of one core");
}

TEST_CASE ("Benchmark: cost breakdown", "[.bench]")
{
    const auto& input = benchInput();

    PitchDetector detector;
    detector.prepare (kSr);
    const double detectorCost = percentOfCore ([&] { for (const float x : input) (void) detector.processSample (x); });

    // Worst case for the detector: a low note needs the longest lags (no early stop).
    const auto low = saw (55.0, kSr, input.size());
    PitchDetector lowDetector;
    lowDetector.prepare (kSr);
    const double lowDetectorCost = percentOfCore ([&] { for (const float x : low) (void) lowDetector.processSample (x); });

    PitchShifter shifter;
    shifter.prepare (kSr);
    shifter.setSemitones (4.0);
    shifter.setPeriodHint (kSr / 220.0);
    std::vector<float> out (input.size());
    const double shifterCost = percentOfCore ([&] { shifter.process (input.data(), out.data(), input.size()); });

    std::printf ("\n  Cost at 48 kHz (%% of one core)\n");
    std::printf ("  detector alone ................ %6.3f\n", detectorCost);
    std::printf ("  detector, 55 Hz (worst case) .. %6.3f\n", lowDetectorCost);
    std::printf ("  one shifter (+4 st) ........... %6.3f\n", shifterCost);
    std::printf ("  engine, 0 voices .............. %6.3f\n", engineCost (0, false, false));
    std::printf ("  engine, 1 voice ............... %6.3f\n", engineCost (1, false, false));
    std::printf ("  engine, 6 voices .............. %6.3f\n", engineCost (6, false, false));
    std::printf ("  engine, 6 voices + delays ..... %6.3f\n", engineCost (6, true, false));
    std::printf ("  engine, 6 voices + all fb ..... %6.3f\n", engineCost (6, true, true));
}
