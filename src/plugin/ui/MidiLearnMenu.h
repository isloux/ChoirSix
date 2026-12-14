#pragma once

// Right-click any knob or slider: "MIDI Learn" (the next controller you move
// is mapped to it), "Forget CC n", or "Cancel MIDI Learn".

#include <juce_gui_basics/juce_gui_basics.h>

namespace choirsix
{
    class PluginProcessor;
}

namespace choirsix::ui
{
    class MidiLearnMenu final : public juce::MouseListener
    {
    public:
        explicit MidiLearnMenu (PluginProcessor&);

        // Right-clicks on the component (or its children, such as the value box) open the menu.
        void attach (juce::Component&, const juce::String& parameterId);

        [[nodiscard]] juce::PopupMenu buildMenu (const juce::String& parameterId) const;
        void handleMenuResult (const juce::String& parameterId, int result);

        void mouseDown (const juce::MouseEvent&) override;

    private:
        enum MenuIds
        {
            learnId = 1,
            forgetId,
            cancelId
        };

        static constexpr const char* kProperty = "choirsixParameterId";

        PluginProcessor& processor; // non-const: learning changes the MIDI map
    };
} // namespace choirsix::ui
