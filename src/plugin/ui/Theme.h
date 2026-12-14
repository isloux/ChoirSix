#pragma once

// Colours, voice palette, look-and-feel and small naming helpers.
// Everything is vector-drawn, so it is sharp at any display scale.

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

#include "dsp/DiatonicMapper.hpp"

namespace choirsix::ui
{
    namespace Colours
    {
        inline const juce::Colour background { 0xff121419 };
        inline const juce::Colour panel { 0xff1a1d24 };
        inline const juce::Colour panelRaised { 0xff222631 };
        inline const juce::Colour outline { 0xff2c313d };
        inline const juce::Colour gridLine { 0xff232731 };
        inline const juce::Colour gridStrong { 0xff3a4050 };
        inline const juce::Colour text { 0xffdfe2ea };
        inline const juce::Colour textDim { 0xff858c9c };
        inline const juce::Colour accent { 0xff8fd3c9 };
        inline const juce::Colour warning { 0xffe8b25b };
        inline const juce::Colour danger { 0xffe0625a };
    } // namespace Colours

    // One colour per voice, in voice order.
    [[nodiscard]] inline juce::Colour voiceColour (std::size_t voice)
    {
        static const std::array<juce::Colour, 8> palette {
            juce::Colour { 0xff4fd1c5 }, // teal
            juce::Colour { 0xfff2b84b }, // amber
            juce::Colour { 0xffd77bd6 }, // orchid
            juce::Colour { 0xff9ad65a }, // lime
            juce::Colour { 0xff6aa8f0 }, // sky
            juce::Colour { 0xfff0846a }, // coral
            juce::Colour { 0xffc8c8c8 },
            juce::Colour { 0xff8f8fe8 },
        };
        return palette[voice % palette.size()];
    }

    [[nodiscard]] inline juce::Font font (float height, bool bold = false)
    {
        return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
    }

    // "C#4" style note name (MIDI 60 = C4).
    [[nodiscard]] inline juce::String noteName (int midiNote)
    {
        if (midiNote < 0)
            return "-";
        return juce::String (kKeyNames[static_cast<std::size_t> (midiNote % 12)].data()) + juce::String (midiNote / 12 - 1);
    }

    // Interval label for a number of scale steps: "Unison", "+3rd", "-Oct", "+10th".
    // In the chromatic scale a step is a semitone, so it shows "+7 st".
    [[nodiscard]] inline juce::String intervalName (int steps, Scale scale)
    {
        if (steps == 0)
            return "Unison";

        const auto sign = juce::String (steps > 0 ? "+" : "-");
        const int n = std::abs (steps);

        if (scale == Scale::Chromatic)
            return sign + juce::String (n) + " st";

        if (n == 7)
            return sign + "Oct";
        if (n == 14)
            return sign + "2 Oct";

        const int number = n + 1; // 1 step = a 2nd, 2 steps = a 3rd, ...
        const auto suffix = (number % 10 == 2 && number != 12) ? "nd" : (number % 10 == 3 && number != 13) ? "rd" : "th";
        return sign + juce::String (number) + suffix;
    }

    class LookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel();

        void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                               float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                                   bool isMouseOverButton, bool isButtonDown) override;

        juce::Label* createSliderTextBox (juce::Slider&) override;

        juce::Font getLabelFont (juce::Label&) override { return font (12.5f); }
        juce::Font getComboBoxFont (juce::ComboBox&) override { return font (13.0f); }
        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
        {
            return font (std::min (13.0f, static_cast<float> (buttonHeight) * 0.6f), true);
        }
    };
} // namespace choirsix::ui
