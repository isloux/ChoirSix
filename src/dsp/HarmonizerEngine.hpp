#pragma once

// Harmonizer engine: mono in, stereo wet out.
//
//   input -> pitch detector -> note tracker -> diatonic mapper
//   input + feedback -> kNumVoices x [ anti-alias LP (up-shifts) -> pitch-synchronous shifter -> delay -> level/pan ] -> sum
//   sum -> stereo loop delay (y = wet + g * clip(y[n - T])) -> output
//
// Feedback takes the voices' mono sum back into the shifters (not the
// detector), so harmonies stack. It goes through a DC blocker, damping
// low-pass and soft clipper, and is normalised by the total voice level,
// so the loop gain never exceeds kMaxFeedbackGain however many voices are up.
//
// Muted voices (and non-soloed voices while any voice is soloed) fade out and
// then stop processing entirely. When they come back, they start from silence.
//
// Pure C++23, no JUCE. No allocation after prepare().

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

#include "dsp/AntiAlias.hpp"
#include "dsp/Config.hpp"
#include "dsp/DelayLine.hpp"
#include "dsp/DiatonicMapper.hpp"
#include "dsp/PitchDetector.hpp"
#include "dsp/PitchShifter.hpp"
#include "dsp/Safety.hpp"

namespace choirsix
{
    // Turns noisy per-frame pitch estimates into a stable MIDI note. The note
    // only changes when the input moves kNoteHysteresisSemitones past the
    // half-way point to a neighbour, on two consecutive estimates.
    class NoteTracker
    {
    public:
        static constexpr int kNoNote = -1;

        void reset() noexcept
        {
            note = kNoNote;
            candidate = kNoNote;
            candidateCount = 0;
        }

        // Returns true when the tracked note changed.
        bool update (double midi) noexcept
        {
            const auto rounded = static_cast<int> (std::lround (midi));

            if (note == kNoNote)
            {
                note = rounded;
                return true;
            }

            if (rounded == note || std::abs (midi - note) < 0.5 + kNoteHysteresisSemitones)
            {
                candidateCount = 0;
                return false;
            }

            candidateCount = (rounded == candidate) ? candidateCount + 1 : 1;
            candidate = rounded;

            if (candidateCount < 2)
                return false;

            note = rounded;
            candidateCount = 0;
            return true;
        }

        [[nodiscard]] int getNote() const noexcept { return note; }

    private:
        int note = kNoNote, candidate = kNoNote, candidateCount = 0;
    };

    // Linear ramp to a target over a fixed number of samples.
    class GainRamp
    {
    public:
        void setLength (std::size_t samples) noexcept { length = std::max<std::size_t> (1, samples); }

        void snapTo (float value) noexcept
        {
            current = target = value;
            remaining = 0;
        }

        void setTarget (float value) noexcept
        {
            if (value == target)
                return;
            target = value;
            remaining = length;
            step = (target - current) / static_cast<float> (length);
        }

        [[nodiscard]] float next() noexcept
        {
            if (remaining > 0 && --remaining == 0)
                current = target;
            else if (remaining > 0)
                current += step;
            return current;
        }

        [[nodiscard]] bool isSilent() const noexcept { return remaining == 0 && current == 0.0f; }

    private:
        float current = 0.0f, target = 0.0f, step = 0.0f;
        std::size_t length = 1, remaining = 0;
    };

    // Constant-power pan law: centre is -3 dB per side, hard left/right is 0 dB on one side.
    struct PanGains
    {
        float left, right;
    };

    [[nodiscard]] inline PanGains panGains (float pan) noexcept
    {
        // Hard sides are exact (cos(pi/2) is not exactly 0 in floating point).
        if (pan <= -1.0f)
            return { 1.0f, 0.0f };
        if (pan >= 1.0f)
            return { 0.0f, 1.0f };

        const double theta = (std::clamp (static_cast<double> (pan), -1.0, 1.0) + 1.0) * std::numbers::pi / 4.0;
        return { static_cast<float> (std::cos (theta)), static_cast<float> (std::sin (theta)) };
    }

    class HarmonizerEngine
    {
    public:
        // Allocates. Call from prepareToPlay.
        void prepare (double newSampleRate)
        {
            sampleRate = newSampleRate;
            detector.prepare (sampleRate);
            const auto rampLength = static_cast<std::size_t> (std::lround (kGainRampSeconds * sampleRate));
            for (auto& v : voices)
            {
                v.shifter.prepare (sampleRate);
                v.antiAlias.prepare (sampleRate);
                v.delay.prepare (sampleRate);
                v.gainLeft.setLength (rampLength);
                v.gainRight.setLength (rampLength);
                v.delay.setDelaySamples (toSamples (v.delaySeconds));
            }

            feedbackDc.prepare (sampleRate);
            feedbackDamping.prepare (sampleRate, kFeedbackDampingHz);
            feedbackRamp.setLength (rampLength);

            for (auto& side : loop)
            {
                side.line.prepare (sampleRate, kMaxLoopDelaySeconds);
                side.line.setDelaySamples (loopDelaySamples());
                side.dc.prepare (sampleRate);
            }
            loopRamp.setLength (rampLength);

            reset();
        }

        void reset() noexcept
        {
            detector.reset();
            tracker.reset();
            for (auto& v : voices)
            {
                v.shifter.reset();
                v.antiAlias.reset();
                v.delay.reset();
                v.gainLeft.snapTo (0.0f);
                v.gainRight.snapTo (0.0f);
                v.idle = true;
            }

            feedbackDc.reset();
            feedbackDamping.reset();
            feedbackRamp.snapTo (0.0f);
            feedbackSample = 0.0f;

            for (auto& side : loop)
            {
                side.line.reset();
                side.dc.reset();
            }
            loopRamp.snapTo (0.0f);

            shiftsDirty = true;
        }

        // ---- Global ----------------------------------------------------------

        void setKey (int newKey) noexcept
        {
            newKey = floorMod (newKey, 12);
            shiftsDirty |= newKey != key;
            key = newKey;
        }

        void setScale (Scale newScale) noexcept
        {
            shiftsDirty |= newScale != scale;
            scale = newScale;
        }

        // Voice feedback amount, 0 to 1 (maps to a loop gain of 0 to kMaxFeedbackGain).
        void setFeedback (float amount) noexcept { feedbackAmount = std::clamp (amount, 0.0f, 1.0f); }

        // Loop delay around the whole voice mix. Loop feedback 0 means off.
        void setLoopDelaySeconds (double seconds) noexcept
        {
            loopSeconds = std::clamp (seconds, kMinLoopDelaySeconds, kMaxLoopDelaySeconds);
            for (auto& side : loop)
                side.line.setDelaySamples (loopDelaySamples());
        }

        void setLoopFeedback (float amount) noexcept { loopAmount = std::clamp (amount, 0.0f, 1.0f); }

        // ---- Per voice -------------------------------------------------------

        void setVoiceInterval (std::size_t voice, int steps) noexcept
        {
            auto& v = voices[voice];
            shiftsDirty |= steps != v.steps;
            v.steps = steps;
        }

        void setVoiceDetuneCents (std::size_t voice, double cents) noexcept
        {
            auto& v = voices[voice];
            cents = std::clamp (cents, -kMaxDetuneCents, kMaxDetuneCents);
            shiftsDirty |= cents != v.detuneCents;
            v.detuneCents = cents;
        }

        void setVoiceDelaySeconds (std::size_t voice, double seconds) noexcept
        {
            auto& v = voices[voice];
            v.delaySeconds = std::clamp (seconds, 0.0, kMaxVoiceDelaySeconds);
            v.delay.setDelaySamples (toSamples (v.delaySeconds));
        }

        void setVoiceLevel (std::size_t voice, float linearGain) noexcept { voices[voice].level = std::max (0.0f, linearGain); }
        void setVoicePan (std::size_t voice, float pan) noexcept { voices[voice].pan = std::clamp (pan, -1.0f, 1.0f); }
        void setVoiceMute (std::size_t voice, bool muted) noexcept { voices[voice].muted = muted; }
        void setVoiceSolo (std::size_t voice, bool soloed) noexcept { voices[voice].soloed = soloed; }

        // ---- Processing ------------------------------------------------------

        // Mono in, stereo wet out. `input` may alias `outLeft` or `outRight`.
        void process (const float* input, float* outLeft, float* outRight, std::size_t numSamples) noexcept
        {
            if (shiftsDirty)
                applyShifts();
            updateGainTargets();

            for (std::size_t i = 0; i < numSamples; ++i)
            {
                const float x = sanitise (input[i]);

                if (detector.processSample (x)) // the detector only ever hears the dry input
                    onNewEstimate();

                const float voiceInput = x + feedbackSample;

                float left = 0.0f, right = 0.0f;
                for (auto& v : voices)
                {
                    if (v.idle)
                        continue;
                    const float y = v.delay.processSample (v.shifter.processSample (v.antiAlias.process (voiceInput)));
                    left += y * v.gainLeft.next();
                    right += y * v.gainRight.next();
                }

                // Voice feedback, used on the next sample. (The shifters' minimum
                // delay is several samples, so this one-sample offset is inaudible.)
                const float feedbackGain = feedbackRamp.next();
                const float conditioned = softClip (feedbackDamping.process (feedbackDc.process (0.5f * (left + right))));
                feedbackSample = flushDenormal (feedbackGain * conditioned);

                // Loop delay: y = wet + g * clip(y delayed by the loop time).
                const float loopGain = loopRamp.next();
                const float outL = loop[0].process (left, loopGain);
                const float outR = loop[1].process (right, loopGain);

                outLeft[i] = outL;
                outRight[i] = outR;
            }

            // Voices that have fully faded out stop processing.
            for (auto& v : voices)
                if (! v.idle && v.gainLeft.isSilent() && v.gainRight.isSilent())
                    v.idle = true;
        }

        [[nodiscard]] int getTrackedNote() const noexcept { return tracker.getNote(); }
        [[nodiscard]] const PitchEstimate& getLastEstimate() const noexcept { return detector.getEstimate(); }
        [[nodiscard]] int getVoiceShiftSemitones (std::size_t voice) const noexcept { return voices[voice].shift; }
        [[nodiscard]] bool isVoiceActive (std::size_t voice) const noexcept { return ! voices[voice].idle; }

    private:
        struct Voice
        {
            PitchShifter shifter;
            AntiAliasFilter antiAlias;
            DelayLine delay;
            GainRamp gainLeft, gainRight;

            int steps = 0;
            int shift = 0;
            double detuneCents = 0.0;
            double delaySeconds = 0.0;
            float level = 1.0f;
            float pan = 0.0f;
            bool muted = true;
            bool soloed = false;
            bool idle = true;
        };

        struct LoopSide
        {
            DelayLine line;
            DcBlocker dc;

            [[nodiscard]] float process (float wet, float gain) noexcept
            {
                const float repeat = softClip (dc.process (line.readTap()));
                const float y = flushDenormal (wet + gain * repeat);
                line.write (y); // keep writing even when the gain is 0, so turning it up repeats recent audio
                return y;
            }
        };

        [[nodiscard]] std::size_t loopDelaySamples() const noexcept
        {
            return std::max<std::size_t> (1, toSamples (loopSeconds));
        }

        [[nodiscard]] std::size_t toSamples (double seconds) const noexcept
        {
            return static_cast<std::size_t> (std::lround (seconds * sampleRate));
        }

        void updateGainTargets() noexcept
        {
            float totalLevel = 0.0f;
            bool anySolo = false;
            for (const auto& v : voices)
                anySolo |= v.soloed;

            for (auto& v : voices)
            {
                const bool audible = ! v.muted && (! anySolo || v.soloed) && v.level > 0.0f;
                const auto pg = panGains (v.pan);
                const float left = audible ? v.level * pg.left : 0.0f;
                const float right = audible ? v.level * pg.right : 0.0f;

                if (v.idle && audible)
                {
                    // Coming back from idle: start clean and fade in.
                    v.shifter.reset();
                    v.antiAlias.reset();
                    v.delay.reset();
                    v.gainLeft.snapTo (0.0f);
                    v.gainRight.snapTo (0.0f);
                    v.idle = false;
                }

                v.gainLeft.setTarget (left);
                v.gainRight.setTarget (right);

                if (audible)
                    totalLevel += v.level;
            }

            // Normalise feedback by the total voice level: each voice passes the
            // signal through at most unity gain, so the loop gain stays <= kMaxFeedbackGain.
            const auto maxFeedback = static_cast<float> (kMaxFeedbackGain);
            feedbackRamp.setTarget (feedbackAmount * maxFeedback / std::max (1.0f, totalLevel));
            loopRamp.setTarget (loopAmount * static_cast<float> (kMaxLoopFeedbackGain));
        }

        void onNewEstimate() noexcept
        {
            const auto& est = detector.getEstimate();
            const double period = est.voiced ? est.periodSamples : 0.0;

            for (auto& v : voices)
                v.shifter.setPeriodHint (period);

            if (est.voiced && tracker.update (frequencyToMidi (est.frequencyHz)))
                applyShifts();
        }

        void applyShifts() noexcept
        {
            // Before the first detected note, harmonise as if the tonic were sung.
            const int note = tracker.getNote() != NoteTracker::kNoNote ? tracker.getNote() : 60 + key;

            for (auto& v : voices)
            {
                v.shift = diatonicShift (note, key, scale, v.steps);
                const double semitones = v.shift + v.detuneCents / 100.0;
                v.shifter.setSemitones (semitones);
                v.antiAlias.setRatio (std::exp2 (semitones / 12.0));
            }
            shiftsDirty = false;
        }

        double sampleRate = 48000.0;
        PitchDetector detector;
        NoteTracker tracker;
        std::array<Voice, kNumVoices> voices {};

        // Voice feedback.
        DcBlocker feedbackDc;
        OnePoleLowpass feedbackDamping;
        GainRamp feedbackRamp;
        float feedbackAmount = 0.0f;
        float feedbackSample = 0.0f;

        // Loop delay (left, right).
        std::array<LoopSide, 2> loop {};
        GainRamp loopRamp;
        float loopAmount = 0.0f;
        double loopSeconds = 0.5;

        int key = 0;
        Scale scale = Scale::Ionian;
        bool shiftsDirty = true;
    };
} // namespace choirsix
