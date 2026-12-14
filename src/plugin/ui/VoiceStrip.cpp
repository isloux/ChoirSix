#include "VoiceStrip.h"

#include "../Parameters.h"
#include "Theme.h"

namespace choirsix::ui
{
    VoiceStrip::VoiceStrip (juce::AudioProcessorValueTreeState& s, std::size_t voiceIndex)
        : state (s), voice (voiceIndex), syncParam (s.getParameter (ParamID::voice (voiceIndex, "Sync")))
    {
        const auto colour = voiceColour (voice);

        interval.setColour (juce::Slider::trackColourId, colour);
        interval.setColour (juce::Slider::thumbColourId, colour);
        interval.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 18);
        addAndMakeVisible (interval);
        intervalAttachment = std::make_unique<SliderAttachment> (state, ParamID::voice (voice, "Interval"), interval);

        // Show "+3rd" rather than "2" (set after the attachment, which installs its own text function).
        interval.textFromValueFunction = [this] (double value) { return intervalName (juce::roundToInt (value), currentScale()); };
        interval.valueFromTextFunction = [] (const juce::String& text) { return text.retainCharacters ("-0123456789").getDoubleValue(); };
        interval.updateText();
        intervalLabel.setText ("Interval", juce::dontSendNotification);
        intervalLabel.setColour (juce::Label::textColourId, Colours::textDim);
        intervalLabel.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (intervalLabel);

        setUpKnob (detune, ParamID::voice (voice, "Detune"), "Detune");
        setUpKnob (delay, ParamID::voice (voice, "Delay"), "Delay");
        setUpKnob (level, ParamID::voice (voice, "Level"), "Level");
        setUpKnob (pan, ParamID::voice (voice, "Pan"), "Pan");
        level.slider.setColour (juce::Slider::rotarySliderFillColourId, colour);

        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (ParamID::voice (voice, "Division"))))
            division.addItemList (choice->choices, 1);
        addChildComponent (division);
        divisionAttachment = std::make_unique<ComboAttachment> (state, ParamID::voice (voice, "Division"), division);

        for (auto* b : { &sync, &mute, &solo })
        {
            b->setClickingTogglesState (true);
            addAndMakeVisible (*b);
        }
        mute.setColour (juce::TextButton::buttonOnColourId, Colours::danger);
        solo.setColour (juce::TextButton::buttonOnColourId, Colours::warning);
        mute.setTooltip ("Mute");
        solo.setTooltip ("Solo");
        sync.setTooltip ("Sync the delay to the host tempo");

        syncAttachment = std::make_unique<ButtonAttachment> (state, ParamID::voice (voice, "Sync"), sync);
        muteAttachment = std::make_unique<ButtonAttachment> (state, ParamID::voice (voice, "Mute"), mute);
        soloAttachment = std::make_unique<ButtonAttachment> (state, ParamID::voice (voice, "Solo"), solo);

        timerCallback();
        startTimerHz (10);
    }

    VoiceStrip::~VoiceStrip() { stopTimer(); }

    void VoiceStrip::setUpKnob (Knob& k, const juce::String& paramId, const juce::String& name)
    {
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
        addAndMakeVisible (k.slider);
        k.attachment = std::make_unique<SliderAttachment> (state, paramId, k.slider);
        if (const auto unit = state.getParameter (paramId)->getLabel(); unit.isNotEmpty())
            k.slider.setTextValueSuffix (" " + unit);

        k.label.setText (name, juce::dontSendNotification);
        k.label.setJustificationType (juce::Justification::centred);
        k.label.setColour (juce::Label::textColourId, Colours::textDim);
        addAndMakeVisible (k.label);
    }

    Scale VoiceStrip::currentScale() const
    {
        auto* p = state.getParameter (ParamID::scale);
        return static_cast<Scale> (juce::roundToInt (p->convertFrom0to1 (p->getValue())));
    }

    void VoiceStrip::timerCallback()
    {
        // Interval names depend on the scale (steps are semitones in Chromatic).
        if (const auto s = currentScale(); s != shownScale)
        {
            shownScale = s;
            interval.updateText();
        }

        // Synced voices show a division menu where the delay knob was.
        const bool synced = syncParam->getValue() >= 0.5f;
        // Set both from the parameter every time rather than inferring the current
        // state from one of them (same fix as the editor's loop controls).
        division.setVisible (synced);
        delay.slider.setVisible (! synced);
        delay.label.setText (synced ? "Division" : "Delay", juce::dontSendNotification);
    }

    std::vector<std::pair<juce::Component*, juce::String>> VoiceStrip::getLearnableControls()
    {
        return { { &interval, ParamID::voice (voice, "Interval") },
                 { &detune.slider, ParamID::voice (voice, "Detune") },
                 { &delay.slider, ParamID::voice (voice, "Delay") },
                 { &level.slider, ParamID::voice (voice, "Level") },
                 { &pan.slider, ParamID::voice (voice, "Pan") } };
    }

    void VoiceStrip::setSelected (bool shouldBeSelected)
    {
        if (selected != shouldBeSelected)
        {
            selected = shouldBeSelected;
            repaint();
        }
    }

    void VoiceStrip::mouseDown (const juce::MouseEvent&)
    {
        if (onSelect)
            onSelect();
    }

    void VoiceStrip::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        const auto colour = voiceColour (voice);

        g.setColour (selected ? Colours::panelRaised : Colours::panel);
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (selected ? colour.withAlpha (0.8f) : Colours::outline);
        g.drawRoundedRectangle (bounds, 6.0f, selected ? 1.5f : 1.0f);

        // Header: coloured voice number.
        auto header = getLocalBounds().reduced (8, 6).removeFromTop (22).toFloat();
        const auto badge = header.removeFromLeft (22.0f);
        g.setColour (colour);
        g.fillEllipse (badge.reduced (1.0f));
        g.setColour (Colours::background);
        g.setFont (font (12.0f, true));
        g.drawText (juce::String (static_cast<int> (voice) + 1), badge, juce::Justification::centred, false);

        g.setColour (Colours::text);
        g.setFont (font (13.0f, true));
        g.drawText ("Voice " + juce::String (static_cast<int> (voice) + 1), header.withTrimmedLeft (6.0f),
                    juce::Justification::centredLeft, true);
    }

    void VoiceStrip::resized()
    {
        auto area = getLocalBounds().reduced (8, 6);

        auto header = area.removeFromTop (22);
        solo.setBounds (header.removeFromRight (24));
        header.removeFromRight (4);
        mute.setBounds (header.removeFromRight (24));

        area.removeFromTop (6);
        intervalLabel.setBounds (area.removeFromTop (14));
        interval.setBounds (area.removeFromTop (22));
        area.removeFromTop (4);

        // 2 x 2 knobs, sync button under the delay knob.
        auto syncRow = area.removeFromBottom (22);
        area.removeFromBottom (4);
        const int rowHeight = area.getHeight() / 2;
        auto top = area.removeFromTop (rowHeight);
        auto bottom = area;

        auto place = [] (Knob& k, juce::Rectangle<int> cell)
        {
            k.label.setBounds (cell.removeFromTop (14));
            k.slider.setBounds (cell);
        };

        const int half = top.getWidth() / 2;
        auto delayCell = top.removeFromLeft (half);
        place (delay, delayCell);
        division.setBounds (delayCell.withTrimmedTop (16).withSizeKeepingCentre (delayCell.getWidth() - 6, 24));
        place (detune, top);
        place (level, bottom.removeFromLeft (half));
        place (pan, bottom);

        sync.setBounds (syncRow.removeFromLeft (half).reduced (4, 0));
    }
} // namespace choirsix::ui
