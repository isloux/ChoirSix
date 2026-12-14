#include "HarmonyGrid.h"

#include <cmath>
#include <limits>

#include "../Parameters.h"
#include "Theme.h"
#include "dsp/TempoSync.hpp"

namespace choirsix::ui
{
    namespace
    {
        constexpr int kLanes = 2 * kMaxScaleSteps + 1;
        constexpr float kDefaultWidth = 1000.0f, kDefaultHeight = 340.0f;
        constexpr std::array<double, 11> kTimeTicksMs { 0, 25, 50, 100, 200, 300, 500, 1000, 1500, 2000, 2400 };
    } // namespace

    HarmonyGrid::HarmonyGrid (juce::AudioProcessorValueTreeState& s,
                              std::function<int()> trackedNoteSource,
                              std::function<double()> bpmSource,
                              std::function<int()> keySource)
        : state (s),
          scaleParam (s.getParameter (ParamID::scale)),
          loopSyncParam (s.getParameter (ParamID::loopSync)),
          loopDivisionParam (s.getParameter (ParamID::loopDivision)),
          loopDelayParam (s.getParameter (ParamID::loopDelay)),
          loopFeedbackParam (s.getParameter (ParamID::loopFeedback)),
          trackedNote (std::move (trackedNoteSource)),
          bpm (std::move (bpmSource)),
          effectiveKey (std::move (keySource))
    {
        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            auto get = [&] (const char* suffix)
            {
                auto* p = state.getParameter (ParamID::voice (v, suffix));
                jassert (p != nullptr);
                return p;
            };
            params[v] = { get ("Interval"), get ("Detune"), get ("Delay"), get ("Sync"), get ("Division"),
                          get ("Level"), get ("Pan"), get ("Mute"), get ("Solo") };
            snapshot[v] = readVoice (v);
        }

        setRepaintsOnMouseActivity (false);
        setWantsKeyboardFocus (false);
        startTimerHz (30);
    }

    HarmonyGrid::~HarmonyGrid() { stopTimer(); }

    // ---- Parameter helpers --------------------------------------------------

    float HarmonyGrid::valueOf (const juce::RangedAudioParameter* p)
    {
        return p->convertFrom0to1 (p->getValue());
    }

    void HarmonyGrid::setAsGesture (juce::RangedAudioParameter* p, float value)
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }

    HarmonyGrid::VoiceSnapshot HarmonyGrid::readVoice (std::size_t v) const
    {
        const auto& p = params[v];
        VoiceSnapshot s;
        s.interval = juce::roundToInt (valueOf (p.interval));
        s.detune = valueOf (p.detune);
        s.delayMs = valueOf (p.delay);
        s.sync = valueOf (p.sync) > 0.5f;
        s.division = juce::roundToInt (valueOf (p.division));
        s.levelDb = valueOf (p.level);
        s.pan = valueOf (p.pan);
        s.mute = valueOf (p.mute) > 0.5f;
        s.solo = valueOf (p.solo) > 0.5f;
        return s;
    }

    double HarmonyGrid::voiceDelayMs (const VoiceSnapshot& s) const
    {
        return s.sync ? 1000.0 * divisionSeconds (static_cast<std::size_t> (s.division), bpm()) : s.delayMs;
    }

    bool HarmonyGrid::isAudible (std::size_t voice) const
    {
        bool anySolo = false;
        for (std::size_t v = 0; v < kNumVoices; ++v)
            anySolo |= valueOf (params[v].solo) > 0.5f;

        const auto s = readVoice (voice);
        return ! s.mute && (! anySolo || s.solo) && s.levelDb > kMinVoiceLevelDb;
    }

    int HarmonyGrid::nearestDivision (double seconds, double tempo)
    {
        int best = 0;
        double bestDistance = std::numeric_limits<double>::max();
        const double target = std::max (seconds, 1.0e-4);

        for (std::size_t i = 0; i < kNoteDivisions.size(); ++i)
        {
            const double d = std::abs (std::log (divisionSeconds (i, tempo) / target));
            if (d < bestDistance - 1.0e-9)
            {
                bestDistance = d;
                best = static_cast<int> (i);
            }
        }
        return best;
    }

    // ---- Geometry -----------------------------------------------------------

    float HarmonyGrid::scale() const
    {
        return juce::jlimit (0.75f, 2.5f, std::min (static_cast<float> (getWidth()) / kDefaultWidth,
                                                    static_cast<float> (getHeight()) / kDefaultHeight));
    }

    juce::Rectangle<float> HarmonyGrid::getPlotArea() const
    {
        const float s = scale();
        auto area = getLocalBounds().toFloat();
        area.removeFromLeft (104.0f * s + 14.0f * s); // lane labels + room for a node at 0 ms
        area.removeFromBottom (22.0f * s); // time axis
        area.removeFromTop (22.0f * s);    // hints / sync tags
        area.removeFromRight (56.0f * s);  // room for tags on long delays
        return area;
    }

    // Synced: linear time, so beats and bars are evenly spaced. Otherwise the
    // delay parameter's skewed scale, which gives short delays more room.
    float HarmonyGrid::delayMsToX (double ms) const
    {
        const auto plot = getPlotArea();
        const auto& range = params[0].delay->getNormalisableRange();
        const auto clamped = juce::jlimit (range.start, range.end, static_cast<float> (ms));
        const float proportion = isTimeAxisMusical() ? (clamped - range.start) / (range.end - range.start)
                                                     : range.convertTo0to1 (clamped);
        return plot.getX() + proportion * plot.getWidth();
    }

    double HarmonyGrid::xToDelayMs (float x) const
    {
        const auto plot = getPlotArea();
        const auto& range = params[0].delay->getNormalisableRange();
        const float proportion = juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth());
        return isTimeAxisMusical() ? range.start + proportion * (range.end - range.start)
                                   : range.convertFrom0to1 (proportion);
    }

    float HarmonyGrid::stepsToY (int steps) const
    {
        const auto plot = getPlotArea();
        const float lane = plot.getHeight() / static_cast<float> (kLanes);
        return plot.getY() + (static_cast<float> (kMaxScaleSteps - steps) + 0.5f) * lane;
    }

    int HarmonyGrid::yToSteps (float y) const
    {
        const auto plot = getPlotArea();
        const float lane = plot.getHeight() / static_cast<float> (kLanes);
        const int fromTop = static_cast<int> (std::floor ((y - plot.getY()) / lane));
        return juce::jlimit (-kMaxScaleSteps, kMaxScaleSteps, kMaxScaleSteps - fromTop);
    }

    juce::Point<float> HarmonyGrid::getNodePosition (std::size_t voice) const
    {
        const auto s = readVoice (voice);
        return { delayMsToX (voiceDelayMs (s)), stepsToY (s.interval) };
    }

    float HarmonyGrid::laneHeight() const
    {
        return getPlotArea().getHeight() / static_cast<float> (kLanes);
    }

    float HarmonyGrid::nodeRadius (const VoiceSnapshot& s) const
    {
        // Nodes never grow beyond their lane, so neighbouring intervals don't overlap.
        const float levelNorm = (s.levelDb - kMinVoiceLevelDb) / (kMaxVoiceLevelDb - kMinVoiceLevelDb);
        const float maxRadius = std::min (11.0f * scale(), laneHeight() * 0.62f);
        return maxRadius * (0.6f + 0.4f * juce::jlimit (0.0f, 1.0f, levelNorm));
    }

    int HarmonyGrid::voiceAt (juce::Point<float> position) const
    {
        // The nearest node within reach wins. On an exact tie (stacked nodes),
        // the selected voice wins, as it is drawn on top.
        int best = -1;
        float bestDistance = std::numeric_limits<float>::max();
        const float reach = std::max (laneHeight() * 0.5f, 6.0f * scale());

        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            const float d = getNodePosition (v).getDistanceFrom (position);
            if (d > std::max (nodeRadius (readVoice (v)), reach) + 2.0f)
                continue;

            const bool closer = d < bestDistance - 0.01f;
            const bool tieWithSelected = std::abs (d - bestDistance) <= 0.01f && static_cast<int> (v) == selectedVoice;
            if (closer || tieWithSelected)
            {
                best = static_cast<int> (v);
                bestDistance = d;
            }
        }
        return best;
    }

    // ---- Editing ------------------------------------------------------------

    void HarmonyGrid::applyPosition (std::size_t voice, juce::Point<float> position, bool asGesture)
    {
        const auto& p = params[voice];
        const auto set = [asGesture] (juce::RangedAudioParameter* param, float value)
        {
            if (asGesture)
                setAsGesture (param, value);
            else
                param->setValueNotifyingHost (param->convertTo0to1 (value));
        };

        if (! keepInterval)
            set (p.interval, static_cast<float> (yToSteps (position.y)));

        if (! keepDelay)
        {
            const double ms = xToDelayMs (position.x);
            if (valueOf (p.sync) > 0.5f)
                set (p.division, static_cast<float> (nearestDivision (ms / 1000.0, bpm())));
            else
                set (p.delay, static_cast<float> (ms));
        }
        repaint();
    }

    void HarmonyGrid::moveVoiceTo (std::size_t voice, juce::Point<float> position)
    {
        keepInterval = keepDelay = false;
        applyPosition (voice, position, true);
    }

    void HarmonyGrid::nudgeLevel (std::size_t voice, float deltaDb)
    {
        auto* p = params[voice].level;
        setAsGesture (p, juce::jlimit (kMinVoiceLevelDb, kMaxVoiceLevelDb, valueOf (p) + deltaDb));
        repaint();
    }

    void HarmonyGrid::nudgePan (std::size_t voice, float deltaPercent)
    {
        auto* p = params[voice].pan;
        setAsGesture (p, juce::jlimit (-100.0f, 100.0f, valueOf (p) + deltaPercent));
        repaint();
    }

    void HarmonyGrid::nudgeDetune (std::size_t voice, float deltaCents)
    {
        auto* p = params[voice].detune;
        const auto limit = static_cast<float> (kMaxDetuneCents);
        setAsGesture (p, juce::jlimit (-limit, limit, valueOf (p) + deltaCents));
        repaint();
    }

    void HarmonyGrid::toggleMute (std::size_t voice)
    {
        setAsGesture (params[voice].mute, valueOf (params[voice].mute) > 0.5f ? 0.0f : 1.0f);
        repaint();
    }

    void HarmonyGrid::toggleSolo (std::size_t voice)
    {
        setAsGesture (params[voice].solo, valueOf (params[voice].solo) > 0.5f ? 0.0f : 1.0f);
        repaint();
    }

    void HarmonyGrid::toggleSync (std::size_t voice)
    {
        const auto& p = params[voice];
        const bool turningOn = valueOf (p.sync) < 0.5f;

        // Keep the node roughly where it was: pick the division nearest the free delay, and vice versa.
        if (turningOn)
            setAsGesture (p.division, static_cast<float> (nearestDivision (valueOf (p.delay) / 1000.0, bpm())));
        else
            setAsGesture (p.delay, static_cast<float> (voiceDelayMs (readVoice (voice))));

        setAsGesture (p.sync, turningOn ? 1.0f : 0.0f);
        repaint();
    }

    void HarmonyGrid::setDivision (std::size_t voice, int divisionIndex)
    {
        setAsGesture (params[voice].division, static_cast<float> (divisionIndex));
        repaint();
    }

    void HarmonyGrid::resetVoice (std::size_t voice)
    {
        const auto& p = params[voice];
        for (auto* param : { p.interval, p.detune, p.delay, p.sync, p.division, p.level, p.pan, p.mute, p.solo })
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->getDefaultValue());
            param->endChangeGesture();
        }
        repaint();
    }

    void HarmonyGrid::setSelectedVoice (int voice)
    {
        if (voice != selectedVoice)
        {
            selectedVoice = voice;
            repaint();
        }
    }

    // ---- Mouse --------------------------------------------------------------

    void HarmonyGrid::mouseDown (const juce::MouseEvent& e)
    {
        const int v = voiceAt (e.position);
        if (v < 0)
            return;

        setSelectedVoice (v);
        if (onVoiceSelected)
            onVoiceSelected (v);

        if (e.mods.isPopupMenu())
        {
            showVoiceMenu (static_cast<std::size_t> (v));
            return;
        }

        draggingVoice = v;
        dragStart = getNodePosition (static_cast<std::size_t> (v));
        keepInterval = keepDelay = false;

        const auto& p = params[static_cast<std::size_t> (v)];
        p.interval->beginChangeGesture();
        p.delay->beginChangeGesture();
        p.division->beginChangeGesture();
    }

    void HarmonyGrid::mouseDrag (const juce::MouseEvent& e)
    {
        if (draggingVoice < 0)
            return;

        const auto offset = e.position - e.mouseDownPosition;

        // Shift locks to whichever axis moved most.
        keepInterval = keepDelay = false;
        if (e.mods.isShiftDown())
        {
            if (std::abs (offset.x) >= std::abs (offset.y))
                keepInterval = true; // mostly sideways: move in time only
            else
                keepDelay = true;    // mostly vertical: change the interval only
        }

        applyPosition (static_cast<std::size_t> (draggingVoice), dragStart + offset, false);
    }

    void HarmonyGrid::mouseUp (const juce::MouseEvent&)
    {
        if (draggingVoice < 0)
            return;

        const auto& p = params[static_cast<std::size_t> (draggingVoice)];
        p.interval->endChangeGesture();
        p.delay->endChangeGesture();
        p.division->endChangeGesture();
        draggingVoice = -1;
        keepInterval = keepDelay = false;
    }

    void HarmonyGrid::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (const int v = voiceAt (e.position); v >= 0 && ! e.mods.isPopupMenu())
            toggleMute (static_cast<std::size_t> (v));
    }

    void HarmonyGrid::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        int v = voiceAt (e.position);
        if (v < 0)
            v = selectedVoice;
        if (v < 0)
            return;

        const float delta = wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
        const auto voice = static_cast<std::size_t> (v);

        if (e.mods.isShiftDown())
            nudgePan (voice, delta * 50.0f);
        else if (e.mods.isAltDown())
            nudgeDetune (voice, delta * 10.0f);
        else
            nudgeLevel (voice, delta * 12.0f);
    }

    void HarmonyGrid::mouseMove (const juce::MouseEvent& e)
    {
        const int v = voiceAt (e.position);
        if (v != hoverVoice)
        {
            hoverVoice = v;
            setMouseCursor (v >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void HarmonyGrid::showVoiceMenu (std::size_t voice)
    {
        const auto s = readVoice (voice);

        juce::PopupMenu divisions;
        for (std::size_t i = 0; i < kNoteDivisions.size(); ++i)
            divisions.addItem (100 + static_cast<int> (i), juce::String (kNoteDivisions[i].name.data()), true,
                               s.sync && s.division == static_cast<int> (i));

        juce::PopupMenu menu;
        menu.addSectionHeader ("Voice " + juce::String (static_cast<int> (voice) + 1));
        menu.addItem (1, "Mute", true, s.mute);
        menu.addItem (2, "Solo", true, s.solo);
        menu.addSeparator();
        menu.addItem (3, "Sync to tempo", true, s.sync);
        menu.addSubMenu ("Division", divisions);
        menu.addSeparator();
        menu.addItem (4, "Centre pan", s.pan != 0.0f);
        menu.addItem (5, "Reset detune", s.detune != 0.0f);
        menu.addItem (6, "Reset voice");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                            [safe = juce::Component::SafePointer<HarmonyGrid> (this), voice] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                auto& grid = *safe;
                                if (result == 1) grid.toggleMute (voice);
                                if (result == 2) grid.toggleSolo (voice);
                                if (result == 3) grid.toggleSync (voice);
                                if (result == 4) setAsGesture (grid.params[voice].pan, 0.0f);
                                if (result == 5) setAsGesture (grid.params[voice].detune, 0.0f);
                                if (result == 6) grid.resetVoice (voice);
                                if (result >= 100)
                                {
                                    if (valueOf (grid.params[voice].sync) < 0.5f)
                                        setAsGesture (grid.params[voice].sync, 1.0f);
                                    grid.setDivision (voice, result - 100);
                                }
                                grid.repaint();
                            });
    }

    // ---- Refresh ------------------------------------------------------------

    void HarmonyGrid::timerCallback()
    {
        bool changed = false;

        const int newKey = effectiveKey ? effectiveKey() : 0;
        const auto newScale = static_cast<Scale> (juce::roundToInt (valueOf (scaleParam)));
        changed |= newKey != key || newScale != scaleType;
        key = newKey;
        scaleType = newScale;

        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            const auto s = readVoice (v);
            changed |= ! (s == snapshot[v]);
            snapshot[v] = s;
        }

        const std::array<float, 4> loop { loopSyncParam->getValue(), loopDivisionParam->getValue(),
                                           loopDelayParam->getValue(), loopFeedbackParam->getValue() };
        changed |= loop != loopSnapshot;
        loopSnapshot = loop;

        const int note = trackedNote ? trackedNote() : -1;
        const double tempo = bpm ? bpm() : 120.0;
        changed |= note != lastTrackedNote || std::abs (tempo - lastBpm) > 0.01;
        lastTrackedNote = note;
        lastBpm = tempo;

        if (changed)
            repaint();
    }

    // ---- Painting -----------------------------------------------------------

    void HarmonyGrid::paint (juce::Graphics& g)
    {
        const float s = scale();
        const auto bounds = getLocalBounds().toFloat();

        g.setColour (Colours::panel);
        g.fillRoundedRectangle (bounds, 6.0f * s);

        const auto plot = getPlotArea();
        paintLanes (g, plot);
        paintTimeAxis (g, plot);

        for (std::size_t v = 0; v < kNumVoices; ++v)
            if (static_cast<int> (v) != selectedVoice)
                paintVoice (g, v);
        if (selectedVoice >= 0)
            paintVoice (g, static_cast<std::size_t> (selectedVoice));

        g.setColour (Colours::textDim.withAlpha (0.8f));
        g.setFont (font (10.5f * s));
        g.drawText ("Drag: interval + delay   Wheel: level   Shift+Wheel: pan   Alt+Wheel: detune   "
                    "Double-click: mute   Right-click: more",
                    bounds.withHeight (20.0f * s).withTrimmedLeft (104.0f * s).withTrimmedRight (10.0f * s),
                    juce::Justification::centredRight, true);

        g.setColour (Colours::outline);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f * s, 1.0f);
    }

    void HarmonyGrid::paintLanes (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        const float s = scale();
        const float lane = plot.getHeight() / static_cast<float> (kLanes);
        const bool labelEveryLane = lane >= 9.0f;
        const int note = trackedNote ? trackedNote() : -1;

        // Octave bands above and below unison, slightly shaded.
        for (const int top : { 7, -1 })
        {
            const float y0 = stepsToY (top) - lane * 0.5f;
            g.setColour (Colours::panelRaised.withAlpha (0.55f));
            g.fillRect (juce::Rectangle<float> (plot.getX(), y0, plot.getWidth(), lane * 7.0f));
        }

        for (int steps = -kMaxScaleSteps; steps <= kMaxScaleSteps; ++steps)
        {
            const float y = stepsToY (steps);
            const bool octave = steps % 7 == 0;

            if (steps == 0)
            {
                g.setColour (Colours::accent.withAlpha (0.08f));
                g.fillRect (juce::Rectangle<float> (plot.getX(), y - lane * 0.5f, plot.getWidth(), lane));
            }

            g.setColour (octave ? Colours::gridStrong : Colours::gridLine);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());

            if (! labelEveryLane && steps % 2 != 0 && ! octave)
                continue;

            const auto labelRow = juce::Rectangle<float> (0.0f, y - lane * 0.5f, 104.0f * s, lane);
            g.setFont (font (std::min (11.0f * s, lane * 0.95f), octave));
            g.setColour (octave ? Colours::text : Colours::textDim);
            g.drawText (intervalName (steps, scaleType), labelRow.withTrimmedLeft (6.0f * s).withWidth (52.0f * s),
                        juce::Justification::centredLeft, false);

            if (note >= 0)
            {
                const int harmony = note + diatonicShift (note, key, scaleType, steps);
                g.setColour (steps == 0 ? Colours::accent : Colours::textDim.withAlpha (0.75f));
                g.drawText (noteName (harmony), labelRow.withTrimmedLeft (58.0f * s).withTrimmedRight (4.0f * s),
                            juce::Justification::centredRight, false);
            }
        }
    }

    bool HarmonyGrid::isTimeAxisMusical() const
    {
        if (valueOf (loopSyncParam) > 0.5f)
            return true;
        for (std::size_t v = 0; v < kNumVoices; ++v)
            if (valueOf (params[v].sync) > 0.5f)
                return true;
        return false;
    }

    std::vector<HarmonyGrid::AxisTick> HarmonyGrid::getTimeAxisTicks() const
    {
        std::vector<AxisTick> ticks { { 0.0, "0" } };
        const double maxMs = kMaxVoiceDelaySeconds * 1000.0;

        if (! isTimeAxisMusical())
        {
            for (const double ms : kTimeTicksMs)
                if (ms > 0.0)
                    ticks.push_back ({ ms, ms < 1000.0 ? juce::String (static_cast<int> (ms))
                                                       : juce::String (ms / 1000.0, ms == 1500.0 || ms == 2400.0 ? 1 : 0) + " s" });
            ticks.front().label = "0 ms";
            return ticks;
        }

        // 1/16 and 1/8, then every quarter note of a 4/4 bar at the current tempo:
        // 1/4, 1/2, 3/4, 1 bar, 5/4, 6/4, 7/4, 2 bars, ...
        const double quarterMs = 60000.0 / std::clamp (bpm ? bpm() : 120.0, 20.0, 999.0);
        for (const auto& [quarters, name] : { std::pair { 0.25, "1/16" }, std::pair { 0.5, "1/8" } })
            if (quarters * quarterMs <= maxMs)
                ticks.push_back ({ quarters * quarterMs, name });

        for (int q = 1; q * quarterMs <= maxMs + 1.0e-6; ++q)
        {
            juce::String name;
            if (q % 4 == 0)
                name = juce::String (q / 4) + (q == 4 ? " bar" : " bars");
            else if (q == 2)
                name = "1/2";
            else
                name = juce::String (q) + "/4";
            ticks.push_back ({ q * quarterMs, name });
        }

        return ticks;
    }

    HarmonyGrid::LoopMarker HarmonyGrid::getLoopMarker() const
    {
        const bool synced = valueOf (loopSyncParam) > 0.5f;
        const auto division = static_cast<std::size_t> (juce::roundToInt (valueOf (loopDivisionParam)));
        const double ms = synced ? 1000.0 * divisionSeconds (division, bpm ? bpm() : 120.0, kMaxLoopDelaySeconds)
                                 : valueOf (loopDelayParam);
        const bool active = valueOf (loopFeedbackParam) > 0.0f;

        auto label = "Loop " + (synced ? juce::String (kNoteDivisions[division].name.data())
                                       : ms < 1000.0 ? juce::String (juce::roundToInt (ms)) + " ms" : juce::String (ms / 1000.0, 2) + " s");
        if (! active)
            label << " (off: Loop Fdbk 0%)";

        return { ms, label, active, ms > kMaxVoiceDelaySeconds * 1000.0 };
    }

    void HarmonyGrid::paintTimeAxis (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        const float s = scale();
        const bool musical = isTimeAxisMusical();
        g.setFont (font (10.0f * s));

        // Labels that would overlap the previous one are skipped (the line still shows).
        float lastLabelRight = -1.0e9f;
        for (const auto& tick : getTimeAxisTicks())
        {
            const float x = delayMsToX (tick.ms);
            g.setColour (tick.ms == 0.0 ? Colours::gridStrong : musical ? Colours::accent.withAlpha (0.22f) : Colours::gridLine);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());

            const float width = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), tick.label) + 6.0f * s;
            if (x - width * 0.5f < lastLabelRight)
                continue;
            g.setColour (musical && tick.ms > 0.0 ? Colours::accent : Colours::textDim);
            g.drawText (tick.label, juce::Rectangle<float> (x - width * 0.5f, plot.getBottom() + 3.0f * s, width, 16.0f * s),
                        juce::Justification::centred, false);
            lastLabelRight = x + width * 0.5f;
        }

        // Beat lines at the current tempo (quarter notes), dashed.
        const double tempo = bpm ? bpm() : 120.0;
        const double beatMs = 60000.0 / std::max (20.0, tempo);
        const float dashes[] = { 3.0f * s, 4.0f * s };
        g.setColour (Colours::accent.withAlpha (0.18f));
        for (double t = beatMs; t <= kMaxVoiceDelaySeconds * 1000.0; t += beatMs)
        {
            const float x = delayMsToX (t);
            g.drawDashedLine (juce::Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.0f);
        }

        if (musical)
        {
            g.setColour (Colours::textDim);
            g.drawText (juce::String (tempo, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " bpm",
                        juce::Rectangle<float> (plot.getRight() + 2.0f * s, plot.getBottom() + 3.0f * s, 54.0f * s, 16.0f * s),
                        juce::Justification::centredLeft, false);
        }

        paintLoopMarker (g, plot);
    }

    void HarmonyGrid::paintLoopMarker (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        const float s = scale();
        const auto marker = getLoopMarker();
        const float x = marker.beyondAxis ? plot.getRight() : delayMsToX (marker.ms);
        const auto colour = Colours::warning.withAlpha (marker.active ? 0.9f : 0.45f);

        g.setColour (colour);
        if (marker.active)
            g.drawLine (x, plot.getY(), x, plot.getBottom(), 1.5f * s);
        else
        {
            const float dashes[] = { 5.0f * s, 4.0f * s };
            g.drawDashedLine (juce::Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.2f * s);
        }

        // Label just inside the top of the plot, on the side with room.
        g.setFont (font (10.5f * s, marker.active));
        const auto text = marker.label + (marker.beyondAxis ? " >" : "");
        const float width = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 8.0f * s;
        const bool leftOfLine = x + width > plot.getRight();
        g.drawText (text, juce::Rectangle<float> (leftOfLine ? x - width - 2.0f * s : x + 4.0f * s, plot.getY() + 2.0f * s, width, 14.0f * s),
                    leftOfLine ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
    }
    void HarmonyGrid::paintVoice (juce::Graphics& g, std::size_t voice) const
    {
        const float s = scale();
        const auto v = readVoice (voice);
        const auto pos = getNodePosition (voice);
        const float r = nodeRadius (v);
        const auto colour = voiceColour (voice);
        const bool audible = isAudible (voice);
        const float levelNorm = juce::jlimit (0.0f, 1.0f, (v.levelDb - kMinVoiceLevelDb) / (kMaxVoiceLevelDb - kMinVoiceLevelDb));
        const auto plot = getPlotArea();

        // Trail from "now" to when the voice sounds.
        if (pos.x - r > plot.getX())
        {
            g.setColour (colour.withAlpha (audible ? 0.45f : 0.15f));
            g.drawLine (plot.getX(), pos.y, pos.x - r, pos.y, 2.0f * s);
        }

        if (static_cast<int> (voice) == selectedVoice)
        {
            g.setColour (colour.withAlpha (0.35f));
            g.drawEllipse (juce::Rectangle<float> (2 * (r + 6.0f * s), 2 * (r + 6.0f * s)).withCentre (pos), 2.0f * s);
        }

        const auto node = juce::Rectangle<float> (2 * r, 2 * r).withCentre (pos);
        if (audible)
        {
            g.setColour (colour.withAlpha (0.35f + 0.65f * levelNorm));
            g.fillEllipse (node);
            g.setColour (colour);
            g.drawEllipse (node, 1.5f * s);
        }
        else
        {
            juce::Path outline;
            outline.addEllipse (node);
            juce::Path dashed;
            const float dashes[] = { 3.0f * s, 3.0f * s };
            juce::PathStrokeType (1.5f * s).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (colour.withAlpha (0.6f));
            g.fillPath (dashed);
        }

        if (v.solo)
        {
            g.setColour (Colours::text);
            g.drawEllipse (node.expanded (3.5f * s), 1.5f * s);
        }

        if (static_cast<int> (voice) == hoverVoice)
        {
            g.setColour (Colours::text.withAlpha (0.3f));
            g.drawEllipse (node.expanded (1.5f * s), 1.0f * s);
        }

        g.setFont (font (std::min (11.0f * s, r * 1.35f), true));
        g.setColour (audible && levelNorm > 0.5f ? Colours::background : Colours::text);
        g.drawText (juce::String (static_cast<int> (voice) + 1), node, juce::Justification::centred, false);

        // Pan bar under the node.
        // Pan: a short bar just under the node.
        const auto bar = juce::Rectangle<float> (3.2f * r, std::max (2.0f, 0.3f * r))
                             .withCentre ({ pos.x, pos.y + r + std::max (2.5f, 0.35f * r) });
        g.setColour (Colours::outline);
        g.fillRoundedRectangle (bar, 1.0f * s);
        g.setColour (colour.withAlpha (audible ? 1.0f : 0.5f));
        const float panX = bar.getX() + bar.getWidth() * (v.pan + 100.0f) / 200.0f;
        g.fillRect (juce::Rectangle<float> (std::max (1.5f, 0.2f * r), bar.getHeight() * 2.2f).withCentre ({ panX, bar.getCentreY() }));

        // Tags: detune to the right, sync division above.
        g.setFont (font (10.0f * s));
        if (std::abs (v.detune) >= 0.05f)
        {
            g.setColour (colour.withAlpha (0.9f));
            g.drawText ((v.detune > 0 ? "+" : "") + juce::String (v.detune, 1) + "ct",
                        juce::Rectangle<float> (pos.x + r + 4.0f * s, pos.y - 7.0f * s, 52.0f * s, 14.0f * s),
                        juce::Justification::centredLeft, false);
        }
        if (v.sync)
        {
            g.setColour (Colours::accent);
            g.drawText (juce::String (kNoteDivisions[static_cast<std::size_t> (v.division)].name.data()),
                        juce::Rectangle<float> (pos.x - 24.0f * s, pos.y - r - 16.0f * s, 48.0f * s, 13.0f * s),
                        juce::Justification::centred, false);
        }
    }
} // namespace choirsix::ui
