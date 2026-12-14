#include "MidiLearnMenu.h"

#include "../PluginProcessor.h"

namespace choirsix::ui
{
    MidiLearnMenu::MidiLearnMenu (PluginProcessor& p) : processor (p) {}

    void MidiLearnMenu::attach (juce::Component& component, const juce::String& parameterId)
    {
        jassert (processor.parameterIndex (parameterId) >= 0);
        component.getProperties().set (kProperty, parameterId);
        component.addMouseListener (this, true);
    }

    juce::PopupMenu MidiLearnMenu::buildMenu (const juce::String& parameterId) const
    {
        const int index = processor.parameterIndex (parameterId);
        const auto& learn = processor.getMidiLearn();
        const int cc = learn.getControllerFor (index);
        const bool learningThis = learn.getLearningParameter() == index;

        juce::PopupMenu menu;
        menu.addSectionHeader (processor.getParameters()[index]->getName (64));
        menu.addItem (learnId, learningThis ? "Waiting for a controller..." : "MIDI Learn", ! learningThis);
        menu.addItem (forgetId, cc >= 0 ? "Forget CC " + juce::String (cc) : juce::String ("No controller assigned"), cc >= 0);
        if (learn.getLearningParameter() >= 0)
            menu.addItem (cancelId, "Cancel MIDI Learn");
        return menu;
    }

    void MidiLearnMenu::handleMenuResult (const juce::String& parameterId, int result)
    {
        const int index = processor.parameterIndex (parameterId);
        auto& learn = processor.getMidiLearn();

        if (result == learnId)
            learn.startLearning (index);
        else if (result == forgetId)
            learn.forgetParameter (index);
        else if (result == cancelId)
            learn.cancelLearning();
    }

    void MidiLearnMenu::mouseDown (const juce::MouseEvent& e)
    {
        if (! e.mods.isPopupMenu())
            return;

        // Walk up from the clicked child (e.g. a slider's value box) to the attached control.
        for (auto* c = e.eventComponent; c != nullptr; c = c->getParentComponent())
        {
            if (! c->getProperties().contains (kProperty))
                continue;

            const auto id = c->getProperties()[kProperty].toString();
            buildMenu (id).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (c).withMousePosition(),
                                          [this, id, safe = juce::Component::SafePointer<juce::Component> (c)] (int result)
                                          {
                                              if (safe != nullptr && result != 0)
                                                  handleMenuResult (id, result);
                                          });
            return;
        }
    }
} // namespace choirsix::ui
