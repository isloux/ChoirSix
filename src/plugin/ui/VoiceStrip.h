#pragma once

// One voice's full control strip: interval, detune, delay or division (with
// sync), level, pan, mute and solo. Uses APVTS attachments, so host automation,
// undo and gestures behave like any other control.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

#include "dsp/DiatonicMapper.hpp"

namespace choirsix::ui
{
    class VoiceStrip final : public juce::Component, private juce::Timer
    {
    public:
        VoiceStrip (juce::AudioProcessorValueTreeState& state, std::size_t voiceIndex);
        ~VoiceStrip() override;

        void setSelected (bool shouldBeSelected);
        [[nodiscard]] bool isSelected() const noexcept { return selected; }

        std::function<void()> onSelect;

        // Continuous controls that can be MIDI-learned: (component, parameter ID).
        [[nodiscard]] std::vector<std::pair<juce::Component*, juce::String>> getLearnableControls();

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

        struct Knob
        {
            juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
            juce::Label label;
            std::unique_ptr<SliderAttachment> attachment;
        };

        void timerCallback() override;
        void setUpKnob (Knob&, const juce::String& paramId, const juce::String& name);
        [[nodiscard]] Scale currentScale() const;

        juce::AudioProcessorValueTreeState& state;
        const std::size_t voice;
        juce::RangedAudioParameter* syncParam;
        bool selected = false;
        Scale shownScale = Scale::Ionian;

        juce::Slider interval { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::Label intervalLabel;
        std::unique_ptr<SliderAttachment> intervalAttachment;

        Knob detune, delay, level, pan;

        juce::ComboBox division;
        std::unique_ptr<ComboAttachment> divisionAttachment;

        juce::TextButton sync { "Sync" }, mute { "M" }, solo { "S" };
        std::unique_ptr<ButtonAttachment> syncAttachment, muteAttachment, soloAttachment;
    };
} // namespace choirsix::ui
