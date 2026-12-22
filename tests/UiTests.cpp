// Phase 6 acceptance: every parameter is editable from the grid (as host
// gestures), the editor lays out at every allowed size, and it renders
// correctly at 1x and 2x (HiDPI). Snapshots are saved for visual review.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <set>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "dsp/TempoSync.hpp"

using namespace choirsix;

namespace
{
    float valueOf (PluginProcessor& p, const juce::String& id)
    {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        return param->convertFrom0to1 (param->getValue());
    }

    void setValue (PluginProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getState().getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    struct GestureCounter final : juce::AudioProcessorListener
    {
        int begins = 0, ends = 0;
        std::set<int> changed;

        void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float) override { changed.insert (index); }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++begins; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++ends; }
    };

    juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> pos, juce::Point<float> downPos,
                                 juce::ModifierKeys mods = {}, int clicks = 1, bool dragged = false)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), pos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                 &c, &c, now, downPos, now, clicks, dragged };
    }

    struct Fixture
    {
        juce::ScopedJuceInitialiser_GUI juce;
        PluginProcessor processor;
        std::unique_ptr<PluginEditor> editor;

        Fixture()
        {
            editor.reset (dynamic_cast<PluginEditor*> (processor.createEditor()));
            REQUIRE (editor != nullptr);
        }

        ~Fixture() { editor.reset(); }
    };
} // namespace

TEST_CASE ("UI: grid geometry round-trips", "[ui]")
{
    Fixture f;
    auto& grid = f.editor->getGrid();

    for (int steps = -kMaxScaleSteps; steps <= kMaxScaleSteps; ++steps)
        CHECK (grid.yToSteps (grid.stepsToY (steps)) == steps);

    for (const double ms : { 0.0, 10.0, 125.0, 300.0, 999.0, 2400.0 })
        CHECK (grid.xToDelayMs (grid.delayMsToX (ms)) == Catch::Approx (ms).margin (0.05));

    // Lanes go up the screen, time goes right.
    CHECK (grid.stepsToY (5) < grid.stepsToY (-5));
    CHECK (grid.delayMsToX (100.0) < grid.delayMsToX (1000.0));
}

TEST_CASE ("UI: every per-voice parameter can be edited from the grid, as host gestures", "[ui]")
{
    Fixture f;
    auto& p = f.processor;
    auto& grid = f.editor->getGrid();

    GestureCounter gestures;
    p.addListener (&gestures);

    for (std::size_t v = 0; v < kNumVoices; ++v)
    {
        INFO ("voice " << v + 1);
        const auto id = [v] (const char* s) { return ParamID::voice (v, s); };

        // Interval + delay by moving the node.
        grid.moveVoiceTo (v, { grid.delayMsToX (500.0), grid.stepsToY (-5) });
        CHECK (valueOf (p, id ("Interval")) == -5.0f);
        CHECK (valueOf (p, id ("Delay")) == Catch::Approx (500.0).margin (1.0));

        // Level, pan, detune with the wheel actions.
        const float levelBefore = valueOf (p, id ("Level"));
        grid.nudgeLevel (v, -6.0f);
        CHECK (valueOf (p, id ("Level")) == Catch::Approx (levelBefore - 6.0f).margin (0.11));

        grid.nudgePan (v, 40.0f);
        CHECK (valueOf (p, id ("Pan")) == Catch::Approx (std::min (100.0f, kVoiceDefaults[v].panPercent + 40.0f)));

        grid.nudgeDetune (v, -12.5f);
        CHECK (valueOf (p, id ("Detune")) == Catch::Approx (-12.5f).margin (0.05));

        // Mute, solo.
        const bool muted = valueOf (p, id ("Mute")) > 0.5f;
        grid.toggleMute (v);
        CHECK ((valueOf (p, id ("Mute")) > 0.5f) == ! muted);
        grid.toggleSolo (v);
        CHECK (valueOf (p, id ("Solo")) > 0.5f);
        grid.toggleSolo (v);

        // Sync on: keeps the node near 500 ms -> 1/4 at 120 bpm. Then drag snaps to divisions.
        grid.toggleSync (v);
        CHECK (valueOf (p, id ("Sync")) > 0.5f);
        CHECK (kNoteDivisions[static_cast<std::size_t> (valueOf (p, id ("Division")))].name == "1/4");

        grid.moveVoiceTo (v, { grid.delayMsToX (250.0), grid.stepsToY (2) });
        CHECK (kNoteDivisions[static_cast<std::size_t> (valueOf (p, id ("Division")))].name == "1/8");
        CHECK (valueOf (p, id ("Interval")) == 2.0f);

        grid.setDivision (v, 13);
        CHECK (valueOf (p, id ("Division")) == 13.0f);

        // Reset puts everything back to the factory defaults.
        grid.resetVoice (v);
        CHECK (valueOf (p, id ("Interval")) == static_cast<float> (kVoiceDefaults[v].interval));
        CHECK (valueOf (p, id ("Sync")) < 0.5f);
        CHECK (std::abs (valueOf (p, id ("Detune"))) < 1.0e-5f);
    }

    // All 9 parameters of every voice were touched, and every gesture was closed.
    CHECK (gestures.changed.size() >= ParamID::voiceSuffixes.size() * kNumVoices);
    CHECK (gestures.begins > 0);
    CHECK (gestures.begins == gestures.ends);

    p.removeListener (&gestures);
}

TEST_CASE ("UI: a real mouse drag moves a node as one gesture per parameter", "[ui]")
{
    Fixture f;
    auto& p = f.processor;
    auto& grid = f.editor->getGrid();

    GestureCounter gestures;
    p.addListener (&gestures);

    const auto start = grid.getNodePosition (0);
    const juce::Point<float> target { grid.delayMsToX (750.0), grid.stepsToY (4) };

    grid.mouseDown (mouseEvent (grid, start, start));
    CHECK (grid.getSelectedVoice() == 0);
    for (int i = 1; i <= 10; ++i)
    {
        const auto pos = start + (target - start) * (static_cast<float> (i) / 10.0f);
        grid.mouseDrag (mouseEvent (grid, pos, start, {}, 1, true));
    }
    grid.mouseUp (mouseEvent (grid, target, start, {}, 1, true));

    CHECK (valueOf (p, ParamID::voice (0, "Interval")) == 4.0f);
    CHECK (valueOf (p, ParamID::voice (0, "Delay")) == Catch::Approx (750.0).margin (2.0));
    CHECK (gestures.begins == 3); // interval, delay, division: one gesture each for the whole drag
    CHECK (gestures.ends == 3);

    // Shift-drag sideways keeps the interval.
    const auto from = grid.getNodePosition (0);
    const auto to = from + juce::Point<float> (-120.0f, 30.0f);
    grid.mouseDown (mouseEvent (grid, from, from));
    grid.mouseDrag (mouseEvent (grid, to, from, juce::ModifierKeys::shiftModifier, 1, true));
    grid.mouseUp (mouseEvent (grid, to, from, juce::ModifierKeys::shiftModifier, 1, true));
    CHECK (valueOf (p, ParamID::voice (0, "Interval")) == 4.0f);
    CHECK (valueOf (p, ParamID::voice (0, "Delay")) < 700.0f);

    // Double-click mutes, wheel changes level.
    const auto pos = grid.getNodePosition (1);
    grid.mouseDoubleClick (mouseEvent (grid, pos, pos, {}, 2));
    CHECK (valueOf (p, ParamID::voice (1, "Mute")) > 0.5f);

    juce::MouseWheelDetails wheel { 0.0f, 0.25f, false, false, false };
    const float before = valueOf (p, ParamID::voice (1, "Level"));
    grid.mouseWheelMove (mouseEvent (grid, pos, pos), wheel);
    CHECK (valueOf (p, ParamID::voice (1, "Level")) == Catch::Approx (std::min (kMaxVoiceLevelDb, before + 3.0f)).margin (0.11));

    p.removeListener (&gestures);
}

TEST_CASE ("UI: clicking empty grid space changes nothing", "[ui]")
{
    Fixture f;
    auto& grid = f.editor->getGrid();
    GestureCounter gestures;
    f.processor.addListener (&gestures);

    const juce::Point<float> empty { grid.delayMsToX (2000.0), grid.stepsToY (-13) };
    REQUIRE (grid.voiceAt (empty) == -1);
    grid.mouseDown (mouseEvent (grid, empty, empty));
    grid.mouseDrag (mouseEvent (grid, empty + juce::Point<float> (-50.0f, -50.0f), empty, {}, 1, true));
    grid.mouseUp (mouseEvent (grid, empty, empty));

    CHECK (gestures.begins == 0);
    CHECK (gestures.changed.empty());
    f.processor.removeListener (&gestures);
}

TEST_CASE ("UI: lays out cleanly at every allowed size", "[ui]")
{
    Fixture f;
    auto& e = *f.editor;

    for (const auto [w, h] : { std::pair { PluginEditor::kMinWidth, PluginEditor::kMinHeight },
                               std::pair { PluginEditor::kDefaultWidth, PluginEditor::kDefaultHeight },
                               std::pair { 1600, 900 },
                               std::pair { PluginEditor::kMaxWidth, PluginEditor::kMaxHeight } })
    {
        e.setSize (w, h);
        INFO ("size " << w << " x " << h);
        CHECK (e.getWidth() == w);

        for (auto* child : e.getChildren())
        {
            if (! child->isVisible() || dynamic_cast<juce::TooltipWindow*> (child) != nullptr)
                continue;
            INFO (child->getName() << " " << child->getBounds().toString());
            CHECK (e.getLocalBounds().contains (child->getBounds()));
            CHECK (! child->getBounds().isEmpty());
        }

        // The six strips don't overlap each other or the grid.
        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            CHECK_FALSE (e.getStrip (v).getBounds().intersects (e.getGrid().getBounds()));
            if (v > 0)
                CHECK_FALSE (e.getStrip (v).getBounds().intersects (e.getStrip (v - 1).getBounds()));
        }
    }

    // Host and corner resizes go through the constrainer: it can't get smaller than the minimum.
    e.setBoundsConstrained ({ 0, 0, 300, 200 });
    CHECK (e.getWidth() >= PluginEditor::kMinWidth);
    CHECK (e.getHeight() >= PluginEditor::kMinHeight);
}

TEST_CASE ("UI: the time axis switches to bar divisions when anything is synced", "[ui][sync]")
{
    Fixture f;
    auto& p = f.processor;
    auto& grid = f.editor->getGrid();

    auto labels = [&grid]
    {
        std::map<juce::String, double> m;
        for (const auto& t : grid.getTimeAxisTicks())
            m[t.label] = t.ms;
        return m;
    };

    // Nothing synced: milliseconds, on the skewed scale (short delays get more room).
    CHECK_FALSE (grid.isTimeAxisMusical());
    CHECK (grid.delayMsToX (500.0) - grid.delayMsToX (0.0) > grid.delayMsToX (1000.0) - grid.delayMsToX (500.0));
    CHECK (labels().contains ("500"));
    CHECK_FALSE (labels().contains ("1/4"));

    // Loop synced: musical divisions at the tempo (120 bpm until a host reports one).
    setValue (p, ParamID::loopSync, 1.0f);
    REQUIRE (grid.isTimeAxisMusical());
    const auto musical = labels();
    CHECK (musical.at ("1/16") == Catch::Approx (125.0));
    CHECK (musical.at ("1/8") == Catch::Approx (250.0));
    CHECK (musical.at ("1/4") == Catch::Approx (500.0));
    CHECK (musical.at ("1/2") == Catch::Approx (1000.0));
    CHECK (musical.at ("1 bar") == Catch::Approx (2000.0));
    CHECK_FALSE (musical.contains ("2 bars")); // 4 s: beyond the 2.4 s grid

    // Synced: linear time, so equal musical steps are equal distances.
    const float x0 = grid.delayMsToX (0.0), xQuarter = grid.delayMsToX (500.0);
    const float xHalf = grid.delayMsToX (1000.0), xBar = grid.delayMsToX (2000.0);
    CHECK (xHalf - xQuarter == Catch::Approx (xQuarter - x0).margin (0.01));
    CHECK (xBar - xHalf == Catch::Approx (2.0f * (xHalf - xQuarter)).margin (0.01));
    CHECK (grid.delayMsToX (2400.0) == Catch::Approx (grid.getPlotArea().getRight()));
    for (const double ms : { 0.0, 125.0, 333.3, 1500.0, 2400.0 })
        CHECK (grid.xToDelayMs (grid.delayMsToX (ms)) == Catch::Approx (ms).margin (0.05));
    CHECK (musical.at ("3/4") == Catch::Approx (1500.0));

    // A synced voice alone also switches it.
    setValue (p, ParamID::loopSync, 0.0f);
    setValue (p, ParamID::voice (3, "Sync"), 1.0f);
    CHECK (grid.isTimeAxisMusical());
}

TEST_CASE ("UI: the loop marker shows the loop length and whether it is on", "[ui][sync]")
{
    Fixture f;
    auto& p = f.processor;
    auto& grid = f.editor->getGrid();

    // Default: 500 ms, Loop Feedback 0% -> shown as off.
    auto m = grid.getLoopMarker();
    CHECK (m.ms == Catch::Approx (500.0));
    CHECK_FALSE (m.active);
    CHECK (m.label.contains ("off"));

    // Synced to 1/4 at 120 bpm, with feedback: on.
    setValue (p, ParamID::loopSync, 1.0f);
    setValue (p, ParamID::loopDivision, 11.0f); // 1/4
    setValue (p, ParamID::loopFeedback, 50.0f);
    m = grid.getLoopMarker();
    CHECK (m.ms == Catch::Approx (500.0));
    CHECK (m.active);
    CHECK (m.label == "Loop 1/4");
    CHECK_FALSE (m.beyondAxis);

    // A free 3.5 s loop is past the 2.4 s grid: marked at the edge.
    setValue (p, ParamID::loopSync, 0.0f);
    setValue (p, ParamID::loopDelay, 3500.0f);
    m = grid.getLoopMarker();
    CHECK (m.beyondAxis);
    CHECK (m.label.contains ("3.5"));
}

TEST_CASE ("UI: a delay knob and its division menu are never shown together", "[ui][sync]")
{
    // Each pair shares one spot: the knob when free, the menu when synced.
    auto check = [] (PluginEditor& e, bool loopSynced, bool voiceSynced, const char* when)
    {
        INFO (when);
        int loopVisible = 0, loopMenus = 0;
        int voiceKnobs = 0, voiceMenus = 0;

        std::function<void (juce::Component&, bool)> visit = [&] (juce::Component& c, bool inStrip)
        {
            const bool strip = inStrip || dynamic_cast<ui::VoiceStrip*> (&c) != nullptr;
            for (auto* child : c.getChildren())
            {
                if (child->isVisible())
                {
                    const auto id = child->getProperties()["choirsixParameterId"].toString();
                    if (id == ParamID::loopDelay) ++loopVisible;
                    if (! strip && dynamic_cast<juce::ComboBox*> (child) != nullptr
                        && dynamic_cast<juce::ComboBox*> (child)->getNumItems() == static_cast<int> (kNoteDivisions.size()))
                        ++loopMenus;
                    if (strip && id == ParamID::voice (0, "Delay")) ++voiceKnobs;
                    if (strip && dynamic_cast<juce::ComboBox*> (child) != nullptr
                        && child->getParentComponent() == &e.getStrip (0))
                        ++voiceMenus;
                }
                visit (*child, strip);
            }
        };
        visit (e, false);

        CHECK (loopVisible == (loopSynced ? 0 : 1));
        CHECK (loopMenus == (loopSynced ? 1 : 0));
        CHECK (voiceKnobs == (voiceSynced ? 0 : 1));
        CHECK (voiceMenus == (voiceSynced ? 1 : 0));
    };

    for (const bool syncedAtOpen : { false, true })
    {
        juce::ScopedJuceInitialiser_GUI juce;
        PluginProcessor p;
        setValue (p, ParamID::loopSync, syncedAtOpen ? 1.0f : 0.0f);
        setValue (p, ParamID::voice (0, "Sync"), syncedAtOpen ? 1.0f : 0.0f);

        // Open the window (as a host does after loading a session), let the refresh run.
        std::unique_ptr<PluginEditor> e (dynamic_cast<PluginEditor*> (p.createEditor()));
        REQUIRE (e != nullptr);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
        check (*e, syncedAtOpen, syncedAtOpen, syncedAtOpen ? "opened with sync on" : "opened with sync off");

        // Toggle while open, both ways.
        for (const bool on : { ! syncedAtOpen, syncedAtOpen })
        {
            setValue (p, ParamID::loopSync, on ? 1.0f : 0.0f);
            setValue (p, ParamID::voice (0, "Sync"), on ? 1.0f : 0.0f);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            check (*e, on, on, on ? "toggled on while open" : "toggled off while open");
        }
        e.reset();
    }
}

TEST_CASE ("UI: slider value readouts have no box outline", "[ui]")
{
    Fixture f;

    int labels = 0;
    std::function<void (juce::Component&)> visit = [&] (juce::Component& c)
    {
        if (auto* slider = dynamic_cast<juce::Slider*> (&c))
            for (auto* child : slider->getChildren())
                if (auto* label = dynamic_cast<juce::Label*> (child))
                {
                    ++labels;
                    INFO ("slider '" << slider->getName() << "' value label outline "
                                     << label->findColour (juce::Label::outlineColourId).toDisplayString (true));
                    CHECK (label->findColour (juce::Label::outlineColourId).isTransparent());
                }
        for (auto* child : c.getChildren())
            visit (*child);
    };
    visit (*f.editor);
    CHECK (labels > 20);
}

TEST_CASE ("UI: renders at 1x and 2x (HiDPI) and saves snapshots", "[ui]")
{
    Fixture f;
    auto& p = f.processor;

    // A busy, representative state: all voices on, some synced, detuned, soloed.
    for (std::size_t v = 0; v < kNumVoices; ++v)
    {
        setValue (p, ParamID::voice (v, "Mute"), 0.0f);
        setValue (p, ParamID::voice (v, "Delay"), static_cast<float> (v) * 180.0f);
        setValue (p, ParamID::voice (v, "Level"), -static_cast<float> (v) * 4.0f);
    }
    setValue (p, ParamID::voice (2, "Sync"), 1.0f);
    setValue (p, ParamID::voice (2, "Division"), 9.0f);
    setValue (p, ParamID::voice (4, "Detune"), 14.0f);
    setValue (p, ParamID::voice (5, "Mute"), 1.0f);
    setValue (p, ParamID::loopSync, 1.0f);

    auto& e = *f.editor;
    e.setSize (PluginEditor::kDefaultWidth, PluginEditor::kDefaultHeight);
    e.getGrid().setSelectedVoice (1);

    // Let the 30 Hz refresh timers pick up the new state.
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);

    const juce::File dir { CHOIRSIX_SNAPSHOT_DIR };
    REQUIRE (dir.createDirectory().wasOk());

    for (const float scale : { 1.0f, 2.0f })
    {
        const auto image = e.createComponentSnapshot (e.getLocalBounds(), true, scale);
        INFO ("scale " << scale);
        REQUIRE (image.isValid());
        CHECK (image.getWidth() == juce::roundToInt (static_cast<float> (e.getWidth()) * scale));
        CHECK (image.getHeight() == juce::roundToInt (static_cast<float> (e.getHeight()) * scale));

        // Something was actually drawn: the voice colours appear.
        int voicePixels = 0;
        const auto teal = ui::voiceColour (0);
        for (int y = 0; y < image.getHeight(); y += 2)
            for (int x = 0; x < image.getWidth(); x += 2)
            {
                const auto c = image.getPixelAt (x, y);
                voicePixels += std::abs (c.getRed() - teal.getRed()) < 12 && std::abs (c.getGreen() - teal.getGreen()) < 12
                                && std::abs (c.getBlue() - teal.getBlue()) < 12 ? 1 : 0;
            }
        CHECK (voicePixels > 50);

        const auto file = dir.getChildFile ("editor@" + juce::String (scale, 0) + "x.png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        juce::PNGImageFormat png;
        CHECK (png.writeImageToStream (image, out));
    }
}
