#include "Parameters.h"

#include "dsp/DiatonicMapper.hpp"
#include "dsp/TempoSync.hpp"

namespace choirsix
{
    namespace
    {
        template <typename Range>
        juce::StringArray toStringArray (const Range& names)
        {
            juce::StringArray out;
            for (const std::string_view n : names)
                out.add (juce::String (n.data(), n.size()));
            return out;
        }

        juce::StringArray divisionNames()
        {
            juce::StringArray out;
            for (const auto& d : kNoteDivisions)
                out.add (juce::String (d.name.data(), d.name.size()));
            return out;
        }

        juce::String levelToText (float db, int)
        {
            return db <= kMinVoiceLevelDb ? juce::String ("-inf") : juce::String (db, 1);
        }

        juce::String panToText (float percent, int)
        {
            const auto rounded = juce::roundToInt (percent);
            if (rounded == 0)
                return "C";
            return (rounded < 0 ? "L" : "R") + juce::String (std::abs (rounded));
        }

        std::unique_ptr<juce::AudioProcessorParameterGroup> voiceGroup (std::size_t v)
        {
            using namespace juce;
            const auto n = String (static_cast<int> (v) + 1);
            const auto& d = kVoiceDefaults[v];
            const auto name = [&n] (const char* what) { return "Voice " + n + " " + what; };

            auto group = std::make_unique<AudioProcessorParameterGroup> ("voice" + n, "Voice " + n, " | ");

            group->addChild (std::make_unique<AudioParameterInt> (
                ParameterID { ParamID::voice (v, "Interval"), 1 }, name ("Interval"),
                -kMaxScaleSteps, kMaxScaleSteps, d.interval, AudioParameterIntAttributes {}.withLabel ("steps")));

            group->addChild (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamID::voice (v, "Detune"), 1 }, name ("Detune"),
                NormalisableRange<float> { static_cast<float> (-kMaxDetuneCents), static_cast<float> (kMaxDetuneCents), 0.1f },
                0.0f, AudioParameterFloatAttributes {}.withLabel ("ct")));

            NormalisableRange<float> delayRange { 0.0f, static_cast<float> (kMaxVoiceDelaySeconds * 1000.0), 0.1f };
            delayRange.setSkewForCentre (300.0f);
            group->addChild (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamID::voice (v, "Delay"), 1 }, name ("Delay"), delayRange,
                0.0f, AudioParameterFloatAttributes {}.withLabel ("ms")));

            group->addChild (std::make_unique<AudioParameterBool> (
                ParameterID { ParamID::voice (v, "Sync"), 1 }, name ("Sync"), false));

            group->addChild (std::make_unique<AudioParameterChoice> (
                ParameterID { ParamID::voice (v, "Division"), 1 }, name ("Division"),
                divisionNames(), static_cast<int> (kDefaultDivision)));

            group->addChild (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamID::voice (v, "Level"), 1 }, name ("Level"),
                NormalisableRange<float> { kMinVoiceLevelDb, kMaxVoiceLevelDb, 0.1f },
                0.0f, AudioParameterFloatAttributes {}.withLabel ("dB").withStringFromValueFunction (levelToText)));

            group->addChild (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamID::voice (v, "Pan"), 1 }, name ("Pan"),
                NormalisableRange<float> { -100.0f, 100.0f, 1.0f },
                d.panPercent, AudioParameterFloatAttributes {}.withStringFromValueFunction (panToText)));

            group->addChild (std::make_unique<AudioParameterBool> (
                ParameterID { ParamID::voice (v, "Mute"), 1 }, name ("Mute"), d.muted));

            group->addChild (std::make_unique<AudioParameterBool> (
                ParameterID { ParamID::voice (v, "Solo"), 1 }, name ("Solo"), false));

            return group;
        }
    } // namespace

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout layout;

        layout.add (std::make_unique<AudioParameterChoice> (
            ParameterID { ParamID::key, 1 }, "Key", toStringArray (kKeyNames), 0));

        layout.add (std::make_unique<AudioParameterChoice> (
            ParameterID { ParamID::scale, 1 }, "Scale", toStringArray (kScaleNames), 0));

        // When on, each incoming MIDI note sets the key root (overrides Key).
        layout.add (std::make_unique<AudioParameterBool> (
            ParameterID { ParamID::midiKey, 1 }, "MIDI Key", false));

        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamID::mix, 1 }, "Mix",
            NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
            AudioParameterFloatAttributes {}.withLabel ("%")));

        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamID::outputGain, 1 }, "Output",
            NormalisableRange<float> { kMinOutputGainDb, kMaxOutputGainDb, 0.1f }, 0.0f,
            AudioParameterFloatAttributes {}.withLabel ("dB")));

        // Voice feedback: the voices' output back into the pitch shifters (harmonies stack).
        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamID::feedback, 1 }, "Feedback",
            NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
            AudioParameterFloatAttributes {}.withLabel ("%")));

        // Loop delay around the whole voice mix. Loop Feedback 0% = off.
        NormalisableRange<float> loopRange { static_cast<float> (kMinLoopDelaySeconds * 1000.0),
                                             static_cast<float> (kMaxLoopDelaySeconds * 1000.0), 0.1f };
        loopRange.setSkewForCentre (800.0f);
        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamID::loopDelay, 1 }, "Loop Delay", loopRange, 500.0f,
            AudioParameterFloatAttributes {}.withLabel ("ms")));

        layout.add (std::make_unique<AudioParameterBool> (
            ParameterID { ParamID::loopSync, 1 }, "Loop Sync", false));

        layout.add (std::make_unique<AudioParameterChoice> (
            ParameterID { ParamID::loopDivision, 1 }, "Loop Division",
            divisionNames(), static_cast<int> (kDefaultLoopDivision)));

        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamID::loopFeedback, 1 }, "Loop Feedback",
            NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
            AudioParameterFloatAttributes {}.withLabel ("%")));

        for (std::size_t v = 0; v < kNumVoices; ++v)
            layout.add (voiceGroup (v));

        return layout;
    }
} // namespace choirsix
