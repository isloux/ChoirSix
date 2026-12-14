#pragma once

// Preset selector: [<] [ name v ] [>] [Save]. The name button opens a menu
// with the factory and user presets, Save As, Delete and Show Folder.

#include <juce_gui_basics/juce_gui_basics.h>

namespace choirsix
{
    class PluginProcessor;
}

namespace choirsix::ui
{
    class PresetBar final : public juce::Component, private juce::Timer
    {
    public:
        explicit PresetBar (PluginProcessor&);
        ~PresetBar() override;

        void resized() override;

        // For tests: the menu that the name button shows.
        [[nodiscard]] juce::PopupMenu buildMenu();
        void handleMenuResult (int result);

    private:
        enum MenuIds
        {
            saveAsId = 1,
            deleteId,
            showFolderId,
            firstPresetId = 100
        };

        void timerCallback() override;
        void showSaveDialog();

        PluginProcessor& processor;
        juce::TextButton previous { "<" }, next { ">" }, name, save { "Save" };
        std::unique_ptr<juce::AlertWindow> saveDialog;
    };
} // namespace choirsix::ui
