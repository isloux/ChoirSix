#pragma once

// Delay with whole-sample taps (exact, no interpolation smearing).
// When the delay time changes, it crossfades from the old tap to the new one
// over kDelayCrossfadeSeconds instead of sweeping, so the pitch never bends.
// A change that arrives during a crossfade is applied when that one finishes.
//
// Two ways to use it:
//   - processSample(x): plain delay (delay 0 passes x straight through).
//   - readTap() then write(y): for feedback loops. The tap is read before the
//     current sample is written, so the minimum delay is 1 sample.
//
// Pure C++23, no JUCE. No allocation after prepare().

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <vector>

#include "dsp/Config.hpp"

namespace choirsix
{
    class DelayLine
    {
    public:
        // Allocates. Call from prepareToPlay.
        void prepare (double sampleRate, double maxSeconds = kMaxVoiceDelaySeconds)
        {
            maxDelay = maxDelaySamples (sampleRate, maxSeconds);
            buffer.assign (std::bit_ceil (maxDelay + 1), 0.0f);
            mask = buffer.size() - 1;
            fadeLength = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (kDelayCrossfadeSeconds * sampleRate)));
            reset();
        }

        // Silences the line and jumps straight to the target delay (no fade).
        // O(1): rather than zero-filling the buffer (up to megabytes, and this
        // runs on the audio thread when a voice comes back from idle), taps
        // reaching further back than the samples written since the reset read 0.
        void reset() noexcept
        {
            writePos = 0;
            written = 0;
            current = target;
            previous = target;
            fadePos = fadeLength;
        }

        void setDelaySamples (std::size_t samples) noexcept { target = std::min (samples, maxDelay); }

        [[nodiscard]] std::size_t getDelaySamples() const noexcept { return target; }

        // Plain delay.
        [[nodiscard]] float processSample (float input) noexcept
        {
            write (input);
            return readTaps (1); // the sample just written is 1 behind writePos
        }

        // Feedback use: read the (crossfaded) tap, then write() exactly once.
        [[nodiscard]] float readTap() noexcept { return readTaps (0); }

        void write (float value) noexcept
        {
            buffer[writePos] = value;
            writePos = (writePos + 1) & mask;
            if (written < buffer.size())
                ++written;
        }

    private:
        // `offset` converts a delay into a distance back from writePos.
        [[nodiscard]] float readTaps (std::size_t offset) noexcept
        {
            if (fadePos >= fadeLength && target != current)
            {
                previous = current;
                current = target;
                fadePos = 0;
            }

            float out = tap (current + offset);
            if (fadePos < fadeLength)
            {
                const float g = static_cast<float> (fadePos + 1) / static_cast<float> (fadeLength + 1);
                out = g * out + (1.0f - g) * tap (previous + offset);
                ++fadePos;
            }
            return out;
        }

        // `back` samples behind writePos (1 = the newest). Anything not written
        // since the last reset is silence. (back 0 wraps to a huge value: silence.)
        [[nodiscard]] float tap (std::size_t back) const noexcept
        {
            return back - 1 < written ? buffer[(writePos - back) & mask] : 0.0f;
        }

        std::vector<float> buffer;
        std::size_t mask = 0, writePos = 0, maxDelay = 0, written = 0;
        std::size_t current = 0, previous = 0, target = 0;
        std::size_t fadeLength = 1, fadePos = 1;
    };
} // namespace choirsix
