#pragma once

// Tempo-synced delay divisions, ordered from shortest to longest.
// Pure C++23, no JUCE.

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

#include "dsp/Config.hpp"

namespace choirsix
{
    struct NoteDivision
    {
        std::string_view name;
        double quarterNotes; // length in quarter notes (beats in 4/4)
    };

    inline constexpr std::array<NoteDivision, 18> kNoteDivisions { {
        { "1/64", 1.0 / 16.0 },
        { "1/32T", 1.0 / 12.0 },
        { "1/32", 1.0 / 8.0 },
        { "1/16T", 1.0 / 6.0 },
        { "1/32D", 3.0 / 16.0 },
        { "1/16", 1.0 / 4.0 },
        { "1/8T", 1.0 / 3.0 },
        { "1/16D", 3.0 / 8.0 },
        { "1/8", 1.0 / 2.0 },
        { "1/4T", 2.0 / 3.0 },
        { "1/8D", 3.0 / 4.0 },
        { "1/4", 1.0 },
        { "1/2T", 4.0 / 3.0 },
        { "1/4D", 3.0 / 2.0 },
        { "1/2", 2.0 },
        { "1/1T", 8.0 / 3.0 },
        { "1/2D", 3.0 },
        { "1/1", 4.0 },
    } };

    inline constexpr std::size_t kDefaultDivision = 8;      // 1/8
    inline constexpr std::size_t kDefaultLoopDivision = 17; // 1/1

    // Delay time for a division at a tempo, clamped to maxSeconds.
    [[nodiscard]] constexpr double divisionSeconds (std::size_t division, double bpm,
                                                    double maxSeconds = kMaxVoiceDelaySeconds) noexcept
    {
        const auto& d = kNoteDivisions[std::min (division, kNoteDivisions.size() - 1)];
        const double beat = 60.0 / std::clamp (bpm, 20.0, 999.0);
        return std::min (d.quarterNotes * beat, maxSeconds);
    }

    static_assert (kNoteDivisions[kDefaultDivision].name == "1/8");
    static_assert (kNoteDivisions[kDefaultLoopDivision].name == "1/1");

    static_assert ([] {
        for (std::size_t i = 1; i < kNoteDivisions.size(); ++i)
            if (! (kNoteDivisions[i - 1].quarterNotes < kNoteDivisions[i].quarterNotes))
                return false;
        return true;
    }(), "Divisions must be sorted from shortest to longest");
} // namespace choirsix
