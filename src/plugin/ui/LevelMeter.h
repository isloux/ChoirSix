#pragma once

// Vertical peak meter with a short hold. The audio thread publishes peaks
// through an atomic. The meter takes (and resets) the peak at 30 Hz.

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>

namespace choirsix::ui
{
    class LevelMeter final : public juce::Component, private juce::Timer
    {
    public:
        static constexpr float kMinDb = -60.0f;
        static constexpr float kMaxDb = 6.0f;

        LevelMeter (std::atomic<float>& source, juce::String label);

        void paint (juce::Graphics&) override;

        [[nodiscard]] float getDisplayedDb() const noexcept { return levelDb; }

    private:
        void timerCallback() override;

        [[nodiscard]] float dbToProportion (float db) const noexcept { return juce::jlimit (0.0f, 1.0f, (db - kMinDb) / (kMaxDb - kMinDb)); }

        std::atomic<float>& peakSource;
        juce::String name;
        float levelDb = kMinDb, holdDb = kMinDb;
        int holdFrames = 0;
    };
} // namespace choirsix::ui
