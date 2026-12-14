#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <array>

#include "dsp/Config.hpp"
#include "dsp/DiatonicMapper.hpp"

using namespace choirsix;

namespace
{
    // Independent reference: walk the chromatic line one semitone at a time,
    // counting scale notes, until `steps` of them have been passed.
    int referenceTarget (int scaleNote, int key, Scale scale, int steps)
    {
        int n = scaleNote;
        const int dir = steps >= 0 ? 1 : -1;
        for (int remaining = std::abs (steps); remaining > 0;)
        {
            n += dir;
            if (isInScale (n, key, scale))
                --remaining;
        }
        return n;
    }

    int scaleNoteAtOrBelow (int note, int key, Scale scale)
    {
        while (! isInScale (note, key, scale))
            --note;
        return note;
    }
} // namespace

TEST_CASE ("Diatonic shift: every key, scale, input note and interval", "[diatonic]")
{
    const auto scale = static_cast<Scale> (GENERATE (Catch::Generators::range (0, static_cast<int> (kScaleNames.size()))));
    const auto scaleSize = patternFor (scale).size;

    for (int key = 0; key < 12; ++key)
        for (int note = 36; note <= 84; ++note)
            for (int steps = -kMaxScaleSteps; steps <= kMaxScaleSteps; ++steps)
            {
                const int shift = diatonicShift (note, key, scale, steps);
                const int target = note + shift;
                const int anchor = scaleNoteAtOrBelow (note, key, scale);

                INFO ("key " << kKeyNames[static_cast<std::size_t> (key)] << ", scale " << kScaleNames[static_cast<std::size_t> (scale)]
                             << ", note " << note << ", steps " << steps << " -> shift " << shift);

                // Lands on a scale note, exactly `steps` scale notes away from the
                // input (or from the scale note just below an out-of-scale input).
                REQUIRE (isInScale (target, key, scale));
                REQUIRE (target == referenceTarget (anchor, key, scale, steps));

                // Whole octaves of scale steps are whole octaves of semitones.
                if (steps % scaleSize == 0)
                    REQUIRE (target - anchor == 12 * (steps / scaleSize));
            }
}

TEST_CASE ("Diatonic shift: musical spot checks", "[diatonic]")
{
    // Thirds above the C major scale: C E, D F, E G, F A, G B, A C, B D.
    constexpr int cMajor[] = { 60, 62, 64, 65, 67, 69, 71 };
    constexpr int thirds[] = { 4, 3, 3, 4, 4, 3, 3 };
    for (std::size_t i = 0; i < 7; ++i)
        CHECK (diatonicShift (cMajor[i], 0, Scale::Ionian, 2) == thirds[i]);

    // A Aeolian (natural minor): a third above E is G (+3).
    CHECK (diatonicShift (64, 9, Scale::Aeolian, 2) == 3);

    // Fifth below (-4 steps) in G major: D -> G (-7), C -> F# (-6).
    CHECK (diatonicShift (62, 7, Scale::Ionian, -4) == -7);
    CHECK (diatonicShift (60, 7, Scale::Ionian, -4) == -6);

    // Fourth below (-3 steps) in G major: D -> A (-5), but F# -> C (-6): C# is
    // not in the key, so the diatonic fourth below F# is a tritone.
    CHECK (diatonicShift (62, 7, Scale::Ionian, -3) == -5);
    CHECK (diatonicShift (66, 7, Scale::Ionian, -3) == -6);
}

TEST_CASE ("Modes: each one is the major scale started on its own degree", "[diatonic][modes]")
{
    // Where each mode starts within C major: C D E F G A B.
    constexpr std::array<int, 7> start { 0, 2, 4, 5, 7, 9, 11 };

    for (int m = 0; m < 7; ++m)
    {
        const auto mode = static_cast<Scale> (m);
        INFO (kScaleNames[static_cast<std::size_t> (m)] << " on " << kKeyNames[static_cast<std::size_t> (start[static_cast<std::size_t> (m)])]);
        CHECK (patternFor (mode).size == 7);

        // Same notes as C major ...
        for (int n = 36; n < 84; ++n)
            CHECK (isInScale (n, start[static_cast<std::size_t> (m)], mode) == isInScale (n, 0, Scale::Ionian));

        // ... so the same diatonic harmony: a third above any white key is the same note in either view.
        for (int n = 48; n < 72; ++n)
            if (isInScale (n, 0, Scale::Ionian))
                CHECK (diatonicShift (n, start[static_cast<std::size_t> (m)], mode, 2) == diatonicShift (n, 0, Scale::Ionian, 2));
    }
}

TEST_CASE ("Modes: characteristic intervals from the root", "[diatonic][modes]")
{
    // Semitones from the root up to each degree (2nd .. 7th) of each mode, on C.
    struct Expect { Scale mode; std::array<int, 6> degrees; };
    const std::array<Expect, 7> expected { {
        { Scale::Ionian,     { 2, 4, 5, 7, 9, 11 } },
        { Scale::Dorian,     { 2, 3, 5, 7, 9, 10 } }, // minor 3rd, major 6th
        { Scale::Phrygian,   { 1, 3, 5, 7, 8, 10 } }, // minor 2nd
        { Scale::Lydian,     { 2, 4, 6, 7, 9, 11 } }, // augmented 4th
        { Scale::Mixolydian, { 2, 4, 5, 7, 9, 10 } }, // minor 7th
        { Scale::Aeolian,    { 2, 3, 5, 7, 8, 10 } }, // natural minor
        { Scale::Locrian,    { 1, 3, 5, 6, 8, 10 } }, // diminished 5th
    } };

    for (const auto& e : expected)
        for (int step = 1; step <= 6; ++step)
        {
            INFO (kScaleNames[static_cast<std::size_t> (e.mode)] << ", " << step << " steps above C");
            CHECK (diatonicShift (60, 0, e.mode, step) == e.degrees[static_cast<std::size_t> (step - 1)]);
        }

    // A few in other keys: E Phrygian 2nd = F, G Mixolydian 7th = F, B Locrian 5th = F.
    CHECK (diatonicShift (64, 4, Scale::Phrygian, 1) == 1);
    CHECK (diatonicShift (67, 7, Scale::Mixolydian, 6) == 10);
    CHECK (diatonicShift (71, 11, Scale::Locrian, 4) == 6);
}