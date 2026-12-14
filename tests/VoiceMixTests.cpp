#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

#include "TestUtils.hpp"
#include "dsp/DelayLine.hpp"
#include "dsp/HarmonizerEngine.hpp"
#include "dsp/TempoSync.hpp"

using namespace choirsix;
using namespace choirsix::test;

namespace
{
    constexpr double kSr = 48000.0;

    struct Stereo
    {
        std::vector<float> left, right;
    };

    Stereo run (HarmonizerEngine& engine, const std::vector<float>& input, std::size_t block = 256)
    {
        Stereo out { std::vector<float> (input.size()), std::vector<float> (input.size()) };
        for (std::size_t s = 0; s < input.size(); s += block)
        {
            const auto n = std::min (block, input.size() - s);
            engine.process (input.data() + s, out.left.data() + s, out.right.data() + s, n);
        }
        return out;
    }

    // One audible voice at unity (interval 0): the engine is then an exact delay.
    HarmonizerEngine& singleUnityVoice (HarmonizerEngine& engine)
    {
        engine.prepare (kSr);
        engine.setVoiceInterval (0, 0);
        engine.setVoiceMute (0, false);
        return engine;
    }

    std::size_t firstNonZero (const std::vector<float>& x)
    {
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i] != 0.0f)
                return i;
        return x.size();
    }

    double maxStep (std::span<const float> x)
    {
        double m = 0.0;
        for (std::size_t i = 1; i < x.size(); ++i)
            m = std::max (m, std::abs (static_cast<double> (x[i]) - x[i - 1]));
        return m;
    }
} // namespace

// ---------------------------------------------------------------------------
// Tempo sync
// ---------------------------------------------------------------------------

TEST_CASE ("Tempo sync: division lengths", "[tempo]")
{
    auto index = [] (std::string_view name)
    {
        for (std::size_t i = 0; i < kNoteDivisions.size(); ++i)
            if (kNoteDivisions[i].name == name)
                return i;
        FAIL ("unknown division " << name);
        return std::size_t {};
    };

    CHECK (divisionSeconds (index ("1/4"), 120.0) == Catch::Approx (0.5));
    CHECK (divisionSeconds (index ("1/8"), 120.0) == Catch::Approx (0.25));
    CHECK (divisionSeconds (index ("1/8D"), 120.0) == Catch::Approx (0.375));
    CHECK (divisionSeconds (index ("1/16T"), 120.0) == Catch::Approx (1.0 / 12.0));
    CHECK (divisionSeconds (index ("1/1"), 120.0) == Catch::Approx (2.0));
    CHECK (divisionSeconds (index ("1/1"), 60.0) == Catch::Approx (kMaxVoiceDelaySeconds)); // clamped
}

// ---------------------------------------------------------------------------
// Delay line
// ---------------------------------------------------------------------------

TEST_CASE ("Delay line: exact whole-sample delay", "[delay]")
{
    const std::size_t delay = GENERATE (0u, 1u, 480u, 115200u);

    DelayLine line;
    line.prepare (kSr);
    line.setDelaySamples (delay);
    line.reset();

    for (std::size_t i = 0; i <= delay + 10; ++i)
    {
        const float y = line.processSample (i == 0 ? 1.0f : 0.0f);
        REQUIRE (y == (i == delay ? 1.0f : 0.0f));
    }
}

TEST_CASE ("Delay line: reset silences old audio at every tap, including later longer ones", "[delay]")
{
    DelayLine line;
    line.prepare (kSr);
    line.setDelaySamples (100);
    line.reset();
    for (std::size_t i = 0; i < line.getDelaySamples() + 200'000; ++i)
        (void) line.processSample (1.0f); // fill the whole buffer with old audio

    line.reset();
    for (std::size_t i = 0; i < 50'000; ++i)
    {
        if (i == 1000)
            line.setDelaySamples (40'000); // crossfade towards a tap never written since the reset
        REQUIRE (line.processSample (0.0f) == 0.0f);
    }

    // Feedback use (read, then write) after a reset is silent too.
    line.reset();
    REQUIRE (line.readTap() == 0.0f);
}

TEST_CASE ("Delay line: clamps to the maximum delay", "[delay]")
{
    DelayLine line;
    line.prepare (kSr);
    line.setDelaySamples (10'000'000);
    CHECK (line.getDelaySamples() == maxDelaySamples (kSr));
}

TEST_CASE ("Delay line: changing the delay crossfades without a click", "[delay]")
{
    DelayLine line;
    line.prepare (kSr);

    const auto input = sine (440.0, kSr, 48000);
    std::vector<float> out (input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        if (i == 10000) line.setDelaySamples (517);  // ~10.8 ms: lands out of phase
        if (i == 30000) line.setDelaySamples (0);
        out[i] = line.processSample (input[i]);
    }

    // A sine of amplitude 0.5 moves at most 0.029 per sample at 440 Hz. A hard
    // switch between out-of-phase taps would jump by up to 1.0.
    CHECK (maxStep (out) < 0.035);
}

// ---------------------------------------------------------------------------
// Engine: per-voice delay, level, pan, mute, solo, detune
// ---------------------------------------------------------------------------

TEST_CASE ("Voice delay: output starts exactly delay + shifter latency after the input", "[engine][mix]")
{
    const double delaySeconds = GENERATE (0.0, 0.25, 2.4);

    HarmonizerEngine engine;
    singleUnityVoice (engine).setVoiceDelaySeconds (0, delaySeconds);

    PitchShifter reference;
    reference.prepare (kSr);
    const auto shifterLatency = static_cast<std::size_t> (reference.getNominalDelaySamples());

    constexpr std::size_t onset = 4800;
    std::vector<float> input (onset + static_cast<std::size_t> (2.5 * kSr), 0.0f);
    std::fill (input.begin() + onset, input.end(), 0.5f);

    const auto out = run (engine, input);
    const auto expected = onset + shifterLatency + static_cast<std::size_t> (std::lround (delaySeconds * kSr));

    CHECK (firstNonZero (out.left) == expected);
    CHECK (out.left[expected] == Catch::Approx (0.5 * std::sqrt (0.5)).epsilon (1e-5)); // centre pan: -3 dB
}

TEST_CASE ("Voice pan: constant power, hard sides are exact", "[engine][mix]")
{
    const auto input = saw (220.0, kSr, 24000);

    auto render = [&] (float pan)
    {
        HarmonizerEngine engine;
        singleUnityVoice (engine).setVoicePan (0, pan);
        return run (engine, input);
    };

    const auto hardLeft = render (-1.0f);
    const auto hardRight = render (1.0f);
    const auto centre = render (0.0f);
    const auto halfRight = render (0.5f);

    CHECK (rms (hardLeft.right) == 0.0);
    CHECK (rms (hardRight.left) == 0.0);
    CHECK (rms (hardLeft.left) == Catch::Approx (rms (hardRight.right)));
    CHECK (rms (centre.left) == Catch::Approx (rms (centre.right)));
    CHECK (rms (centre.left) / rms (hardLeft.left) == Catch::Approx (std::sqrt (0.5)).epsilon (1e-4));

    // Constant power: L^2 + R^2 is the same at every pan position.
    const double p = rms (halfRight.left) * rms (halfRight.left) + rms (halfRight.right) * rms (halfRight.right);
    CHECK (p == Catch::Approx (rms (hardLeft.left) * rms (hardLeft.left)).epsilon (1e-4));
    CHECK (rms (halfRight.right) > rms (halfRight.left));
}

TEST_CASE ("Voice level scales the output linearly", "[engine][mix]")
{
    const auto input = saw (220.0, kSr, 24000);

    auto render = [&] (float level)
    {
        HarmonizerEngine engine;
        singleUnityVoice (engine).setVoiceLevel (0, level);
        return run (engine, input);
    };

    const auto full = render (1.0f);
    const auto half = render (0.5f);
    const auto off = render (0.0f);

    CHECK (rms (half.left) / rms (full.left) == Catch::Approx (0.5).epsilon (1e-5));
    CHECK (rms (off.left) == 0.0);
}

TEST_CASE ("Mute and solo: fade out, go idle, and come back", "[engine][mix]")
{
    HarmonizerEngine engine;
    engine.prepare (kSr);
    for (std::size_t v : { 0u, 1u })
    {
        engine.setVoiceInterval (v, 0);
        engine.setVoiceMute (v, false);
    }
    engine.setVoicePan (0, -1.0f); // voice 1 -> left only
    engine.setVoicePan (1, 1.0f);  // voice 2 -> right only

    const auto input = sine (220.0, kSr, 9600); // 200 ms per step (sine: no built-in jumps)
    const auto quarter = static_cast<std::size_t> (0.05 * kSr);

    // Both on.
    auto out = run (engine, input);
    CHECK (rms (std::span<const float> (out.left).last (quarter)) > 0.05);
    CHECK (rms (std::span<const float> (out.right).last (quarter)) > 0.05);

    // Solo voice 2: voice 1 fades out over 20 ms, then stops processing.
    engine.setVoiceSolo (1, true);
    out = run (engine, input);
    CHECK (rms (std::span<const float> (out.left).last (quarter)) == 0.0);
    CHECK (rms (std::span<const float> (out.right).last (quarter)) > 0.05);
    CHECK_FALSE (engine.isVoiceActive (0));
    CHECK (engine.isVoiceActive (1));
    CHECK (maxStep (out.left) < 0.05); // faded, not cut

    // Un-solo: voice 1 comes back (starting from silence, fading in).
    engine.setVoiceSolo (1, false);
    out = run (engine, input);
    CHECK (engine.isVoiceActive (0));
    CHECK (rms (std::span<const float> (out.left).last (quarter)) > 0.05);

    // Mute both: silence, nothing processing.
    engine.setVoiceMute (0, true);
    engine.setVoiceMute (1, true);
    out = run (engine, input);
    CHECK (rms (std::span<const float> (out.left).last (quarter)) == 0.0);
    CHECK (rms (std::span<const float> (out.right).last (quarter)) == 0.0);
    CHECK_FALSE (engine.isVoiceActive (0));
    CHECK_FALSE (engine.isVoiceActive (1));
}

TEST_CASE ("Voice detune offsets the pitch by the given cents", "[engine][mix]")
{
    const double cents = GENERATE (-25.0, -10.0, 10.0, 25.0);
    constexpr double freq = 220.0;

    HarmonizerEngine engine;
    singleUnityVoice (engine).setVoiceDetuneCents (0, cents);

    const auto input = saw (freq, kSr, 48000 + 8192);
    const auto out = run (engine, input);

    const double expected = freq * std::exp2 (cents / 1200.0);
    const std::span<const float> settled { out.left.begin() + 8192, out.left.end() };
    const double error = centsBetween (medianOf (shortTermPitches (settled, kSr, expected)), expected);

    INFO ("detune " << cents << " ct: error " << error << " cents");
    CHECK (std::abs (error) <= 3.0);
}

TEST_CASE ("All six voices with delays, pans and intervals stay finite", "[engine][mix][robustness]")
{
    HarmonizerEngine engine;
    engine.prepare (kSr);
    constexpr std::array<int, kNumVoices> steps { 2, 4, -3, 7, -7, 5 };
    for (std::size_t v = 0; v < kNumVoices; ++v)
    {
        engine.setVoiceInterval (v, steps[v]);
        engine.setVoiceMute (v, false);
        engine.setVoiceDelaySeconds (v, 0.05 * static_cast<double> (v));
        engine.setVoicePan (v, -1.0f + 0.4f * static_cast<float> (v));
        engine.setVoiceDetuneCents (v, static_cast<double> (v) * 3.0 - 7.0);
    }

    const std::array<double, 3> freqs { 196.0, 246.94, 293.66 };
    const auto input = noteSequence (freqs, 0.5, kSr, Wave::Saw);
    const auto out = run (engine, input);

    for (std::size_t v = 0; v < kNumVoices; ++v)
        CHECK (engine.isVoiceActive (v));
    for (std::size_t i = 0; i < out.left.size(); ++i)
    {
        REQUIRE (std::isfinite (out.left[i]));
        REQUIRE (std::isfinite (out.right[i]));
        REQUIRE (std::abs (out.left[i]) < 4.0f);
        REQUIRE (std::abs (out.right[i]) < 4.0f);
    }
    CHECK (rms (out.left) > 0.05);
    CHECK (rms (out.right) > 0.05);
}
