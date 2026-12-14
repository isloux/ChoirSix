#include "PresetBar.h"

#include "../PluginProcessor.h"
#include "Theme.h"

namespace choirsix::ui
{
    PresetBar::PresetBar (PluginProcessor& p) : processor (p)
    {
        previous.setTooltip ("Previous preset");
        next.setTooltip ("Next preset");
        save.setTooltip ("Save the current settings as a user preset");
        name.setTooltip ("Choose a preset");

        previous.onClick = [this] { processor.stepPreset (-1); timerCallback(); };
        next.onClick = [this] { processor.stepPreset (1); timerCallback(); };
        save.onClick = [this] { showSaveDialog(); };
        name.onClick = [this]
        {
            buildMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&name),
                                       [safe = juce::Component::SafePointer<PresetBar> (this)] (int result)
                                       {
                                           if (safe != nullptr)
                                               safe->handleMenuResult (result);
                                       });
        };

        for (auto* b : { &previous, &name, &next, &save })
            addAndMakeVisible (*b);

        timerCallback();
        startTimerHz (10);
    }

    PresetBar::~PresetBar() { stopTimer(); }

    void PresetBar::timerCallback()
    {
        if (name.getButtonText() != processor.getPresetName())
            name.setButtonText (processor.getPresetName());
    }

    juce::PopupMenu PresetBar::buildMenu()
    {
        const auto entries = processor.getPresetEntries();
        const auto current = processor.getPresetName();

        juce::PopupMenu menu;
        menu.addSectionHeader ("Factory");
        bool userHeader = false;
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].factoryIndex < 0 && ! userHeader)
            {
                menu.addSectionHeader ("User");
                userHeader = true;
            }
            menu.addItem (firstPresetId + static_cast<int> (i), entries[i].name, true, entries[i].name == current);
        }
        if (! userHeader)
            menu.addItem (-1, "(no user presets yet)", false);

        const bool currentIsUser = std::ranges::any_of (entries, [&] (const auto& e) { return e.factoryIndex < 0 && e.name == current; });

        menu.addSeparator();
        menu.addItem (saveAsId, "Save As...");
        menu.addItem (deleteId, "Delete \"" + current + "\"", currentIsUser);
        menu.addItem (showFolderId, "Show Preset Folder");
        return menu;
    }

    void PresetBar::handleMenuResult (int result)
    {
        if (result == saveAsId)
            showSaveDialog();
        else if (result == showFolderId)
        {
            const auto folder = processor.getPresetFiles().getFolder();
            folder.createDirectory();
            folder.revealToUser();
        }
        else if (result == deleteId)
        {
            for (const auto& e : processor.getPresetEntries())
                if (e.factoryIndex < 0 && e.name == processor.getPresetName())
                    processor.getPresetFiles().remove (e.file);
        }
        else if (result >= firstPresetId)
        {
            const auto entries = processor.getPresetEntries();
            const auto index = static_cast<std::size_t> (result - firstPresetId);
            if (index < entries.size())
                processor.loadPresetEntry (entries[index]);
        }
        timerCallback();
    }

    void PresetBar::showSaveDialog()
    {
        saveDialog = std::make_unique<juce::AlertWindow> ("Save Preset", "Name for the new user preset:", juce::MessageBoxIconType::NoIcon, this);
        saveDialog->addTextEditor ("name", processor.getPresetName());
        saveDialog->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        saveDialog->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

        saveDialog->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<PresetBar> (this)] (int result)
        {
            if (safe == nullptr || safe->saveDialog == nullptr)
                return;
            if (result == 1)
            {
                const auto text = safe->saveDialog->getTextEditorContents ("name");
                if (PresetFiles::sanitiseName (text).isNotEmpty())
                    safe->processor.saveUserPreset (text);
            }
            safe->saveDialog.reset();
            safe->timerCallback();
        }), false);
    }

    void PresetBar::resized()
    {
        auto area = getLocalBounds();
        previous.setBounds (area.removeFromLeft (28));
        area.removeFromLeft (4);
        save.setBounds (area.removeFromRight (56));
        area.removeFromRight (4);
        next.setBounds (area.removeFromRight (28));
        area.removeFromRight (4);
        name.setBounds (area);
    }
} // namespace choirsix::ui
