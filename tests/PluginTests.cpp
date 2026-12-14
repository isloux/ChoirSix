// Tests for the real JUCE processor: parameter layout, state save/restore,
// automation during processing, and bus layouts.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <cmath>
#include <random>

#include "PluginProcessor.h"

using namespace choirsix;

namespace
{
    void set (PluginProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    float get (PluginProcessor& p, const juce::String& id)
    {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        return param->convertFrom0to1 (param->getValue());
    }

    void processSeconds (PluginProcessor& p, double seconds, int blockSize, double freq,
                         juce::AudioBuffer<float>* lastBlock = nullptr,
                         const std::function<void (int)>& beforeBlock = {})
    {
        constexpr double sr = 48000.0;
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        const auto blocks = static_cast<int> (seconds * sr / blockSize);

        for (int b = 0; b < blocks; ++b)
        {
            if (beforeBlock)
                beforeBlock (b);

            for (int i = 0; i < blockSize; ++i)
            {
                const auto v = static_cast<float> (0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * phase));
                buffer.setSample (0, i, v);
                buffer.setSample (1, i, v);
                phase += freq / sr;
            }
            p.processBlock (buffer, midi);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                {
                    const float s = buffer.getSample (ch, i);
                    REQUIRE (std::isfinite (s));
                    REQUIRE (std::abs (s) < 10.0f);
                }
        }
        if (lastBlock != nullptr)
            lastBlock->makeCopyOf (buffer);
    }
} // namespace

TEST_CASE ("Plugin: every parameter exists, with the expected defaults", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;

    CHECK (p.getParameters().size() == static_cast<int> (ParamID::globals.size() + ParamID::voiceSuffixes.size() * kNumVoices));

    for (const auto* id : ParamID::globals)
    {
        INFO (id);
        CHECK (p.getState().getParameter (id) != nullptr);
    }

    // Feedback paths start off, so a fresh instance is a plain harmonizer.
    CHECK (get (p, ParamID::feedback) == 0.0f);
    CHECK (get (p, ParamID::loopFeedback) == 0.0f);

    for (std::size_t v = 0; v < kNumVoices; ++v)
    {
        for (const auto* suffix : ParamID::voiceSuffixes)
        {
            INFO (ParamID::voice (v, suffix));
            CHECK (p.getState().getParameter (ParamID::voice (v, suffix)) != nullptr);
        }

        CHECK (get (p, ParamID::voice (v, "Interval")) == static_cast<float> (kVoiceDefaults[v].interval));
        CHECK (get (p, ParamID::voice (v, "Pan")) == Catch::Approx (kVoiceDefaults[v].panPercent));
        CHECK ((get (p, ParamID::voice (v, "Mute")) > 0.5f) == kVoiceDefaults[v].muted);
        CHECK (get (p, ParamID::voice (v, "Delay")) == 0.0f);
    }
}

TEST_CASE ("Plugin: state save and restore round-trips every parameter", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor source;

    std::mt19937 rng { 7 };
    std::uniform_real_distribution<float> unit { 0.0f, 1.0f };
    for (auto* param : source.getParameters())
        param->setValueNotifyingHost (unit (rng));

    juce::MemoryBlock saved;
    source.getStateInformation (saved);

    PluginProcessor restored;
    restored.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));

    const auto& a = source.getParameters();
    const auto& b = restored.getParameters();
    REQUIRE (a.size() == b.size());

    int changedFromDefault = 0;
    for (int i = 0; i < a.size(); ++i)
    {
        INFO (a[i]->getName (64));

        // Same meaning: identical displayed value for every parameter.
        CHECK (b[i]->getCurrentValueAsText() == a[i]->getCurrentValueAsText());

        // Same raw value too, except for bools: a host may set 0.46, JUCE treats
        // it as "off" and saves the snapped value, so it restores as exactly 0.
        if (dynamic_cast<const juce::AudioParameterBool*> (a[i]) == nullptr)
            CHECK (b[i]->getValue() == Catch::Approx (a[i]->getValue()).margin (1e-6));
        changedFromDefault += std::abs (a[i]->getValue() - a[i]->getDefaultValue()) > 1e-3f ? 1 : 0;
    }
    CHECK (changedFromDefault > a.size() / 2); // the test really changed things
}

TEST_CASE ("Plugin: hard-left voice with 100% mix leaves the right channel silent", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;

    set (p, ParamID::mix, 100.0f);
    for (std::size_t v = 0; v < kNumVoices; ++v)
        set (p, ParamID::voice (v, "Mute"), v == 0 ? 0.0f : 1.0f);
    set (p, ParamID::voice (0, "Pan"), -100.0f);

    p.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> last;
    processSeconds (p, 1.0, 512, 220.0, &last);

    CHECK (last.getRMSLevel (0, 0, last.getNumSamples()) > 0.05f);
    CHECK (last.getRMSLevel (1, 0, last.getNumSamples()) < 1e-6f);
}

TEST_CASE ("Plugin: random automation of every parameter on every block stays finite", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 256);

    std::mt19937 rng { 99 };
    std::uniform_real_distribution<float> unit { 0.0f, 1.0f };
    const auto& params = p.getParameters();

    processSeconds (p, 3.0, 256, 196.0, nullptr, [&] (int)
    {
        for (int k = 0; k < 8; ++k)
            params[static_cast<int> (rng() % static_cast<unsigned> (params.size()))]->setValueNotifyingHost (unit (rng));
    });
}

TEST_CASE ("Plugin: blocks larger than announced are processed in chunks", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 64);
    processSeconds (p, 0.5, 2048, 220.0); // REQUIREs inside check every sample is finite
}

TEST_CASE ("Plugin: bus layouts are mono or stereo in, stereo out", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;

    using Set = juce::AudioChannelSet;
    auto layout = [] (Set in, Set out)
    {
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add (in);
        l.outputBuses.add (out);
        return l;
    };

    CHECK (p.checkBusesLayoutSupported (layout (Set::mono(), Set::stereo())));
    CHECK (p.checkBusesLayoutSupported (layout (Set::stereo(), Set::stereo())));
    CHECK_FALSE (p.checkBusesLayoutSupported (layout (Set::stereo(), Set::mono())));
    CHECK_FALSE (p.checkBusesLayoutSupported (layout (Set::create5point1(), Set::stereo())));
}

TEST_CASE ("Plugin: tail length follows the synced loop time", "[plugin]")
{
    PluginProcessor p; // no play head: 120 bpm
    set (p, ParamID::loopFeedback, 50.0f);
    set (p, ParamID::loopDelay, 10.0f);
    set (p, ParamID::loopDivision, 17.0f); // 1/1 = 2 s at 120 bpm

    set (p, ParamID::loopSync, 0.0f);
    const double free = p.getTailLengthSeconds();
    set (p, ParamID::loopSync, 1.0f);
    const double synced = p.getTailLengthSeconds();

    const double repeats = std::log (0.001) / std::log (0.5 * kMaxLoopFeedbackGain);
    CHECK (synced - free == Catch::Approx ((2.0 - 0.010) * repeats).epsilon (1.0e-4));
}
