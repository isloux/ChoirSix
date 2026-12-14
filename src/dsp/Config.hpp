#pragma once

// Global engine configuration. Pure C++23, no JUCE dependency.
// Change kNumVoices here to resize the whole engine, parameter set and UI.

#include <cstddef>

namespace choirsix
{
    inline constexpr std::size_t kNumVoices = 6;

    // Per-voice delay range (seconds). The delay buffers are allocated for
    // the maximum sample rate in prepare(), never on the audio thread.
    inline constexpr double kMaxVoiceDelaySeconds = 2.4;
    inline constexpr double kMaxSupportedSampleRate = 192000.0;

    // Pitch shifter: nominal splice jump. When the input is pitched, the jump is
    // rounded to a whole number of periods. Longer = fewer splices, more delay.
    inline constexpr double kGrainSeconds = 0.030;

    // Pitch detection range and analysis settings.
    inline constexpr double kMinDetectHz = 50.0;
    inline constexpr double kMaxDetectHz = 1200.0;
    inline constexpr double kDetectorTargetRate = 12000.0; // input is decimated to about this rate
    inline constexpr double kDetectorHopSeconds = 0.005;   // one estimate every 5 ms

    // Longest possible splice jump: k whole periods rounded to the nominal
    // jump overshoot it by at most half the longest period, plus search slack.
    inline constexpr double kMaxSpliceSeconds = kGrainSeconds + 0.5 / kMinDetectHz + 0.002;

    // Time for the shift ratio to glide to a new target (one-pole time constant).
    inline constexpr double kRatioSmoothingSeconds = 0.020;

    // Chromatic shift range per voice (semitones).
    inline constexpr int kMaxShiftSemitones = 24;

    // Diatonic interval range, in scale steps (+/- 2 octaves of a 7-note scale).
    inline constexpr int kMaxScaleSteps = 14;

    // Note tracking: how far past the half-way point (in semitones) the input
    // must move, on two consecutive estimates, before the tracked note changes.
    inline constexpr double kNoteHysteresisSemitones = 0.15;

    // Per-voice controls.
    inline constexpr double kMaxDetuneCents = 50.0;
    inline constexpr float kMinVoiceLevelDb = -60.0f; // the minimum means "off"
    inline constexpr float kMaxVoiceLevelDb = 6.0f;

    // Changing a voice delay crossfades from the old tap to the new one over
    // this time, instead of sweeping (which would bend the pitch like tape).
    inline constexpr double kDelayCrossfadeSeconds = 0.020;

    // Ramp time for level, pan, mute and solo changes (click-free).
    inline constexpr double kGainRampSeconds = 0.020;

    // Feedback (voices back into the shifters) and loop delay (around the
    // whole voice mix). 100% on the controls maps to these loop gains, so
    // every recirculating path always decays.
    inline constexpr double kMaxFeedbackGain = 0.95;
    inline constexpr double kMaxLoopFeedbackGain = 0.95;
    inline constexpr double kMaxLoopDelaySeconds = 4.8;
    inline constexpr double kMinLoopDelaySeconds = 0.010;

    // Conditioning inside the recirculating paths.
    inline constexpr double kDcBlockerHz = 10.0;        // stops DC building up
    inline constexpr double kFeedbackDampingHz = 8000.0; // repeats get gently darker

    // Anti-alias low-pass before upward shifts: cutoff = fraction * fs / ratio
    // (0.45 keeps the shifted output below 0.45 * fs, i.e. 21.6 kHz at 48 kHz).
    inline constexpr double kAntiAliasFraction = 0.45;
    inline constexpr double kAntiAliasMinCutoffHz = 500.0;
    inline constexpr double kAntiAliasFadeSeconds = 0.005;

    // Values below this in recursive paths are flushed to exact zero, so tails
    // end in true silence instead of crawling through denormals.
    inline constexpr float kDenormalThreshold = 1.0e-15f;

    // Output gain range (dB).
    inline constexpr float kMinOutputGainDb = -60.0f;
    inline constexpr float kMaxOutputGainDb = 12.0f;

    [[nodiscard]] constexpr std::size_t maxDelaySamples (double sampleRate, double maxSeconds = kMaxVoiceDelaySeconds) noexcept
    {
        return static_cast<std::size_t> (maxSeconds * sampleRate) + 1;
    }

    static_assert (kNumVoices >= 1 && kNumVoices <= 8, "Voice count out of supported range");
} // namespace choirsix
