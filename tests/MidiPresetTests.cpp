// Phase 7: MIDI key tracking, MIDI learn, presets.
// "Done when": presets load in a host browser -> checked by loading the built
// VST3 through JUCE's VST3 hosting code and reading its program list.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <set>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Presets.h"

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

    void processWithMidi (PluginProcessor& p, const juce::MidiBuffer& midi, int blockSize = 256)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        buffer.clear();
        auto copy = midi;
        p.processBlock (buffer, copy);
    }

    juce::MidiBuffer cc (int controller, int value)
    {
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::controllerEvent (1, controller, value), 0);
        return m;
    }

    struct TempFolder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("choirsix-preset-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
        TempFolder() { dir.createDirectory(); }
        ~TempFolder() { dir.deleteRecursively(); }
    };
} // namespace

// ---------------------------------------------------------------------------
// MIDI learn
// ---------------------------------------------------------------------------

TEST_CASE ("MidiLearn: learn, map, drain, forget", "[midi]")
{
    MidiLearn learn;

    learn.handleController (21, 100); // unmapped: nothing queued
    int applied = 0;
    learn.drain ([&] (int, float) { ++applied; });
    CHECK (applied == 0);

    learn.startLearning (7);
    CHECK (learn.getLearningParameter() == 7);
    learn.handleController (21, 127); // the learn candidate
    // The audio thread never writes the mapping: the learn completes in drain().
    CHECK (learn.getLearningParameter() == 7);
    CHECK (learn.getControllerFor (7) == MidiLearn::kNone);

    std::vector<std::pair<int, float>> got;
    learn.drain ([&] (int p, float v) { got.emplace_back (p, v); });
    CHECK (learn.getLearningParameter() == MidiLearn::kNone);
    CHECK (learn.getControllerFor (7) == 21);
    REQUIRE (got.size() == 1); // ... and the move that completed it is applied
    CHECK (got[0].first == 7);
    CHECK (got[0].second == 1.0f);

    // Re-learning the same parameter on another CC moves it (one CC per parameter).
    learn.startLearning (7);
    learn.handleController (22, 0);
    learn.handleController (21, 64); // also queued while learning, but CC 22 came first
    got.clear();
    learn.drain ([&] (int p, float v) { got.emplace_back (p, v); });
    CHECK (learn.getControllerFor (7) == 22);
    CHECK (got.size() == 1); // only the CC 22 move from the learn; CC 21 is free now

    // A CC can only drive one parameter: learning CC 22 for parameter 9 takes it from 7.
    learn.startLearning (9);
    learn.handleController (22, 10);
    learn.drain ([] (int, float) {});
    CHECK (learn.getControllerFor (9) == 22);
    CHECK (learn.getControllerFor (7) == MidiLearn::kNone);

    learn.forgetParameter (9);
    CHECK (learn.getMappings().empty());
}

TEST_CASE ("MidiLearn: a learn cancelled before the timer runs maps nothing", "[midi]")
{
    MidiLearn learn;
    learn.setMapping (30, 4);

    learn.startLearning (7);
    learn.handleController (30, 127); // queued as a learn candidate
    learn.cancelLearning();            // user cancels before drain()

    std::vector<std::pair<int, float>> got;
    learn.drain ([&] (int p, float v) { got.emplace_back (p, v); });
    CHECK (learn.getControllerFor (7) == MidiLearn::kNone);
    CHECK (learn.getControllerFor (4) == 30); // the existing mapping is untouched
    REQUIRE (got.size() == 1);                // and the move still drives it
    CHECK (got[0].first == 4);
}

TEST_CASE ("Plugin: a learned CC moves the parameter, and the map is saved with the session", "[midi][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 256);

    const int mixIndex = p.parameterIndex (ParamID::mix);
    REQUIRE (mixIndex >= 0);

    p.getMidiLearn().startLearning (mixIndex);
    processWithMidi (p, cc (74, 127));
    p.applyPendingMidiControllers();
    CHECK (valueOf (p, ParamID::mix) == Catch::Approx (100.0f));

    processWithMidi (p, cc (74, 0));
    p.applyPendingMidiControllers();
    CHECK (valueOf (p, ParamID::mix) == Catch::Approx (0.0f));

    // Unrelated controllers do nothing.
    processWithMidi (p, cc (75, 127));
    p.applyPendingMidiControllers();
    CHECK (valueOf (p, ParamID::mix) == Catch::Approx (0.0f));

    juce::MemoryBlock saved;
    p.getStateInformation (saved);

    PluginProcessor restored;
    restored.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    CHECK (restored.getMidiLearn().getControllerFor (restored.parameterIndex (ParamID::mix)) == 74);

    restored.prepareToPlay (48000.0, 256);
    processWithMidi (restored, cc (74, 64));
    restored.applyPendingMidiControllers();
    CHECK (valueOf (restored, ParamID::mix) == Catch::Approx (100.0f * 64.0f / 127.0f).margin (0.1));
}

TEST_CASE ("Plugin: learned CCs are applied by the processor's own timer", "[midi][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 256);

    p.getMidiLearn().setMapping (1, p.parameterIndex (ParamID::voice (2, "Level")));
    processWithMidi (p, cc (1, 0));
    juce::MessageManager::getInstance()->runDispatchLoopUntil (120); // timer at 30 Hz
    const auto value = valueOf (p, ParamID::voice (2, "Level"));
    CHECK (value <= kMinVoiceLevelDb + 1.0e-5f);
}

// ---------------------------------------------------------------------------
// MIDI key tracking
// ---------------------------------------------------------------------------

TEST_CASE ("Plugin: MIDI Key sets the key root from incoming notes", "[midi][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 256);

    setValue (p, ParamID::key, 2.0f); // D
    juce::MidiBuffer noteE;
    noteE.addEvent (juce::MidiMessage::noteOn (1, 64, 0.8f), 0); // E4

    // Off: notes are ignored.
    processWithMidi (p, noteE);
    CHECK (p.getEffectiveKey() == 2);
    CHECK_FALSE (p.isKeyFromMidi());

    // On: the last note's root becomes the key.
    setValue (p, ParamID::midiKey, 1.0f);
    processWithMidi (p, noteE);
    CHECK (p.getEffectiveKey() == 4);
    CHECK (p.isKeyFromMidi());

    juce::MidiBuffer noteBb;
    noteBb.addEvent (juce::MidiMessage::noteOn (1, 46, 0.8f), 10); // Bb2
    processWithMidi (p, noteBb);
    CHECK (p.getEffectiveKey() == 10);

    // Note-offs don't change it.
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 64), 0);
    processWithMidi (p, off);
    CHECK (p.getEffectiveKey() == 10);

    // Off again: back to the Key parameter.
    setValue (p, ParamID::midiKey, 0.0f);
    processWithMidi (p, {});
    CHECK (p.getEffectiveKey() == 2);
    CHECK_FALSE (p.isKeyFromMidi());
}

// ---------------------------------------------------------------------------
// Factory presets / host programs
// ---------------------------------------------------------------------------

TEST_CASE ("Presets: factory presets are host programs with unique names", "[presets][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;

    CHECK (p.getNumPrograms() == static_cast<int> (factoryPresets().size()));
    CHECK (p.getNumPrograms() >= 8);

    std::set<juce::String> names;
    for (int i = 0; i < p.getNumPrograms(); ++i)
    {
        CHECK (p.getProgramName (i).isNotEmpty());
        names.insert (p.getProgramName (i));
    }
    CHECK (names.size() == static_cast<std::size_t> (p.getNumPrograms()));

    // Every value in every preset refers to a real parameter and is in range.
    for (const auto& preset : factoryPresets())
        for (const auto& [id, value] : preset.values)
        {
            INFO (preset.name << ": " << id);
            auto* param = p.getState().getParameter (id);
            REQUIRE (param != nullptr);
            const auto& range = param->getNormalisableRange();
            CHECK ((value >= range.start && value <= range.end));
        }
}

TEST_CASE ("Presets: selecting a program sets every parameter, then audio runs clean", "[presets][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.prepareToPlay (48000.0, 512);

    for (int i = 0; i < p.getNumPrograms(); ++i)
    {
        // Scramble everything first: a preset must not depend on the previous state.
        juce::Random rng (i);
        for (auto* param : p.getParameters())
            param->setValueNotifyingHost (rng.nextFloat());

        p.setCurrentProgram (i);
        INFO (p.getProgramName (i));
        CHECK (p.getCurrentProgram() == i);
        CHECK (p.getPresetName() == p.getProgramName (i));

        const auto& preset = factoryPresets()[static_cast<std::size_t> (i)];
        for (auto* param : p.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
            float expected = ranged->getDefaultValue();
            for (const auto& [id, value] : preset.values)
                if (id == ranged->getParameterID())
                    expected = ranged->convertTo0to1 (value);
            INFO (ranged->getParameterID());
            CHECK (ranged->getValue() == Catch::Approx (expected).margin (1e-5));
        }

        // A second of a tone through the preset: finite, and something comes out.
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        double phase = 0.0;
        float peak = 0.0f;
        for (int b = 0; b < 94; ++b)
        {
            for (int s = 0; s < 512; ++s, phase += 220.0 / 48000.0)
                buffer.setSample (0, s, 0.3f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * phase))),
                buffer.setSample (1, s, buffer.getSample (0, s));
            p.processBlock (buffer, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < 512; ++s)
                {
                    REQUIRE (std::isfinite (buffer.getSample (ch, s)));
                    peak = std::max (peak, std::abs (buffer.getSample (ch, s)));
                }
        }
        CHECK (peak > 0.05f);
        CHECK (peak < 4.0f);
    }
}

TEST_CASE ("Presets: the selected program and its name survive save/restore", "[presets][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    PluginProcessor p;
    p.setCurrentProgram (5);
    setValue (p, ParamID::mix, 12.0f); // tweak after loading

    juce::MemoryBlock saved;
    p.getStateInformation (saved);

    PluginProcessor restored;
    restored.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    CHECK (restored.getCurrentProgram() == 5);
    CHECK (restored.getPresetName() == p.getProgramName (5));
    CHECK (valueOf (restored, ParamID::mix) == Catch::Approx (12.0f)); // the tweak, not the preset value
}

// ---------------------------------------------------------------------------
// User presets
// ---------------------------------------------------------------------------

TEST_CASE ("User presets: save, list, load, step through, delete", "[presets][plugin]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    TempFolder temp;
    PluginProcessor p;
    p.setPresetFolder (temp.dir);

    setValue (p, ParamID::voice (3, "Interval"), -6.0f);
    setValue (p, ParamID::voice (3, "Mute"), 0.0f);
    setValue (p, ParamID::loopFeedback, 33.0f);

    const auto file = p.saveUserPreset ("  My Stack: v1/2  ");
    REQUIRE (file.existsAsFile());
    CHECK (file.getParentDirectory() == temp.dir);
    CHECK (p.getPresetName() == file.getFileNameWithoutExtension());
    CHECK_FALSE (file.getFileName().containsAnyOf ("/:\\")); // illegal characters removed

    // MIDI map must not be touched by loading presets.
    p.getMidiLearn().setMapping (11, p.parameterIndex (ParamID::feedback));

    p.setCurrentProgram (1);
    CHECK (valueOf (p, ParamID::voice (3, "Interval")) != -6.0f);

    REQUIRE (p.loadUserPreset (file));
    CHECK (valueOf (p, ParamID::voice (3, "Interval")) == -6.0f);
    CHECK (valueOf (p, ParamID::voice (3, "Mute")) < 0.5f);
    CHECK (valueOf (p, ParamID::loopFeedback) == Catch::Approx (33.0f));
    CHECK (p.getMidiLearn().getControllerFor (p.parameterIndex (ParamID::feedback)) == 11);

    // Combined list: factory presets first, then the user preset; next/previous wrap around.
    const auto entries = p.getPresetEntries();
    REQUIRE (entries.size() == factoryPresets().size() + 1);
    CHECK (entries.back().file == file);

    p.stepPreset (1); // from the user preset (last) -> wraps to the first factory preset
    CHECK (p.getPresetName() == factoryPresets().front().name);
    p.stepPreset (-1);
    CHECK (p.getPresetName() == file.getFileNameWithoutExtension());

    CHECK (p.getPresetFiles().remove (file));
    CHECK (p.getPresetEntries().size() == factoryPresets().size());

    // Corrupt files are rejected, not half-loaded.
    const auto bad = temp.dir.getChildFile (juce::String ("Broken") + PresetFiles::kExtension);
    bad.replaceWithText ("<not xml");
    CHECK_FALSE (p.loadUserPreset (bad));
}

TEST_CASE ("User presets: files from a future version with unknown parameters still load", "[presets]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    TempFolder temp;
    PluginProcessor p;

    const auto file = temp.dir.getChildFile (juce::String ("Future") + PresetFiles::kExtension);
    file.replaceWithText (R"(<ChoirSixPreset version="7" name="Future">
                               <Param id="mix" value="70"/>
                               <Param id="someNewParameter" value="3"/>
                             </ChoirSixPreset>)");

    REQUIRE (p.loadUserPreset (file));
    CHECK (valueOf (p, ParamID::mix) == Catch::Approx (70.0f));
    CHECK (valueOf (p, ParamID::feedback) == 0.0f); // missing -> default
}

// ---------------------------------------------------------------------------
// Editor: preset bar and MIDI-learn menu
// ---------------------------------------------------------------------------

TEST_CASE ("Editor: preset menu loads presets, MIDI-learn menu starts learning", "[presets][midi][ui]")
{
    juce::ScopedJuceInitialiser_GUI juce;
    TempFolder temp;
    PluginProcessor p;
    p.setPresetFolder (temp.dir);
    std::unique_ptr<PluginEditor> editor (dynamic_cast<PluginEditor*> (p.createEditor()));
    REQUIRE (editor != nullptr);

    auto& bar = editor->getPresetBar();
    const auto menu = bar.buildMenu();
    CHECK (menu.getNumItems() >= static_cast<int> (factoryPresets().size()));

    bar.handleMenuResult (100 + 2); // third factory preset
    CHECK (p.getPresetName() == factoryPresets()[2].name);

    auto& learnMenu = editor->getMidiLearnMenu();
    const juce::String id = ParamID::voice (0, "Pan");
    learnMenu.handleMenuResult (id, 1); // "MIDI Learn"
    CHECK (p.getMidiLearn().getLearningParameter() == p.parameterIndex (id));

    juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    CHECK (editor->getStatusText().contains ("MIDI Learn"));

    learnMenu.handleMenuResult (id, 3); // "Cancel MIDI Learn"
    CHECK (p.getMidiLearn().getLearningParameter() == MidiLearn::kNone);
    editor.reset();
}

// ---------------------------------------------------------------------------
// Host view: load the built VST3 the way a host does
// ---------------------------------------------------------------------------

namespace
{
    std::unique_ptr<juce::AudioPluginInstance> loadBuiltVst3()
    {
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> types;
        format.findAllTypesForFile (types, juce::File { CHOIRSIX_VST3_PATH }.getFullPathName());
        if (types.size() != 1)
            return nullptr;
        juce::String error;
        return format.createInstanceFromDescription (*types[0], 48000.0, 512, error);
    }
} // namespace

TEST_CASE ("VST3: restoring state puts back the exact host-visible value of every parameter", "[presets][vst3]")
{
    // Same procedure as pluginval's "Plugin state restoration": for each parameter,
    // set a random raw value, restore the saved state, expect the original value back.
    juce::ScopedJuceInitialiser_GUI juce;
    auto instance = loadBuiltVst3();
    REQUIRE (instance != nullptr);

    juce::MemoryBlock original;
    instance->getStateInformation (original);

    juce::Random rng (12345);
    for (auto* param : instance->getParameters())
    {
        if (! param->isAutomatable() || param->isMetaParameter())
            continue;

        const float before = param->getValue();
        param->setValue (rng.nextFloat());
        instance->setStateInformation (original.getData(), static_cast<int> (original.getSize()));

        INFO (param->getName (64));
        CHECK (param->getValue() == Catch::Approx (before).margin (1e-4));
    }
}

TEST_CASE ("VST3: a host sees the factory presets in the plugin's program list", "[presets][vst3]")
{
    juce::ScopedJuceInitialiser_GUI juce;

    const juce::File bundle { CHOIRSIX_VST3_PATH };
    REQUIRE (bundle.exists());

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, bundle.getFullPathName());
    REQUIRE (types.size() == 1);
    CHECK (types[0]->name == "ChoirSix");

    juce::String error;
    auto instance = format.createInstanceFromDescription (*types[0], 48000.0, 512, error);
    INFO (error);
    REQUIRE (instance != nullptr);

    REQUIRE (instance->getNumPrograms() == static_cast<int> (factoryPresets().size()));
    for (int i = 0; i < instance->getNumPrograms(); ++i)
        CHECK (instance->getProgramName (i) == factoryPresets()[static_cast<std::size_t> (i)].name);

    // Selecting a program through the host changes the plugin's parameters.
    juce::AudioProcessorParameter* mix = nullptr;
    for (auto* param : instance->getParameters())
        if (param->getName (64) == "Mix")
            mix = param;
    REQUIRE (mix != nullptr);

    instance->setCurrentProgram (2); // "Wide Unison Choir": Mix 40%
    juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    CHECK (instance->getCurrentProgram() == 2);
    CHECK (mix->getText (mix->getValue(), 32).startsWith ("40"));

    instance->setCurrentProgram (1); // "Octave Doubler": Mix 45%
    juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    CHECK (mix->getText (mix->getValue(), 32).startsWith ("45"));
}
