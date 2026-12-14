#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <random>

#include "TestUtils.hpp"
#include "dsp/PitchShifter.hpp"

using namespace choirsix;
using namespace choirsix::test;

// Pitch is measured as the median of short-term (YIN) estimates, which is what
// you hear. See shortTermPitches() for why a long FFT peak is not used.
//
// These tests drive the shifter with the exact input period as the hint, to
// isolate the shifter from the detector. EngineTests covers the full chain.

namespace
{
    constexpr std::size_t kSettleSamples = 8192; // ratio glide + delay-line fill

    struct ShiftResult
    {
        double cents;
        double gainDb;
    };

    ShiftResult runShift (const std::vector<float>& input, double sampleRate, double freq, double semitones, bool withHint)
    {
        PitchShifter shifter;
        shifter.setSemitones (semitones);
        shifter.prepare (sampleRate);
        shifter.setPeriodHint (withHint ? sampleRate / freq : 0.0);

        std::vector<float> output (input.size());
        shifter.process (input.data(), output.data(), input.size());

        const std::span<const float> settledOut { output.begin() + kSettleSamples, output.end() };
        const std::span<const float> settledIn { input.begin() + kSettleSamples, input.end() };

        const double expected = freq * std::exp2 (semitones / 12.0);
        const double measured = medianOf (shortTermPitches (settledOut, sampleRate, expected));

        return { centsBetween (measured, expected), 20.0 * std::log10 (rms (settledOut) / rms (settledIn)) };
    }

    std::size_t oneSecond (double sampleRate) { return static_cast<std::size_t> (sampleRate) + kSettleSamples; }
} // namespace

TEST_CASE ("Pitch measurement is accurate on unprocessed signals", "[testutils]")
{
    constexpr double sr = 48000.0;
    const double freq = GENERATE (55.0, 110.0, 440.0, 1760.0);

    const auto s = sine (freq, sr, 48000);
    const auto w = saw (freq, sr, 48000);

    // Sines measure almost exactly. The PolyBLEP saw keeps a little aliasing
    // at high notes (inharmonic, so no lag matches it exactly), which costs
    // about 1 cent at 1760 Hz. Shifter tolerances (5 cents) include this.
    CHECK (std::abs (centsBetween (medianOf (shortTermPitches (s, sr, freq)), freq)) < 0.1);
    CHECK (std::abs (centsBetween (medianOf (shortTermPitches (w, sr, freq)), freq)) < 1.5);
}

// ---------------------------------------------------------------------------
// Pitched input (period hint supplied): the phase 5 targets
// ---------------------------------------------------------------------------

TEST_CASE ("Synchronous: sine and saw pitch within 5 cents, level within 0.5 dB", "[shifter][pitch]")
{
    constexpr double sr = 48000.0;
    const auto wave = GENERATE (Wave::Sine, Wave::Saw);
    const double freq = GENERATE (55.0, 82.41, 110.0, 220.0, 440.0, 659.25, 880.0);
    const double semitones = GENERATE (-24.0, -12.0, -7.0, -5.0, -1.0, 1.0, 3.0, 4.0, 7.0, 12.0, 24.0);

    // Output must stay in a range a listener (and the YIN measurement) can resolve.
    const double out = freq * std::exp2 (semitones / 12.0);
    if (out < 25.0 || out > 3600.0)
        return;

    const std::array<double, 1> freqs { freq };
    const auto input = noteSequence (freqs, static_cast<double> (oneSecond (sr)) / sr, sr, wave);
    const auto [cents, gainDb] = runShift (input, sr, freq, semitones, true);

    INFO ((wave == Wave::Sine ? "sine " : "saw ") << freq << " Hz, shift " << semitones << " st: error " << cents
                                                  << " cents, gain " << gainDb << " dB");
    CHECK (std::abs (cents) <= 5.0);
    CHECK (std::abs (gainDb) <= 0.5);
}

TEST_CASE ("Synchronous: accuracy holds at other sample rates", "[shifter][pitch]")
{
    const double sr = GENERATE (44100.0, 88200.0, 96000.0, 192000.0);
    const double semitones = GENERATE (-12.0, 7.0);
    const auto wave = GENERATE (Wave::Sine, Wave::Saw);
    constexpr double freq = 440.0;

    const std::array<double, 1> freqs { freq };
    const auto input = noteSequence (freqs, static_cast<double> (oneSecond (sr)) / sr, sr, wave);
    const auto [cents, gainDb] = runShift (input, sr, freq, semitones, true);

    INFO ("sr " << sr << ", shift " << semitones << " st: error " << cents << " cents, gain " << gainDb << " dB");
    CHECK (std::abs (cents) <= 5.0);
    CHECK (std::abs (gainDb) <= 0.5);
}

TEST_CASE ("Synchronous: a slightly wrong period hint is corrected by the waveform match", "[shifter][pitch]")
{
    constexpr double sr = 48000.0;
    const double hintError = GENERATE (0.98, 0.995, 1.005, 1.02); // up to +/- 34 cents of detector error
    const double semitones = GENERATE (-7.0, 4.0, 12.0);
    constexpr double freq = 220.0;

    const auto input = sine (freq, sr, oneSecond (sr));
    PitchShifter shifter;
    shifter.setSemitones (semitones);
    shifter.prepare (sr);
    shifter.setPeriodHint (hintError * sr / freq);

    std::vector<float> output (input.size());
    shifter.process (input.data(), output.data(), input.size());

    const std::span<const float> settled { output.begin() + kSettleSamples, output.end() };
    const double expected = freq * std::exp2 (semitones / 12.0);
    const double cents = centsBetween (medianOf (shortTermPitches (settled, sr, expected)), expected);

    INFO ("hint x" << hintError << ", shift " << semitones << " st: error " << cents << " cents");
    CHECK (std::abs (cents) <= 5.0);
}

// ---------------------------------------------------------------------------
// Unpitched fallback (no hint): nominal jumps, phase 1 behaviour
// ---------------------------------------------------------------------------

TEST_CASE ("Fallback: saw pitch within 5 cents without a period hint", "[shifter][pitch]")
{
    constexpr double sr = 48000.0;
    const double freq = GENERATE (110.0, 220.0, 440.0, 880.0);
    const double semitones = GENERATE (-7.0, -1.0, 1.0, 4.0, 7.0, 12.0);

    const auto [cents, gainDb] = runShift (saw (freq, sr, oneSecond (sr)), sr, freq, semitones, false);

    INFO ("saw " << freq << " Hz, shift " << semitones << " st: error " << cents << " cents");
    CHECK (std::abs (cents) <= 5.0);
}

// ---------------------------------------------------------------------------
// Behaviour and robustness
// ---------------------------------------------------------------------------

TEST_CASE ("Zero shift is a clean delay, with no comb filtering", "[shifter]")
{
    constexpr double sr = 48000.0;
    PitchShifter shifter;
    shifter.setSemitones (0.0);
    shifter.prepare (sr);
    shifter.setPeriodHint (sr / 220.0);

    const auto delay = static_cast<std::size_t> (shifter.getNominalDelaySamples());
    REQUIRE (shifter.getNominalDelaySamples() == static_cast<double> (delay));

    const auto input = saw (220.0, sr, 20000);
    std::vector<float> output (input.size());
    shifter.process (input.data(), output.data(), input.size());

    for (std::size_t i = delay; i < input.size(); ++i)
        REQUIRE_THAT (output[i], Catch::Matchers::WithinAbs (input[i - delay], 1e-6));
}

TEST_CASE ("Output stays finite and bounded under noise and fast parameter changes", "[shifter][robustness]")
{
    constexpr double sr = 48000.0;
    PitchShifter shifter;
    shifter.prepare (sr);

    std::mt19937 rng { 1234 };
    std::uniform_real_distribution<float> noise { -1.0f, 1.0f };
    std::uniform_int_distribution<int> shift { -kMaxShiftSemitones, kMaxShiftSemitones };
    std::uniform_real_distribution<double> period { 0.0, sr / kMinDetectHz };

    constexpr std::size_t block = 64;
    std::vector<float> in (block), out (block);

    for (int b = 0; b < 20000; ++b)
    {
        shifter.setSemitones (shift (rng));
        shifter.setPeriodHint (b % 3 == 0 ? 0.0 : period (rng));
        for (auto& v : in)
            v = noise (rng);

        shifter.process (in.data(), out.data(), block);

        for (const float v : out)
        {
            REQUIRE (std::isfinite (v));
            REQUIRE (std::abs (v) < 2.0f);
        }
    }
}

TEST_CASE ("reset() clears the delay line", "[shifter]")
{
    PitchShifter shifter;
    shifter.setSemitones (7.0);
    shifter.prepare (48000.0);
    shifter.setPeriodHint (100.0);

    for (int i = 0; i < 5000; ++i)
        (void) shifter.processSample (0.8f);

    shifter.reset();
    for (int i = 0; i < 5000; ++i)
        REQUIRE (shifter.processSample (0.0f) == 0.0f);
}
