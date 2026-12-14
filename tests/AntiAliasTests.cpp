#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

#include "TestUtils.hpp"
#include "dsp/HarmonizerEngine.hpp"

using namespace choirsix;
using namespace choirsix::test;

// Shifting up reads the input faster: content above fs / (2 * ratio) would fold
// back below Nyquist. Each voice low-passes its input first when shifting up.

namespace
{
    constexpr double kSr = 48000.0;

    // Input amplitude 0.5. Returns the output amplitude at `measureHz` (left
    // channel; centre pan, so -3 dB is the clean level).
    double renderOctaveUp (double inputHz, double measureHz, int steps = 7)
    {
        HarmonizerEngine engine;
        engine.prepare (kSr);
        engine.setVoiceInterval (0, steps); // in C major, unpitched input -> shift from C
        engine.setVoiceMute (0, false);

        const auto input = sine (inputHz, kSr, static_cast<std::size_t> (kSr));
        std::vector<float> left (input.size()), right (input.size());
        engine.process (input.data(), left.data(), right.data(), input.size());

        const std::span<const float> settled { left.begin() + 8192, left.end() };
        return toneAmplitude (settled, kSr, measureHz);
    }

    double db (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1e-12)); }
} // namespace

TEST_CASE ("Anti-alias: an 18 kHz tone shifted up an octave doesn't fold back to 12 kHz", "[engine][antialias]")
{
    // 18 kHz x 2 = 36 kHz, which would alias to 48 - 36 = 12 kHz.
    const double alias = renderOctaveUp (18000.0, 12000.0);
    const double clean = 0.5 * std::sqrt (0.5);

    INFO ("alias at 12 kHz: " << db (alias / clean) << " dB relative to a clean voice");
    CHECK (db (alias / clean) < -30.0);
}

TEST_CASE ("Anti-alias: content that fits after shifting is untouched", "[engine][antialias]")
{
    const double inputHz = GENERATE (1000.0, 3000.0, 6000.0, 9000.0);

    // 9 kHz -> 18 kHz: still below the 0.45 * fs output limit.
    const double out = renderOctaveUp (inputHz, 2.0 * inputHz);
    const double clean = 0.5 * std::sqrt (0.5);

    INFO (inputHz << " Hz -> " << 2.0 * inputHz << " Hz: " << db (out / clean) << " dB");
    CHECK (std::abs (db (out / clean)) < 1.0);
}

TEST_CASE ("Anti-alias: two octaves up filters lower (cutoff follows the ratio)", "[engine][antialias]")
{
    // x4: 8 kHz -> 32 kHz would alias to 16 kHz.
    const double alias = renderOctaveUp (8000.0, 16000.0, 14);
    INFO ("alias: " << db (alias / (0.5 * std::sqrt (0.5))) << " dB");
    CHECK (db (alias / (0.5 * std::sqrt (0.5))) < -25.0);

    // 2 kHz -> 8 kHz passes.
    const double pass = renderOctaveUp (2000.0, 8000.0, 14);
    CHECK (std::abs (db (pass / (0.5 * std::sqrt (0.5)))) < 1.0);
}
