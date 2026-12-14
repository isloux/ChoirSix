#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <limits>
#include <random>

#include "TestUtils.hpp"
#include "dsp/HarmonizerEngine.hpp"
#include "dsp/Safety.hpp"

using namespace choirsix;
using namespace choirsix::test;

// Phase 4: voice feedback, loop delay and safety.
// "Done when": no runaway at maximum feedback, no denormals, no NaNs in fuzz tests.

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

    std::vector<float> noiseThenSilence (double noiseSeconds, double silenceSeconds, float amp, unsigned seed = 1)
    {
        std::mt19937 rng { seed };
        std::uniform_real_distribution<float> dist { -amp, amp };
        std::vector<float> x (static_cast<std::size_t> ((noiseSeconds + silenceSeconds) * kSr), 0.0f);
        for (std::size_t i = 0; i < static_cast<std::size_t> (noiseSeconds * kSr); ++i)
            x[i] = dist (rng);
        return x;
    }

    std::span<const float> secondOf (const std::vector<float>& x, double fromSeconds, double lengthSeconds = 1.0)
    {
        const auto from = static_cast<std::size_t> (fromSeconds * kSr);
        const auto n = std::min (static_cast<std::size_t> (lengthSeconds * kSr), x.size() - from);
        return std::span<const float> (x).subspan (from, n);
    }

    // Everything at maximum: all voices, +6 dB, feedback and loop feedback at 100%.
    void allAtMaximum (HarmonizerEngine& engine, double loopSeconds)
    {
        engine.prepare (kSr);
        constexpr std::array<int, kNumVoices> steps { 2, 4, -3, 7, -7, 5 };
        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            engine.setVoiceInterval (v, steps[v]);
            engine.setVoiceMute (v, false);
            engine.setVoiceLevel (v, 2.0f); // +6 dB
            engine.setVoicePan (v, 0.0f);   // centre: largest feedback contribution
            engine.setVoiceDelaySeconds (v, 0.01 * static_cast<double> (v));
        }
        engine.setFeedback (1.0f);
        engine.setLoopFeedback (1.0f);
        engine.setLoopDelaySeconds (loopSeconds);
    }

    bool isSubnormal (float x) { return std::fpclassify (x) == FP_SUBNORMAL; }
} // namespace

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------

TEST_CASE ("Soft clip: bounded, odd, monotonic, near-linear when quiet", "[safety]")
{
    float previous = -2.0f;
    for (float x = -10.0f; x <= 10.0f; x += 0.001f)
    {
        const float y = softClip (x);
        REQUIRE (std::abs (y) <= 1.0f);
        REQUIRE (softClip (-x) == -y);
        REQUIRE (y >= previous);
        previous = y;
    }
    for (float x = 0.001f; x <= 0.25f; x += 0.001f)
        REQUIRE (softClip (x) / x == Catch::Approx (1.0).margin (0.02)); // 1 - 8x^2/27 = 0.982 at 0.25
}

TEST_CASE ("DC blocker removes DC and passes audio", "[safety]")
{
    DcBlocker dc;
    dc.prepare (kSr);

    float y = 0.0f;
    for (int i = 0; i < 48000; ++i)
        y = dc.process (1.0f);
    CHECK (std::abs (y) < 1e-3f);

    dc.reset();
    const auto tone = sine (440.0, kSr, 48000);
    std::vector<float> out (tone.size());
    for (std::size_t i = 0; i < tone.size(); ++i)
        out[i] = dc.process (tone[i]);
    CHECK (rms (secondOf (out, 0.5, 0.5)) / rms (secondOf (tone, 0.5, 0.5)) == Catch::Approx (1.0).margin (0.01));
}

TEST_CASE ("sanitise() replaces NaN and infinity with silence", "[safety]")
{
    CHECK (sanitise (std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK (sanitise (std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK (sanitise (-std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK (sanitise (0.25f) == 0.25f);
}

// ---------------------------------------------------------------------------
// Loop delay
// ---------------------------------------------------------------------------

TEST_CASE ("Loop delay: repeats at the loop time, each scaled by the loop gain", "[loop]")
{
    const float amount = GENERATE (0.25f, 0.5f, 1.0f);
    constexpr double loopSeconds = 0.1;

    HarmonizerEngine engine;
    engine.prepare (kSr);
    engine.setVoiceInterval (0, 0); // unity: the engine is an exact delay
    engine.setVoiceMute (0, false);
    engine.setLoopDelaySeconds (loopSeconds);
    engine.setLoopFeedback (amount);

    constexpr std::size_t onset = 4800;
    std::vector<float> input (static_cast<std::size_t> (0.8 * kSr), 0.0f);
    input[onset] = 0.2f;
    const auto out = run (engine, input);

    PitchShifter reference;
    reference.prepare (kSr);
    const auto first = onset + static_cast<std::size_t> (reference.getNominalDelaySamples());
    const auto period = static_cast<std::size_t> (loopSeconds * kSr);
    const double gain = amount * kMaxLoopFeedbackGain;

    const double direct = out.left[first];
    REQUIRE (direct == Catch::Approx (0.2 * std::sqrt (0.5)).epsilon (1e-5));
    for (int k = 1; k <= 4; ++k)
    {
        const double expected = direct * std::pow (gain, k);
        INFO ("repeat " << k);
        // Soft clip at this level and the DC blocker cost well under 3%.
        CHECK (out.left[first + static_cast<std::size_t> (k) * period] == Catch::Approx (expected).epsilon (0.03));
    }
}

TEST_CASE ("Loop delay: loop feedback 0 means no repeats at all", "[loop]")
{
    HarmonizerEngine engine;
    engine.prepare (kSr);
    engine.setVoiceInterval (0, 0);
    engine.setVoiceMute (0, false);
    engine.setLoopDelaySeconds (0.1);
    engine.setLoopFeedback (0.0f);

    std::vector<float> input (static_cast<std::size_t> (0.5 * kSr), 0.0f);
    input[4800] = 0.5f;
    const auto out = run (engine, input);

    std::size_t nonZero = 0;
    for (const float v : out.left)
        nonZero += v != 0.0f ? 1 : 0;
    CHECK (nonZero == 1); // only the direct impulse
}

// ---------------------------------------------------------------------------
// Voice feedback
// ---------------------------------------------------------------------------

TEST_CASE ("Voice feedback stacks the shift: an octave voice builds a second octave", "[feedback]")
{
    constexpr double freq = 220.0;

    auto render = [&] (float feedback)
    {
        HarmonizerEngine engine;
        engine.prepare (kSr);
        engine.setKey (9); // A minor: an input A stays on the scale
        engine.setScale (Scale::Aeolian);
        engine.setVoiceInterval (0, 7); // one octave up
        engine.setVoiceMute (0, false);
        engine.setFeedback (feedback);
        const auto out = run (engine, sine (freq, kSr, 48000));
        return std::vector<float> (secondOf (out.left, 0.5, 0.5).begin(), secondOf (out.left, 0.5, 0.5).end());
    };

    const auto dry = render (0.0f);
    const auto fed = render (0.6f);

    // Without feedback: 440 Hz only. With it, 440 Hz goes round again -> 880 Hz.
    CHECK (toneAmplitude (dry, kSr, 440.0) > 0.2);
    CHECK (toneAmplitude (dry, kSr, 880.0) < 0.005);
    CHECK (toneAmplitude (fed, kSr, 880.0) > 0.03);
}

// ---------------------------------------------------------------------------
// Phase 4 acceptance: no runaway, no denormals, no NaNs
// ---------------------------------------------------------------------------

TEST_CASE ("No runaway: everything at maximum stays bounded and decays", "[feedback][stability]")
{
    const double loopSeconds = GENERATE (0.05, 0.3, kMaxLoopDelaySeconds);

    HarmonizerEngine engine;
    allAtMaximum (engine, loopSeconds);

    // 2 s of full-scale noise, then silence long enough for at least 20 loop
    // repeats (0.95^20 = 0.36), so the decay is measurable even for 4.8 s loops.
    const double silence = std::max (12.0, 20.0 * loopSeconds);
    const auto input = noiseThenSilence (2.0, silence, 1.0f);
    const auto out = run (engine, input);

    float peak = 0.0f;
    for (std::size_t i = 0; i < out.left.size(); ++i)
        peak = std::max ({ peak, std::abs (out.left[i]), std::abs (out.right[i]) });

    const double justAfter = rms (secondOf (out.left, 2.0, loopSeconds + 1.0));
    const double atEnd = rms (secondOf (out.left, 2.0 + silence - loopSeconds - 1.0, loopSeconds + 1.0));

    INFO ("loop " << loopSeconds << " s: peak " << peak << ", rms just after " << justAfter << ", at end " << atEnd);
    // Six voices at +6 dB with centre pan can legitimately reach ~8.5 before the
    // loop. The loop adds at most +0.95 (soft-clipped repeat) on top.
    CHECK (peak < 12.0f);
    CHECK (atEnd < 0.5 * justAfter);
}

TEST_CASE ("No denormals, and tails end in exact silence", "[feedback][stability]")
{
    HarmonizerEngine engine;
    allAtMaximum (engine, 0.05);

    const auto input = noiseThenSilence (1.0, 45.0, 1.0f, 3);
    const auto out = run (engine, input);

    std::size_t subnormals = 0;
    for (std::size_t i = 0; i < out.left.size(); ++i)
        subnormals += (isSubnormal (out.left[i]) ? 1 : 0) + (isSubnormal (out.right[i]) ? 1 : 0);
    CHECK (subnormals == 0);

    // A 50 ms loop at 0.95 falls by about 1000 dB in 45 s: the last second must be exactly 0.
    const auto last = secondOf (out.left, 45.0);
    CHECK (std::ranges::all_of (last, [] (float v) { return v == 0.0f; }));
    CHECK (std::ranges::all_of (secondOf (out.right, 45.0), [] (float v) { return v == 0.0f; }));
}

TEST_CASE ("NaN and infinity in the input don't poison the feedback paths", "[feedback][stability]")
{
    HarmonizerEngine engine;
    allAtMaximum (engine, 0.2);

    auto input = sine (220.0, kSr, static_cast<std::size_t> (3.0 * kSr));
    for (std::size_t i = 48000; i < 48100; ++i)
        input[i] = (i % 2 == 0) ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();

    const auto out = run (engine, input);
    for (std::size_t i = 0; i < out.left.size(); ++i)
    {
        REQUIRE (std::isfinite (out.left[i]));
        REQUIRE (std::isfinite (out.right[i]));
    }
    CHECK (rms (secondOf (out.left, 2.0)) > 0.05); // still producing sound afterwards
}

TEST_CASE ("Fuzz: random parameters every block and hostile input stay finite and bounded", "[feedback][stability][fuzz]")
{
    const unsigned seed = GENERATE (1u, 2u, 3u, 4u);
    std::mt19937 rng { seed };
    std::uniform_real_distribution<float> unit { 0.0f, 1.0f };

    HarmonizerEngine engine;
    engine.prepare (kSr);

    constexpr std::size_t block = 128;
    std::vector<float> in (block), outL (block), outR (block);
    float peak = 0.0f;

    for (int b = 0; b < 3000; ++b) // 8 s
    {
        // Change several random parameters each block.
        for (int k = 0; k < 4; ++k)
        {
            const auto v = static_cast<std::size_t> (rng() % kNumVoices);
            switch (rng() % 12)
            {
                case 0: engine.setVoiceInterval (v, static_cast<int> (rng() % 29) - 14); break;
                case 1: engine.setVoiceDetuneCents (v, unit (rng) * 100.0 - 50.0); break;
                case 2: engine.setVoiceDelaySeconds (v, unit (rng) * kMaxVoiceDelaySeconds); break;
                case 3: engine.setVoiceLevel (v, unit (rng) * 2.0f); break;
                case 4: engine.setVoicePan (v, unit (rng) * 2.0f - 1.0f); break;
                case 5: engine.setVoiceMute (v, unit (rng) < 0.3f); break;
                case 6: engine.setVoiceSolo (v, unit (rng) < 0.1f); break;
                case 7: engine.setFeedback (unit (rng)); break;
                case 8: engine.setLoopFeedback (unit (rng)); break;
                case 9: engine.setLoopDelaySeconds (unit (rng) * kMaxLoopDelaySeconds); break;
                case 10: engine.setKey (static_cast<int> (rng() % 12)); break;
                default: engine.setScale (static_cast<Scale> (rng() % kScaleNames.size())); break;
            }
        }

        // Input: noise, silence, a tone, or full-scale clipping, sometimes with spikes.
        const auto kind = (b / 50) % 4;
        for (std::size_t i = 0; i < block; ++i)
        {
            const auto t = static_cast<double> (b * block + i) / kSr;
            float x = 0.0f;
            if (kind == 0) x = unit (rng) * 2.0f - 1.0f;
            if (kind == 2) x = 0.8f * static_cast<float> (std::sin (twoPi * 196.0 * t));
            if (kind == 3) x = std::sin (twoPi * 330.0 * t) > 0.0 ? 1.0f : -1.0f;
            if (unit (rng) < 0.0005f) x = 4.0f; // occasional over-full-scale spike
            in[i] = x;
        }

        engine.process (in.data(), outL.data(), outR.data(), block);

        for (std::size_t i = 0; i < block; ++i)
        {
            REQUIRE (std::isfinite (outL[i]));
            REQUIRE (std::isfinite (outR[i]));
            REQUIRE (! isSubnormal (outL[i]));
            REQUIRE (! isSubnormal (outR[i]));
            peak = std::max ({ peak, std::abs (outL[i]), std::abs (outR[i]) });
        }
    }

    INFO ("seed " << seed << ": peak " << peak);
    CHECK (peak < 40.0f); // 6 voices x +6 dB x 4.0 spikes, plus the loop: bounded, not runaway
}
