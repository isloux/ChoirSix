// Tempo sync through the real processor, with a host play head that reports a tempo.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "dsp/TempoSync.hpp"

using namespace choirsix;

namespace
{
    struct FixedTempoPlayHead final : juce::AudioPlayHead
    {
        double bpm = 120.0;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            info.setIsPlaying (true);
            return info;
        }
    };

    void set (PluginProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    std::size_t divisionIndex (std::string_view name)
    {
        for (std::size_t i = 0; i < kNoteDivisions.size(); ++i)
            if (kNoteDivisions[i].name == name)
                return i;
        FAIL ("unknown division");
        return 0;
    }

    // Times (in samples) of the output's peaks after a single click, left channel.
    std::vector<int> peaksAfterClick (PluginProcessor& p, double seconds)
    {
        constexpr int block = 256;
        const int total = static_cast<int> (seconds * 48000.0);
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        std::vector<float> out;

        for (int start = 0; start < total; start += block)
        {
            buffer.clear();
            if (start == 4864) // click at a block boundary, after the gain ramps have settled
                buffer.setSample (0, 0, 0.5f), buffer.setSample (1, 0, 0.5f);
            p.processBlock (buffer, midi);
            for (int i = 0; i < block; ++i)
                out.push_back (buffer.getSample (0, i));
        }

        std::vector<int> peaks;
        for (int i = 1; i + 1 < static_cast<int> (out.size()); ++i)
            if (std::abs (out[static_cast<std::size_t> (i)]) > 0.01f
                && std::abs (out[static_cast<std::size_t> (i)]) >= std::abs (out[static_cast<std::size_t> (i - 1)])
                && std::abs (out[static_cast<std::size_t> (i)]) > std::abs (out[static_cast<std::size_t> (i + 1)]))
                peaks.push_back (i);
        return peaks;
    }
} // namespace

TEST_CASE ("Sync: the loop delay repeats on the chosen division at the host tempo", "[sync][plugin]")
{
    const double bpm = GENERATE (90.0, 120.0, 140.0);
    const auto division = GENERATE (std::string_view ("1/4"), std::string_view ("1/8D"), std::string_view ("1/2"));

    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    FixedTempoPlayHead playHead;
    playHead.bpm = bpm;
    p.setPlayHead (&playHead);

    // One voice at unity, wet only, loop synced with audible repeats.
    set (p, ParamID::mix, 100.0f);
    for (std::size_t v = 0; v < kNumVoices; ++v)
        set (p, ParamID::voice (v, "Mute"), v == 0 ? 0.0f : 1.0f);
    set (p, ParamID::voice (0, "Interval"), 0.0f);
    set (p, ParamID::voice (0, "Pan"), 0.0f);
    set (p, ParamID::loopSync, 1.0f);
    set (p, ParamID::loopDivision, static_cast<float> (divisionIndex (division)));
    set (p, ParamID::loopFeedback, 60.0f);
    p.prepareToPlay (48000.0, 256);

    const double expectedSeconds = divisionSeconds (divisionIndex (division), bpm, kMaxLoopDelaySeconds);
    const auto peaks = peaksAfterClick (p, 0.2 + 3.5 * expectedSeconds);

    INFO (division << " at " << bpm << " bpm: expected " << expectedSeconds << " s between repeats, " << peaks.size() << " peaks");
    REQUIRE (peaks.size() >= 3);
    for (std::size_t k = 1; k < 3; ++k)
        CHECK ((peaks[k] - peaks[k - 1]) / 48000.0 == Catch::Approx (expectedSeconds).margin (1.0 / 48000.0));
}

TEST_CASE ("Sync: a synced voice delay follows the host tempo", "[sync][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    FixedTempoPlayHead playHead;
    playHead.bpm = 100.0;
    p.setPlayHead (&playHead);

    set (p, ParamID::mix, 100.0f);
    for (std::size_t v = 0; v < kNumVoices; ++v)
        set (p, ParamID::voice (v, "Mute"), v == 0 ? 0.0f : 1.0f);
    set (p, ParamID::voice (0, "Interval"), 0.0f);
    set (p, ParamID::voice (0, "Sync"), 1.0f);
    set (p, ParamID::voice (0, "Division"), static_cast<float> (divisionIndex ("1/4")));
    p.prepareToPlay (48000.0, 256);

    const auto peaks = peaksAfterClick (p, 1.5);
    REQUIRE (! peaks.empty());

    PitchShifter reference;
    reference.prepare (48000.0);
    const double latency = reference.getNominalDelaySamples() / 48000.0;
    CHECK ((peaks[0] - 4864) / 48000.0 == Catch::Approx (0.6 + latency).margin (1.0 / 48000.0)); // 1/4 at 100 bpm = 0.6 s
    CHECK (p.getLastBpm() == 100.0);
}
