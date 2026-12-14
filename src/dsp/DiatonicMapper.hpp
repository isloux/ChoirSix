#pragma once

// Diatonic interval maths: which chromatic shift moves an input note by N
// scale steps in a given key and scale. Everything is constexpr, so it can
// be checked at compile time. Pure C++23, no JUCE.

#include <array>
#include <cmath>
#include <string_view>

namespace choirsix
{
    // The seven diatonic modes, then Chromatic. The Key sets the mode's own root:
    // Key D + Dorian is D Dorian (the white keys from D). The order is the order of
    // the modes on the degrees of the major scale, and is also the parameter's order.
    enum class Scale : int
    {
        Ionian,     // major
        Dorian,
        Phrygian,
        Lydian,
        Mixolydian,
        Aeolian,    // natural minor
        Locrian,
        Chromatic
    };

    inline constexpr std::array<std::string_view, 8> kScaleNames {
        "Ionian", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Aeolian", "Locrian", "Chromatic"
    };
    inline constexpr std::array<std::string_view, 12> kKeyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    struct ScalePattern
    {
        std::array<int, 12> pitchClasses {}; // semitones above the tonic, ascending
        int size = 0;
    };

    [[nodiscard]] constexpr ScalePattern patternFor (Scale scale) noexcept
    {
        switch (scale)
        {
            case Scale::Ionian:     return { { 0, 2, 4, 5, 7, 9, 11 }, 7 };
            case Scale::Dorian:     return { { 0, 2, 3, 5, 7, 9, 10 }, 7 };
            case Scale::Phrygian:   return { { 0, 1, 3, 5, 7, 8, 10 }, 7 };
            case Scale::Lydian:     return { { 0, 2, 4, 6, 7, 9, 11 }, 7 };
            case Scale::Mixolydian: return { { 0, 2, 4, 5, 7, 9, 10 }, 7 };
            case Scale::Aeolian:    return { { 0, 2, 3, 5, 7, 8, 10 }, 7 };
            case Scale::Locrian:    return { { 0, 1, 3, 5, 6, 8, 10 }, 7 };
            case Scale::Chromatic:  return { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, 12 };
        }
        return { { 0, 2, 4, 5, 7, 9, 11 }, 7 };
    }

    [[nodiscard]] constexpr int floorDiv (int a, int b) noexcept
    {
        const int q = a / b;
        return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
    }

    [[nodiscard]] constexpr int floorMod (int a, int b) noexcept { return a - b * floorDiv (a, b); }

    [[nodiscard]] constexpr bool isInScale (int midiNote, int key, Scale scale) noexcept
    {
        const auto p = patternFor (scale);
        const int pc = floorMod (midiNote - key, 12);
        for (int i = 0; i < p.size; ++i)
            if (p.pitchClasses[static_cast<std::size_t> (i)] == pc)
                return true;
        return false;
    }

    // Chromatic shift (semitones) that moves inputNote by `steps` scale degrees.
    // An input note outside the scale counts as the scale degree just below it,
    // so the harmony always lands on a scale note.
    // key: 0 = C ... 11 = B.
    [[nodiscard]] constexpr int diatonicShift (int inputNote, int key, Scale scale, int steps) noexcept
    {
        const auto p = patternFor (scale);
        const int rel = inputNote - key;
        const int octave = floorDiv (rel, 12);
        const int pc = floorMod (rel, 12);

        int degree = 0;
        for (int i = 0; i < p.size; ++i)
            if (p.pitchClasses[static_cast<std::size_t> (i)] <= pc)
                degree = i;

        const int target = octave * p.size + degree + steps;
        const int targetOctave = floorDiv (target, p.size);
        const int targetDegree = floorMod (target, p.size);

        return key + 12 * targetOctave + p.pitchClasses[static_cast<std::size_t> (targetDegree)] - inputNote;
    }

    [[nodiscard]] inline double frequencyToMidi (double hz) noexcept { return 69.0 + 12.0 * std::log2 (hz / 440.0); }
    [[nodiscard]] inline double midiToFrequency (double note) noexcept { return 440.0 * std::exp2 ((note - 69.0) / 12.0); }

    // Compile-time spot checks (exhaustive checks are in the unit tests).
    static_assert (diatonicShift (64, 0, Scale::Ionian, 2) == 3);     // E -> G in C Ionian (major)
    static_assert (diatonicShift (60, 0, Scale::Ionian, 2) == 4);     // C -> E
    static_assert (diatonicShift (69, 9, Scale::Aeolian, 2) == 3);    // A -> C in A Aeolian (natural minor)
    static_assert (diatonicShift (65, 2, Scale::Dorian, 2) == 4);     // F -> A in D Dorian
    static_assert (diatonicShift (65, 5, Scale::Lydian, 3) == 6);     // F -> B in F Lydian (the raised 4th)
    static_assert (diatonicShift (60, 0, Scale::Ionian, -7) == -12);  // down one octave
    static_assert (diatonicShift (61, 0, Scale::Ionian, 2) == 3);     // C# counts as C -> E
    static_assert (diatonicShift (60, 0, Scale::Chromatic, 7) == 7);  // chromatic = semitones

    // Each mode is the major scale started on one of its degrees.
    static_assert ([] {
        constexpr std::array<int, 7> degreeOffsets { 0, 2, 4, 5, 7, 9, 11 }; // where each mode starts in C major
        for (int m = 0; m < 7; ++m)
            for (int n = 0; n < 24; ++n)
                if (isInScale (n, degreeOffsets[static_cast<std::size_t> (m)], static_cast<Scale> (m)) != isInScale (n, 0, Scale::Ionian))
                    return false;
        return true;
    }(), "Every diatonic mode must contain exactly the notes of the major scale, rotated");
} // namespace choirsix
