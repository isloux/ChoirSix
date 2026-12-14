#pragma once

// Parameter IDs and layout. Kept separate from the processor so tests and the
// future custom UI can share them.

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

#include "dsp/Config.hpp"

namespace choirsix
{
    namespace ParamID
    {
        inline constexpr auto outputGain = "outputGain";
        inline constexpr auto mix = "mix";
        inline constexpr auto key = "key";
        inline constexpr auto scale = "scale";
        inline constexpr auto feedback = "feedback";
        inline constexpr auto loopDelay = "loopDelay";
        inline constexpr auto loopSync = "loopSync";
        inline constexpr auto loopDivision = "loopDivision";
        inline constexpr auto loopFeedback = "loopFeedback";
        inline constexpr auto midiKey = "midiKey";

        inline constexpr std::array<const char*, 10> globals {
            key, scale, mix, outputGain, feedback, loopDelay, loopSync, loopDivision, loopFeedback, midiKey
        };

        // Per-voice IDs are "v<n><Name>", with n = 1 ... kNumVoices, e.g. "v3Pan".
        inline constexpr std::array<const char*, 9> voiceSuffixes {
            "Interval", "Detune", "Delay", "Sync", "Division", "Level", "Pan", "Mute", "Solo"
        };

        inline juce::String voice (std::size_t index, const char* suffix)
        {
            return "v" + juce::String (static_cast<int> (index) + 1) + suffix;
        }
    } // namespace ParamID

    // Factory defaults: a three-part harmony (third and fifth above), voices 3-6 muted.
    struct VoiceDefaults
    {
        int interval;
        float panPercent;
        bool muted;
    };

    inline constexpr std::array<VoiceDefaults, kNumVoices> kVoiceDefaults { {
        { 2, -30.0f, false },  // third above
        { 4, 30.0f, false },   // fifth above
        { -3, -60.0f, true },  // fourth below
        { 7, 60.0f, true },    // octave above
        { -7, 0.0f, true },    // octave below
        { 5, 0.0f, true },     // sixth above
    } };

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
} // namespace choirsix
