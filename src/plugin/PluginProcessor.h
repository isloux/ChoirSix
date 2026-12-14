#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

#include "MidiLearn.h"
#include "Parameters.h"
#include "Presets.h"
#include "dsp/Config.hpp"
#include "dsp/HarmonizerEngine.hpp"

namespace choirsix
{
    // Six diatonic voices (detune, free or tempo-synced delay, level, pan, mute,
    // solo), voice feedback and a stereo loop delay. Stereo wet mix over a
    // mono-summed dry signal.
    class PluginProcessor final : public juce::AudioProcessor, private juce::Timer
    {
    public:
        PluginProcessor();
        ~PluginProcessor() override;

        void prepareToPlay (double sampleRate, int samplesPerBlock) override;
        void releaseResources() override;

        bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        using AudioProcessor::processBlock;

        juce::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override { return true; }

        const juce::String getName() const override { return JucePlugin_Name; }

        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override;

        // Host programs = the factory presets (what host preset browsers list).
        int getNumPrograms() override;
        int getCurrentProgram() override { return currentProgram.load (std::memory_order_relaxed); }
        void setCurrentProgram (int index) override;
        const juce::String getProgramName (int index) override;
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& destData) override;
        void setStateInformation (const void* data, int sizeInBytes) override;

        juce::AudioProcessorValueTreeState& getState() noexcept { return state; }

        // ---- Published to the editor (lock-free) ----------------------------
        // Peaks since the editor last took them (the editor exchanges them with 0).
        struct Meters
        {
            std::atomic<float> input { 0.0f }, outLeft { 0.0f }, outRight { 0.0f };
        };

        Meters& getMeters() noexcept { return meters; }
        [[nodiscard]] int getTrackedNote() const noexcept { return trackedNote.load (std::memory_order_relaxed); }
        [[nodiscard]] double getLastBpm() const noexcept { return lastBpm.load (std::memory_order_relaxed); }

        // The key actually in use: the MIDI note's root when MIDI Key is on and a note has arrived.
        [[nodiscard]] int getEffectiveKey() const noexcept { return effectiveKey.load (std::memory_order_relaxed); }
        [[nodiscard]] bool isKeyFromMidi() const noexcept { return midiKeyOverride.load (std::memory_order_relaxed) >= 0; }

        // ---- MIDI learn (message thread, except where noted in MidiLearn) ----
        MidiLearn& getMidiLearn() noexcept { return midiLearn; }
        const MidiLearn& getMidiLearn() const noexcept { return midiLearn; }
        [[nodiscard]] int parameterIndex (const juce::String& parameterId) const;
        void applyPendingMidiControllers(); // called by a 30 Hz timer; public for tests

        // ---- Presets (message thread) ---------------------------------------
        struct PresetEntry
        {
            juce::String name;
            int factoryIndex = -1; // >= 0: factory preset
            juce::File file;       // otherwise: user preset file
        };

        [[nodiscard]] std::vector<PresetEntry> getPresetEntries() const; // factory first, then user presets
        // By value: hosts may save or restore state from a background thread.
        [[nodiscard]] juce::String getPresetName() const
        {
            const std::scoped_lock lock (presetNameLock);
            return presetName;
        }
        void loadPresetEntry (const PresetEntry&);
        bool loadUserPreset (const juce::File&);
        juce::File saveUserPreset (const juce::String& name);
        void stepPreset (int delta); // previous / next through the combined list
        PresetFiles& getPresetFiles() noexcept { return presetFiles; }
        void setPresetFolder (const juce::File& folder) { presetFiles = PresetFiles (folder); } // tests

    private:
        struct VoiceParams
        {
            std::atomic<float>* interval = nullptr;
            std::atomic<float>* detune = nullptr;
            std::atomic<float>* delayMs = nullptr;
            std::atomic<float>* sync = nullptr;
            std::atomic<float>* division = nullptr;
            std::atomic<float>* levelDb = nullptr;
            std::atomic<float>* pan = nullptr;
            std::atomic<float>* mute = nullptr;
            std::atomic<float>* solo = nullptr;
        };

        void timerCallback() override { applyPendingMidiControllers(); }
        void handleMidi (const juce::MidiBuffer&) noexcept;
        void pushParametersToEngine();
        [[nodiscard]] double currentBpm() const;
        [[nodiscard]] double loopDelaySeconds (double bpm) const; // synced division or free time

        juce::AudioProcessorValueTreeState state;

        std::atomic<float>* outputGainDb = nullptr;
        std::atomic<float>* mixPercent = nullptr;
        std::atomic<float>* keyIndex = nullptr;
        std::atomic<float>* scaleIndex = nullptr;
        std::atomic<float>* feedbackPercent = nullptr;
        std::atomic<float>* loopDelayMs = nullptr;
        std::atomic<float>* loopSync = nullptr;
        std::atomic<float>* loopDivision = nullptr;
        std::atomic<float>* loopFeedbackPercent = nullptr;
        std::atomic<float>* midiKeyOn = nullptr;
        std::array<VoiceParams, kNumVoices> voiceParams {};

        std::atomic<int> midiKeyOverride { -1 };
        std::atomic<int> effectiveKey { 0 };
        MidiLearn midiLearn;

        void setPresetName (const juce::String& name)
        {
            const std::scoped_lock lock (presetNameLock);
            presetName = name;
        }

        PresetFiles presetFiles;
        // Written on the message thread, read by state save/restore, which some
        // hosts call from another thread. Never touched by the audio thread.
        mutable std::mutex presetNameLock;
        juce::String presetName { "Init: Third and Fifth" };
        std::atomic<int> currentProgram { 0 };

        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> outputGain { 1.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> mix { 0.5f };

        Meters meters;
        std::atomic<int> trackedNote { -1 };
        std::atomic<double> lastBpm { 120.0 };

        HarmonizerEngine engine;
        std::vector<float> wetLeft, wetRight; // preallocated in prepareToPlay

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginProcessor)
    };
} // namespace choirsix
