#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

#include "TestUtils.hpp"
#include "dsp/HarmonizerEngine.hpp"

using namespace choirsix;
using namespace choirsix::test;

// End-to-end: detector -> note tracker -> diatonic mapper -> synchronous shifter.
// A scale is "sung" (legato, continuous phase) and each harmony note is
// measured in the steady part of its segment.

namespace
{
    constexpr double kSr = 48000.0;
    constexpr double kNoteSeconds = 0.4;
    // Measure from 150 ms into each note (detector + tracker + shifter delay
    // and ratio glide) until 20 ms before the next one.
    constexpr double kMeasureFrom = 0.15, kMeasureTo = 0.38;

    struct Case
    {
        int key;
        Scale scale;
        int steps;
    };

    void checkHarmonisedScale (const Case& c, Wave wave)
    {
        // Two octaves of the scale, from the tonic in octave 3 upwards.
        std::vector<int> notes;
        for (int n = 48 + c.key; notes.size() < 15; ++n)
            if (isInScale (n, c.key, c.scale))
                notes.push_back (n);

        std::vector<double> freqs;
        for (const int n : notes)
            freqs.push_back (midiToFrequency (n));

        const auto input = noteSequence (freqs, kNoteSeconds, kSr, wave);

        HarmonizerEngine engine;
        engine.prepare (kSr);
        engine.setKey (c.key);
        engine.setScale (c.scale);
        engine.setVoiceInterval (0, c.steps);
        engine.setVoiceMute (0, false);

        std::vector<float> output (input.size()), right (input.size()); // centre pan: left == right
        constexpr std::size_t block = 256;
        std::vector<int> trackedAtEnd (notes.size(), NoteTracker::kNoNote);

        const auto perNote = static_cast<std::size_t> (kNoteSeconds * kSr);
        for (std::size_t start = 0; start < input.size(); start += block)
        {
            const auto n = std::min (block, input.size() - start);
            engine.process (input.data() + start, output.data() + start, right.data() + start, n);

            const auto end = start + n;
            if (end % perNote < block && end >= perNote)
                trackedAtEnd[end / perNote - 1] = engine.getTrackedNote();
        }

        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            const int expectedShift = diatonicShift (notes[i], c.key, c.scale, c.steps);
            const double expectedHz = midiToFrequency (notes[i] + expectedShift);

            const auto from = i * perNote + static_cast<std::size_t> (kMeasureFrom * kSr);
            const auto to = i * perNote + static_cast<std::size_t> (kMeasureTo * kSr);
            const std::span<const float> segment { output.begin() + static_cast<std::ptrdiff_t> (from),
                                                   output.begin() + static_cast<std::ptrdiff_t> (to) };
            const double cents = centsBetween (medianOf (shortTermPitches (segment, kSr, expectedHz)), expectedHz);

            INFO ((wave == Wave::Sine ? "sine" : "saw") << ", key " << kKeyNames[static_cast<std::size_t> (c.key)] << " "
                  << kScaleNames[static_cast<std::size_t> (c.scale)] << ", steps " << c.steps << ": input note " << notes[i]
                  << ", tracked " << trackedAtEnd[i] << ", expected +" << expectedShift << " st, error " << cents << " cents");
            CHECK (trackedAtEnd[i] == notes[i]);
            CHECK (std::abs (cents) <= 5.0);
        }
    }
} // namespace

TEST_CASE ("Engine: a sung scale is harmonised to the right notes", "[engine]")
{
    const auto wave = GENERATE (Wave::Saw, Wave::Sine);
    const auto c = GENERATE (Case { 0, Scale::Ionian, 2 },         // thirds above, C Ionian (major)
                             Case { 0, Scale::Ionian, -3 },        // fourths below
                             Case { 9, Scale::Aeolian, 4 },        // fifths above, A Aeolian (natural minor)
                             Case { 2, Scale::Dorian, 2 },         // thirds above, D Dorian
                             Case { 5, Scale::Lydian, 3 },         // fourths above, F Lydian (incl. the raised 4th)
                             Case { 7, Scale::Mixolydian, 7 },     // octave above, G Mixolydian
                             Case { 2, Scale::Chromatic, -5 });    // 5 semitones below, chromatic

    checkHarmonisedScale (c, wave);
}

TEST_CASE ("Engine: muted voices are silent and interval changes apply", "[engine]")
{
    HarmonizerEngine engine;
    engine.prepare (kSr);
    engine.setKey (0);
    engine.setScale (Scale::Ionian);

    const auto input = sine (261.63, kSr, 24000);
    std::vector<float> output (input.size()), right (input.size());

    engine.process (input.data(), output.data(), right.data(), input.size());
    CHECK (rms (output) == 0.0);

    engine.setVoiceMute (0, false);
    engine.setVoiceInterval (0, 4);
    engine.process (input.data(), output.data(), right.data(), input.size());
    CHECK (rms (output) > 0.1);
    CHECK (engine.getVoiceShiftSemitones (0) == 7); // C -> G
}
