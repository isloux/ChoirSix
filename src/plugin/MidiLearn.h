#pragma once

// MIDI CC -> parameter mapping with "learn".
//
// Threading:
//   - The audio thread calls handleController() for every CC. It only reads
//     the mapping: it pushes (parameter, value) into a lock-free FIFO, or,
//     while a learn is pending, the CC itself as a learn candidate. No locks,
//     no allocation, and never a write to the mapping table.
//   - The message thread calls drain() (from a timer), which completes a
//     pending learn and applies the values, and the learn/clear methods from
//     the UI. So all mapping changes happen on one thread: a learn can't
//     interleave with a clear or re-assign and leave a parameter on two CCs.
// The mapping table is 128 atomics, so the audio thread can read it at any time.

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <utility>
#include <vector>

namespace choirsix
{
    class MidiLearn
    {
    public:
        static constexpr int kNone = -1;

        MidiLearn()
        {
            for (auto& m : ccToParam)
                m.store (kNone, std::memory_order_relaxed);
        }

        // ---- Message thread ---------------------------------------------------

        // The next CC that arrives is mapped to this parameter (by index).
        void startLearning (int parameterIndex) noexcept { learning.store (parameterIndex); }
        void cancelLearning() noexcept { learning.store (kNone); }
        [[nodiscard]] int getLearningParameter() const noexcept { return learning.load(); }

        [[nodiscard]] int getControllerFor (int parameterIndex) const noexcept
        {
            for (int cc = 0; cc < 128; ++cc)
                if (ccToParam[static_cast<std::size_t> (cc)].load (std::memory_order_relaxed) == parameterIndex)
                    return cc;
            return kNone;
        }

        // One controller per parameter and one parameter per controller.
        void setMapping (int cc, int parameterIndex) noexcept
        {
            if (cc < 0 || cc > 127)
                return;
            forgetParameter (parameterIndex);
            ccToParam[static_cast<std::size_t> (cc)].store (parameterIndex, std::memory_order_relaxed);
        }

        void forgetParameter (int parameterIndex) noexcept
        {
            for (auto& m : ccToParam)
                if (m.load (std::memory_order_relaxed) == parameterIndex)
                    m.store (kNone, std::memory_order_relaxed);
        }

        void forgetAll() noexcept
        {
            for (auto& m : ccToParam)
                m.store (kNone, std::memory_order_relaxed);
        }

        // (cc, parameter index) pairs, for saving.
        [[nodiscard]] std::vector<std::pair<int, int>> getMappings() const
        {
            std::vector<std::pair<int, int>> out;
            for (int cc = 0; cc < 128; ++cc)
                if (const int p = ccToParam[static_cast<std::size_t> (cc)].load (std::memory_order_relaxed); p != kNone)
                    out.emplace_back (cc, p);
            return out;
        }

        // Completes a pending learn (the first candidate CC wins), then applies
        // queued controller moves: apply (parameterIndex, normalisedValue).
        template <typename Apply>
        void drain (Apply&& apply)
        {
            const auto handle = [this, &apply] (const Event& e)
            {
                int parameter = e.parameter;
                if (e.learnCc != kNone)
                {
                    if (const int target = learning.exchange (kNone); target != kNone)
                        setMapping (e.learnCc, target);
                    // The mapping as it is now (the learn just made, or an older one).
                    parameter = ccToParam[static_cast<std::size_t> (e.learnCc)].load (std::memory_order_relaxed);
                }
                if (parameter != kNone)
                    apply (parameter, e.value);
            };

            const auto scope = fifo.read (fifo.getNumReady());
            for (int i = 0; i < scope.blockSize1; ++i)
                handle (events[static_cast<std::size_t> (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i)
                handle (events[static_cast<std::size_t> (scope.startIndex2 + i)]);
        }

        // ---- Audio thread -----------------------------------------------------

        void handleController (int cc, int value) noexcept
        {
            if (cc < 0 || cc > 127)
                return;

            const float normalised = static_cast<float> (juce::jlimit (0, 127, value)) / 127.0f;

            Event e { kNone, normalised, kNone };
            if (learning.load() != kNone)
                e.learnCc = cc; // drain() decides: completes the learn, or looks the CC up then
            else if (e.parameter = ccToParam[static_cast<std::size_t> (cc)].load (std::memory_order_relaxed); e.parameter == kNone)
                return;

            // If the message thread falls behind, extra moves are dropped (the next one catches up).
            const auto scope = fifo.write (1);
            if (scope.blockSize1 > 0)
                events[static_cast<std::size_t> (scope.startIndex1)] = e;
        }

    private:
        struct Event
        {
            int parameter;
            float value;
            int learnCc; // != kNone: a CC that arrived while learning (parameter is unset)
        };

        static constexpr int kCapacity = 1024;

        std::array<std::atomic<int>, 128> ccToParam;
        std::atomic<int> learning { kNone };
        juce::AbstractFifo fifo { kCapacity };
        std::array<Event, kCapacity> events {};
    };
} // namespace choirsix
