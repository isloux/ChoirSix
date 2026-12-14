#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

#include "PluginProcessor.h"
#include "ui/HarmonyGrid.h"
#include "ui/LevelMeter.h"
#include "ui/MidiLearnMenu.h"
#include "ui/PresetBar.h"
#include "ui/Theme.h"
#include "ui/VoiceStrip.h"

namespace choirsix
{
    // Header (global controls, input note, meters), harmony grid, six voice strips.
    // Resizable, vector-drawn throughout.
    class PluginEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        static constexpr int kDefaultWidth = 1080, kDefaultHeight = 800;
        static constexpr int kMinWidth = 880, kMinHeight = 680;
        static constexpr int kMaxWidth = 2400, kMaxHeight = 1560;

        explicit PluginEditor (PluginProcessor&);
        ~PluginEditor() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        // For tests.
        [[nodiscard]] ui::HarmonyGrid& getGrid() noexcept { return grid; }
        [[nodiscard]] ui::VoiceStrip& getStrip (std::size_t v) noexcept { return *strips[v]; }
        [[nodiscard]] ui::PresetBar& getPresetBar() noexcept { return presetBar; }
        [[nodiscard]] ui::MidiLearnMenu& getMidiLearnMenu() noexcept { return midiLearnMenu; }
        [[nodiscard]] juce::String getStatusText() const { return status.getText(); }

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

        struct Choice
        {
            juce::ComboBox box;
            juce::Label label;
            std::unique_ptr<ComboAttachment> attachment;
        };

        static constexpr int kTopBarHeight = 42;

        void timerCallback() override;
        void selectVoice (int voice);
        [[nodiscard]] juce::Rectangle<int> topBarBounds() const;
        [[nodiscard]] juce::Rectangle<int> headerBounds() const;
        void setUpKnob (Knob&, const char* paramId, const juce::String& name);
        void setUpChoice (Choice&, const char* paramId, const juce::String& name);

        PluginProcessor& processor;
        ui::LookAndFeel lookAndFeel;
        ui::MidiLearnMenu midiLearnMenu; // declared before the controls it listens to, so it outlives them

        Choice key, scale, loopDivision;
        Knob mix, feedback, loopDelay, loopFeedback, output;
        juce::TextButton loopSync { "Sync" };
        std::unique_ptr<ButtonAttachment> loopSyncAttachment;
        juce::Label noteDisplay;

        // Top bar: preset selector, MIDI Key switch, status (learn / MIDI key).
        ui::PresetBar presetBar;
        juce::TextButton midiKey { "MIDI Key" };
        std::unique_ptr<ButtonAttachment> midiKeyAttachment;
        juce::Label status;

        ui::LevelMeter inputMeter, outputLeftMeter, outputRightMeter;
        ui::HarmonyGrid grid;
        std::array<std::unique_ptr<ui::VoiceStrip>, kNumVoices> strips;

        juce::TooltipWindow tooltips { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginEditor)
    };
} // namespace choirsix
