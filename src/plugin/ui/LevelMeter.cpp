#include "LevelMeter.h"

#include "Theme.h"

namespace choirsix::ui
{
    LevelMeter::LevelMeter (std::atomic<float>& source, juce::String label)
        : peakSource (source), name (std::move (label))
    {
        setInterceptsMouseClicks (false, false);
        startTimerHz (30);
    }

    void LevelMeter::timerCallback()
    {
        const float peak = peakSource.exchange (0.0f, std::memory_order_relaxed);
        const float db = peak > 0.0f ? std::max (kMinDb, 20.0f * std::log10 (peak)) : kMinDb;

        // Instant attack, about 20 dB/s release.
        levelDb = std::max (db, levelDb - 0.7f);
        levelDb = std::max (levelDb, kMinDb);

        if (db >= holdDb)
        {
            holdDb = db;
            holdFrames = 45; // 1.5 s
        }
        else if (--holdFrames <= 0)
        {
            holdDb = std::max (kMinDb, holdDb - 1.0f);
        }

        repaint();
    }

    void LevelMeter::paint (juce::Graphics& g)
    {
        auto area = getLocalBounds().toFloat();
        const auto labelArea = area.removeFromBottom (14.0f);
        const auto bar = area.reduced (1.0f);

        g.setColour (Colours::panelRaised);
        g.fillRoundedRectangle (bar, 2.0f);

        const float filled = dbToProportion (levelDb);
        if (filled > 0.0f)
        {
            juce::ColourGradient gradient (Colours::accent, bar.getBottomLeft(), Colours::danger, bar.getTopLeft(), false);
            gradient.addColour (dbToProportion (-12.0f), Colours::accent);
            gradient.addColour (dbToProportion (-3.0f), Colours::warning);
            g.setGradientFill (gradient);
            g.fillRoundedRectangle (bar.withTop (bar.getBottom() - bar.getHeight() * filled), 2.0f);
        }

        if (holdDb > kMinDb)
        {
            const float y = bar.getBottom() - bar.getHeight() * dbToProportion (holdDb);
            g.setColour (holdDb > 0.0f ? Colours::danger : Colours::text);
            g.fillRect (juce::Rectangle<float> (bar.getX(), y - 1.0f, bar.getWidth(), 2.0f));
        }

        // 0 dB mark.
        g.setColour (Colours::textDim.withAlpha (0.6f));
        const float zero = bar.getBottom() - bar.getHeight() * dbToProportion (0.0f);
        g.drawHorizontalLine (juce::roundToInt (zero), bar.getX(), bar.getRight());

        g.setColour (Colours::textDim);
        g.setFont (font (10.5f));
        g.drawText (name, labelArea, juce::Justification::centred, false);
    }
} // namespace choirsix::ui
