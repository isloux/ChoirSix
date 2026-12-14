#include "PluginEditor.h"

namespace choirsix
{
    PluginEditor::PluginEditor (PluginProcessor& p)
        : AudioProcessorEditor (p),
          processor (p),
          midiLearnMenu (p),
          presetBar (p),
          inputMeter (p.getMeters().input, "In"),
          outputLeftMeter (p.getMeters().outLeft, "L"),
          outputRightMeter (p.getMeters().outRight, "R"),
          grid (p.getState(), [&p] { return p.getTrackedNote(); }, [&p] { return p.getLastBpm(); }, [&p] { return p.getEffectiveKey(); })
    {
        setLookAndFeel (&lookAndFeel);

        setUpChoice (key, ParamID::key, "Key");
        setUpChoice (scale, ParamID::scale, "Scale");
        setUpChoice (loopDivision, ParamID::loopDivision, "Loop Division");

        setUpKnob (mix, ParamID::mix, "Mix");
        setUpKnob (feedback, ParamID::feedback, "Feedback");
        setUpKnob (loopDelay, ParamID::loopDelay, "Loop Delay");
        setUpKnob (loopFeedback, ParamID::loopFeedback, "Loop Fdbk");
        setUpKnob (output, ParamID::outputGain, "Output");

        loopSync.setClickingTogglesState (true);
        loopSync.setTooltip ("Sync the loop delay to the host tempo");
        addAndMakeVisible (loopSync);
        loopSyncAttachment = std::make_unique<ButtonAttachment> (p.getState(), ParamID::loopSync, loopSync);

        noteDisplay.setJustificationType (juce::Justification::centred);
        noteDisplay.setFont (ui::font (22.0f, true));
        noteDisplay.setColour (juce::Label::textColourId, ui::Colours::accent);
        noteDisplay.setTooltip ("Detected input note");
        addAndMakeVisible (noteDisplay);

        addAndMakeVisible (presetBar);

        midiKey.setClickingTogglesState (true);
        midiKey.setTooltip ("Set the key from incoming MIDI notes (the root of the last note played)");
        addAndMakeVisible (midiKey);
        midiKeyAttachment = std::make_unique<ButtonAttachment> (p.getState(), ParamID::midiKey, midiKey);

        status.setJustificationType (juce::Justification::centredRight);
        status.setColour (juce::Label::textColourId, ui::Colours::accent);
        addAndMakeVisible (status);

        addAndMakeVisible (inputMeter);
        addAndMakeVisible (outputLeftMeter);
        addAndMakeVisible (outputRightMeter);

        addAndMakeVisible (grid);
        grid.onVoiceSelected = [this] (int v) { selectVoice (v); };

        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            strips[v] = std::make_unique<ui::VoiceStrip> (p.getState(), v);
            strips[v]->onSelect = [this, v] { selectVoice (static_cast<int> (v)); };
            addAndMakeVisible (*strips[v]);
        }
        selectVoice (0);

        // Right-click any continuous control for MIDI learn.
        midiLearnMenu.attach (mix.slider, ParamID::mix);
        midiLearnMenu.attach (feedback.slider, ParamID::feedback);
        midiLearnMenu.attach (loopDelay.slider, ParamID::loopDelay);
        midiLearnMenu.attach (loopFeedback.slider, ParamID::loopFeedback);
        midiLearnMenu.attach (output.slider, ParamID::outputGain);
        for (auto& strip : strips)
            for (auto& [component, id] : strip->getLearnableControls())
                midiLearnMenu.attach (*component, id);

        // Child sliders built their value boxes with the default look-and-feel
        // (before they had a parent). Re-send the change so every child rebuilds
        // with ours.
        sendLookAndFeelChange();

        setResizable (true, true);
        setResizeLimits (kMinWidth, kMinHeight, kMaxWidth, kMaxHeight);
        setSize (kDefaultWidth, kDefaultHeight);

        timerCallback();
        startTimerHz (15);
    }

    PluginEditor::~PluginEditor()
    {
        stopTimer();
        setLookAndFeel (nullptr);
    }

    void PluginEditor::setUpKnob (Knob& k, const char* paramId, const juce::String& name)
    {
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 16);
        addAndMakeVisible (k.slider);
        k.attachment = std::make_unique<SliderAttachment> (processor.getState(), paramId, k.slider);
        if (const auto unit = processor.getState().getParameter (paramId)->getLabel(); unit.isNotEmpty())
            k.slider.setTextValueSuffix (unit == "%" ? unit : " " + unit);
        k.label.setText (name, juce::dontSendNotification);
        k.label.setJustificationType (juce::Justification::centred);
        k.label.setColour (juce::Label::textColourId, ui::Colours::textDim);
        addAndMakeVisible (k.label);
    }

    void PluginEditor::setUpChoice (Choice& c, const char* paramId, const juce::String& name)
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.getState().getParameter (paramId)))
            c.box.addItemList (choice->choices, 1);
        addAndMakeVisible (c.box);
        c.attachment = std::make_unique<ComboAttachment> (processor.getState(), paramId, c.box);
        c.label.setText (name, juce::dontSendNotification);
        c.label.setJustificationType (juce::Justification::centredLeft);
        c.label.setColour (juce::Label::textColourId, ui::Colours::textDim);
        addAndMakeVisible (c.label);
    }

    void PluginEditor::selectVoice (int voice)
    {
        grid.setSelectedVoice (voice);
        for (std::size_t v = 0; v < kNumVoices; ++v)
            strips[v]->setSelected (static_cast<int> (v) == voice);
    }

    void PluginEditor::timerCallback()
    {
        const int note = processor.getTrackedNote();
        noteDisplay.setText (note >= 0 ? ui::noteName (note) : juce::String ("-"), juce::dontSendNotification);

        // Status: MIDI learn in progress, or the key coming from MIDI.
        juce::String text;
        if (const int learning = processor.getMidiLearn().getLearningParameter(); learning >= 0)
            text = "MIDI Learn: move a controller for " + processor.getParameters()[learning]->getName (64);
        else if (processor.isKeyFromMidi())
            text = "Key from MIDI: " + juce::String (kKeyNames[static_cast<std::size_t> (processor.getEffectiveKey())].data());
        if (status.getText() != text)
            status.setText (text, juce::dontSendNotification);

        // The loop shows a division menu or a time knob, depending on sync.
        // Set all four from the parameter every time. (Inferring the current state
        // from the menu alone missed the case where the window opens with Sync
        // already on: the menu was visible, so the knob was never hidden.)
        // setVisible() does nothing when the visibility doesn't change.
        const bool synced = processor.getState().getParameter (ParamID::loopSync)->getValue() >= 0.5f;
        loopDivision.box.setVisible (synced);
        loopDivision.label.setVisible (synced);
        loopDelay.slider.setVisible (! synced);
        loopDelay.label.setVisible (! synced);
    }

    juce::Rectangle<int> PluginEditor::topBarBounds() const
    {
        return getLocalBounds().removeFromTop (kTopBarHeight).reduced (10, 0).withTrimmedTop (6);
    }

    juce::Rectangle<int> PluginEditor::headerBounds() const
    {
        auto area = getLocalBounds().withTrimmedTop (kTopBarHeight);
        return area.removeFromTop (juce::roundToInt (static_cast<float> (getHeight()) * 0.15f)).reduced (10, 8);
    }

    void PluginEditor::paint (juce::Graphics& g)
    {
        g.fillAll (ui::Colours::background);

        // Wordmark in the top bar.
        auto title = topBarBounds().toFloat().removeFromLeft (260.0f);
        // Sized from the measured text, so the name never gets cut off.
        const juce::String productName { JucePlugin_Name };
        const auto nameFont = ui::font (19.0f, true);
        g.setColour (ui::Colours::text);
        g.setFont (nameFont);
        g.drawText (productName, title.removeFromLeft (juce::GlyphArrangement::getStringWidth (nameFont, productName) + 10.0f),
                    juce::Justification::centredLeft, false);
        g.setColour (ui::Colours::textDim);
        g.setFont (ui::font (11.0f));
        g.drawText ("SUBTERRA SOFTWARE", title, juce::Justification::centredLeft, false);

        const auto header = headerBounds().toFloat();
        g.setColour (ui::Colours::panel);
        g.fillRoundedRectangle (header, 6.0f);
        g.setColour (ui::Colours::outline);
        g.drawRoundedRectangle (header.reduced (0.5f), 6.0f, 1.0f);
    }

    void PluginEditor::resized()
    {
        // ---- Top bar ------------------------------------------------------------
        auto top = topBarBounds();
        presetBar.setBounds (top.withSizeKeepingCentre (std::min (420, top.getWidth() / 2), 28));
        auto right = top.removeFromRight (top.getRight() - presetBar.getRight() - 12);
        midiKey.setBounds (right.removeFromRight (84).withSizeKeepingCentre (84, 26));
        right.removeFromRight (8);
        status.setBounds (right);

        auto area = getLocalBounds().withTrimmedTop (headerBounds().getBottom());
        // ---- Header -----------------------------------------------------------
        auto header = headerBounds().reduced (14, 6);

        auto meters = header.removeFromRight (78);
        const int meterWidth = meters.getWidth() / 3;
        inputMeter.setBounds (meters.removeFromLeft (meterWidth).reduced (3, 0));
        outputLeftMeter.setBounds (meters.removeFromLeft (meterWidth).reduced (3, 0));
        outputRightMeter.setBounds (meters.reduced (3, 0));
        header.removeFromRight (10);

        noteDisplay.setBounds (header.removeFromRight (70));
        header.removeFromRight (6);

        auto choiceColumn = [] (Choice& c, juce::Rectangle<int> cell)
        {
            c.label.setBounds (cell.removeFromTop (16));
            c.box.setBounds (cell.removeFromTop (26));
        };
        auto choices = header.removeFromLeft (220);
        choiceColumn (key, choices.removeFromLeft (80).withTrimmedRight (8));
        choiceColumn (scale, choices);
        header.removeFromLeft (14);

        const int knobWidth = std::min (86, header.getWidth() / 6);
        auto knobCell = [&] (Knob& k)
        {
            auto cell = header.removeFromLeft (knobWidth);
            k.label.setBounds (cell.removeFromTop (14));
            k.slider.setBounds (cell);
        };
        knobCell (mix);
        knobCell (feedback);

        auto loopCell = header.removeFromLeft (knobWidth);
        loopDelay.label.setBounds (loopCell.withHeight (14));
        loopDelay.slider.setBounds (loopCell.withTrimmedTop (14));
        loopDivision.label.setBounds (loopCell.withHeight (14));
        loopDivision.box.setBounds (loopCell.withTrimmedTop (18).withHeight (26).reduced (2, 0));

        auto syncCell = header.removeFromLeft (56);
        loopSync.setBounds (syncCell.withSizeKeepingCentre (50, 24));

        knobCell (loopFeedback);
        knobCell (output);

        // ---- Grid and strips ------------------------------------------------------
        area.reduce (10, 0);
        area.removeFromBottom (10);
        const int stripsHeight = juce::roundToInt (static_cast<float> (area.getHeight()) * 0.36f);
        auto stripArea = area.removeFromBottom (stripsHeight);
        area.removeFromBottom (8);
        grid.setBounds (area);

        const int stripWidth = stripArea.getWidth() / static_cast<int> (kNumVoices);
        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            auto cell = v + 1 == kNumVoices ? stripArea : stripArea.removeFromLeft (stripWidth);
            strips[v]->setBounds (cell.withTrimmedLeft (v == 0 ? 0 : 4));
        }
    }
} // namespace choirsix
