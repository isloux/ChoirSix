#include "Theme.h"

namespace choirsix::ui
{
    LookAndFeel::LookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, Colours::background);
        setColour (juce::Label::textColourId, Colours::text);

        setColour (juce::Slider::textBoxTextColourId, Colours::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::rotarySliderFillColourId, Colours::accent);
        setColour (juce::Slider::rotarySliderOutlineColourId, Colours::outline);
        setColour (juce::Slider::thumbColourId, Colours::text);
        setColour (juce::Slider::trackColourId, Colours::accent);
        setColour (juce::Slider::backgroundColourId, Colours::outline);

        setColour (juce::ComboBox::backgroundColourId, Colours::panelRaised);
        setColour (juce::ComboBox::outlineColourId, Colours::outline);
        setColour (juce::ComboBox::textColourId, Colours::text);
        setColour (juce::ComboBox::arrowColourId, Colours::textDim);

        setColour (juce::PopupMenu::backgroundColourId, Colours::panelRaised);
        setColour (juce::PopupMenu::textColourId, Colours::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, Colours::accent.withAlpha (0.25f));
        setColour (juce::PopupMenu::highlightedTextColourId, Colours::text);

        setColour (juce::TextButton::buttonColourId, Colours::panelRaised);
        setColour (juce::TextButton::buttonOnColourId, Colours::accent);
        setColour (juce::TextButton::textColourOffId, Colours::textDim);
        setColour (juce::TextButton::textColourOnId, Colours::background);
    }

    juce::Label* LookAndFeel::createSliderTextBox (juce::Slider& slider)
    {
        // Value readouts: plain text, no box (the knob already frames them).
        auto* label = LookAndFeel_V4::createSliderTextBox (slider);
        label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
        label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
        label->setColour (juce::Label::textColourId, Colours::text);
        label->setColour (juce::TextEditor::outlineColourId, Colours::outline);
        label->setColour (juce::TextEditor::focusedOutlineColourId, Colours::accent);
        label->setColour (juce::TextEditor::backgroundColourId, Colours::panelRaised);
        label->setFont (font (12.0f));
        return label;
    }

    void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                        float rotaryStartAngle, float rotaryEndAngle, juce::Slider& slider)
    {
        const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (3.0f);
        const float radius = std::min (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto centre = bounds.getCentre();
        const float lineWidth = std::max (2.0f, radius * 0.16f);
        const float arcRadius = radius - lineWidth * 0.5f;
        const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

        const auto fill = slider.findColour (juce::Slider::rotarySliderFillColourId);
        const juce::PathStrokeType stroke (lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        juce::Path track;
        track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour (slider.findColour (juce::Slider::rotarySliderOutlineColourId));
        g.strokePath (track, stroke);

        // Bipolar ranges (pan, detune) fill from the centre; others from the start.
        const auto& range = slider.getRange();
        const bool bipolar = range.getStart() < 0.0 && range.getEnd() > 0.0;
        const float from = bipolar ? rotaryStartAngle + 0.5f * (rotaryEndAngle - rotaryStartAngle) : rotaryStartAngle;

        if (slider.isEnabled() && std::abs (angle - from) > 0.001f)
        {
            juce::Path value;
            value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, std::min (from, angle), std::max (from, angle), true);
            g.setColour (fill);
            g.strokePath (value, stroke);
        }

        const auto tip = centre.getPointOnCircumference (arcRadius - lineWidth * 1.2f, angle);
        g.setColour (slider.isEnabled() ? Colours::text : Colours::textDim);
        g.drawLine ({ centre.getPointOnCircumference (arcRadius * 0.25f, angle), tip }, lineWidth * 0.8f);
    }

    void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
                                            bool isMouseOverButton, bool isButtonDown)
    {
        const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const float corner = std::min (5.0f, bounds.getHeight() * 0.3f);

        auto colour = button.getToggleState() ? button.findColour (juce::TextButton::buttonOnColourId) : backgroundColour;
        if (isButtonDown)
            colour = colour.darker (0.2f);
        else if (isMouseOverButton)
            colour = colour.brighter (0.08f);

        g.setColour (colour);
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (Colours::outline);
        g.drawRoundedRectangle (bounds, corner, 1.0f);
    }
} // namespace choirsix::ui
