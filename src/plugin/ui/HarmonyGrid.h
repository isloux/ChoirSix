#pragma once

// Harmony grid: one lane per scale step (vertical, +/- 2 octaves) against
// delay time (horizontal). Each voice is a node:
//   - position:          interval (lane) and delay (time; snaps to note divisions when synced)
//   - size + brightness: level
//   - bar under the node: pan
//   - tags:              detune in cents, sync division
//   - hollow:            muted, or silenced by another voice's solo; ring = soloed
//
// Every per-voice parameter can be edited here:
//   drag             interval + delay (Shift: lock to one axis)
//   wheel            level
//   Shift + wheel    pan
//   Alt + wheel      detune
//   double-click     mute
//   right-click      solo, sync, division, centre pan, reset detune, reset voice
//
// All edits are host gestures, so they record as automation.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <vector>

#include "dsp/Config.hpp"
#include "dsp/DiatonicMapper.hpp"

namespace choirsix::ui
{
    class HarmonyGrid final : public juce::Component, private juce::Timer
    {
    public:
        HarmonyGrid (juce::AudioProcessorValueTreeState& state,
                     std::function<int()> trackedNoteSource,
                     std::function<double()> bpmSource,
                     std::function<int()> keySource); // the key in use (follows MIDI Key)
        ~HarmonyGrid() override;

        // ---- Geometry (public so tests can drive the grid like a mouse would) --
        [[nodiscard]] juce::Rectangle<float> getPlotArea() const;
        [[nodiscard]] float delayMsToX (double ms) const;
        [[nodiscard]] double xToDelayMs (float x) const;
        [[nodiscard]] float stepsToY (int steps) const;
        [[nodiscard]] int yToSteps (float y) const;
        [[nodiscard]] juce::Point<float> getNodePosition (std::size_t voice) const;
        [[nodiscard]] int voiceAt (juce::Point<float> position) const; // -1 if none

        // ---- Time axis --------------------------------------------------------
        // Musical (note divisions of a bar at the host tempo) when any voice or the
        // loop is tempo-synced; milliseconds otherwise.
        struct AxisTick
        {
            double ms;
            juce::String label;
        };
        [[nodiscard]] bool isTimeAxisMusical() const;
        [[nodiscard]] std::vector<AxisTick> getTimeAxisTicks() const;

        // Where the loop delay sits on the axis, and whether it is audible
        // (Loop Feedback 0% = off).
        struct LoopMarker
        {
            double ms;
            juce::String label;
            bool active;     // Loop Feedback > 0
            bool beyondAxis; // longer than the grid's 2.4 s
        };
        [[nodiscard]] LoopMarker getLoopMarker() const;

        // ---- Editing (each call is one complete host gesture) ------------------
        void moveVoiceTo (std::size_t voice, juce::Point<float> position);
        void nudgeLevel (std::size_t voice, float deltaDb);
        void nudgePan (std::size_t voice, float deltaPercent);
        void nudgeDetune (std::size_t voice, float deltaCents);
        void toggleMute (std::size_t voice);
        void toggleSolo (std::size_t voice);
        void toggleSync (std::size_t voice);
        void setDivision (std::size_t voice, int divisionIndex);
        void resetVoice (std::size_t voice);

        // ---- Selection (shared with the voice strips) --------------------------
        void setSelectedVoice (int voice);
        [[nodiscard]] int getSelectedVoice() const noexcept { return selectedVoice; }
        std::function<void (int)> onVoiceSelected;

        // Nearest note division to a delay time at a tempo.
        [[nodiscard]] static int nearestDivision (double seconds, double bpm);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseMove (const juce::MouseEvent&) override;

    private:
        struct VoiceParams
        {
            juce::RangedAudioParameter *interval, *detune, *delay, *sync, *division, *level, *pan, *mute, *solo;
        };

        struct VoiceSnapshot
        {
            int interval = 0;
            float detune = 0, delayMs = 0, levelDb = 0, pan = 0;
            int division = 0;
            bool sync = false, mute = false, solo = false;
            bool operator== (const VoiceSnapshot&) const = default;
        };

        void timerCallback() override;
        [[nodiscard]] VoiceSnapshot readVoice (std::size_t voice) const;
        [[nodiscard]] double voiceDelayMs (const VoiceSnapshot&) const; // synced voices use the division at the current tempo
        [[nodiscard]] float nodeRadius (const VoiceSnapshot&) const;
        [[nodiscard]] float laneHeight() const;
        [[nodiscard]] bool isAudible (std::size_t voice) const;
        [[nodiscard]] float scale() const; // UI scale relative to the default size

        void applyPosition (std::size_t voice, juce::Point<float> position, bool asGesture);
        void showVoiceMenu (std::size_t voice);

        void paintLanes (juce::Graphics&, juce::Rectangle<float> plot) const;
        void paintTimeAxis (juce::Graphics&, juce::Rectangle<float> plot) const;
        void paintLoopMarker (juce::Graphics&, juce::Rectangle<float> plot) const;
        void paintVoice (juce::Graphics&, std::size_t voice) const;

        static float valueOf (const juce::RangedAudioParameter*);
        static void setAsGesture (juce::RangedAudioParameter*, float value);

        juce::AudioProcessorValueTreeState& state;
        juce::RangedAudioParameter* scaleParam;
        juce::RangedAudioParameter *loopSyncParam, *loopDivisionParam, *loopDelayParam, *loopFeedbackParam;
        std::array<float, 4> loopSnapshot {};
        std::array<VoiceParams, kNumVoices> params {};
        std::array<VoiceSnapshot, kNumVoices> snapshot {};
        int key = 0;
        Scale scaleType = Scale::Ionian;

        std::function<int()> trackedNote;
        std::function<double()> bpm;
        std::function<int()> effectiveKey;
        int lastTrackedNote = -1;
        double lastBpm = 120.0;

        int selectedVoice = 0;
        int draggingVoice = -1;
        int hoverVoice = -1;
        juce::Point<float> dragStart;
        bool keepInterval = false, keepDelay = false; // Shift-drag axis lock
    };
} // namespace choirsix::ui
