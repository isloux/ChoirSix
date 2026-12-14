#include "Presets.h"

#include "Parameters.h"
#include "dsp/DiatonicMapper.hpp"

namespace choirsix
{
    namespace
    {
        struct VoiceSetting
        {
            int interval = 0;
            float pan = 0.0f;      // -100 .. 100
            float levelDb = 0.0f;
            float delayMs = 0.0f;
            float detune = 0.0f;   // cents
            int syncDivision = -1; // >= 0: tempo-synced to this division index
            bool muted = false;
        };

        const VoiceSetting off { 0, 0.0f, 0.0f, 0.0f, 0.0f, -1, true };

        // Division indices (see TempoSync.hpp): 5 = 1/16, 8 = 1/8, 10 = 1/8D,
        // 11 = 1/4, 13 = 1/4D, 14 = 1/2, 17 = 1/1.
        Preset make (juce::String name,
                     std::initializer_list<std::pair<const char*, float>> globals,
                     const std::array<VoiceSetting, kNumVoices>& voices)
        {
            Preset p { std::move (name), {} };
            for (const auto& [id, value] : globals)
                p.values.emplace_back (id, value);

            for (std::size_t v = 0; v < kNumVoices; ++v)
            {
                const auto& s = voices[v];
                const auto add = [&] (const char* suffix, float value) { p.values.emplace_back (ParamID::voice (v, suffix), value); };
                add ("Interval", static_cast<float> (s.interval));
                add ("Pan", s.pan);
                add ("Level", s.levelDb);
                add ("Delay", s.delayMs);
                add ("Detune", s.detune);
                add ("Sync", s.syncDivision >= 0 ? 1.0f : 0.0f);
                if (s.syncDivision >= 0)
                    add ("Division", static_cast<float> (s.syncDivision));
                add ("Mute", s.muted ? 1.0f : 0.0f);
            }
            return p;
        }

        constexpr float ionian = static_cast<float> (Scale::Ionian);
        constexpr float dorian = static_cast<float> (Scale::Dorian);
        constexpr float aeolian = static_cast<float> (Scale::Aeolian);
    } // namespace

    const std::vector<Preset>& factoryPresets()
    {
        static const std::vector<Preset> presets {
            make ("Init: Third and Fifth", { { ParamID::scale, ionian } },
                  { { { 2, -30 }, { 4, 30 }, off, off, off, off } }),

            make ("Octave Doubler", { { ParamID::mix, 45.0f } },
                  { { { 7, -35, -4 }, { -7, 35, -4 }, off, off, off, off } }),

            make ("Wide Unison Choir", { { ParamID::mix, 40.0f } },
                  { { { 0, -90, -6, 11, -12 }, { 0, 90, -6, 17, 10 }, { 0, -55, -6, 23, -7 },
                      { 0, 55, -6, 29, 6 }, { 0, -25, -6, 37, -3 }, { 0, 25, -6, 43, 13 } } }),

            make ("Minor Thirds Below", { { ParamID::key, 9.0f }, { ParamID::scale, aeolian } },
                  { { { -2, -40 }, { -4, 40, -2 }, off, off, off, off } }),

            make ("Dorian Cascade", { { ParamID::key, 2.0f }, { ParamID::scale, dorian }, { ParamID::mix, 55.0f } },
                  { { { 2, -50, 0, 0 }, { 4, 50, -2, 120 }, { 6, -25, -4, 240 }, { 7, 25, -6, 360 }, off, off } }),

            make ("Synced Arpeggio",
                  { { ParamID::loopSync, 1.0f }, { ParamID::loopDivision, 17.0f }, { ParamID::loopFeedback, 45.0f } },
                  { { { 2, -80, -3, 0, 0, 5 }, { 4, 80, -4, 0, 0, 8 }, { 7, -40, -6, 0, 0, 10 },
                      { 9, 40, -7, 0, 0, 11 }, { 11, -15, -9, 0, 0, 13 }, { 14, 15, -12, 0, 0, 14 } } }),

            make ("Rising Spiral", { { ParamID::feedback, 72.0f }, { ParamID::mix, 45.0f } },
                  { { { 4, 0, -2, 150 }, off, off, off, off, off } }),

            make ("Slapback Fifths", { { ParamID::mix, 40.0f } },
                  { { { 4, -50, -3, 95 }, { -3, 50, -3, 140 }, off, off, off, off } }),

            make ("Cathedral Loop", { { ParamID::loopDelay, 1200.0f }, { ParamID::loopFeedback, 65.0f }, { ParamID::mix, 55.0f } },
                  { { { 2, -60, -2, 0 }, { 4, 60, -3, 300 }, { 7, 0, -6, 600 }, off, off, off } }),

            make ("Sub Octave Thickener", { { ParamID::mix, 35.0f } },
                  { { { -7, 0, -3 }, { -14, 0, -9 }, off, off, off, off } }),
        };
        return presets;
    }

    void applyPreset (juce::AudioProcessorValueTreeState& state, const Preset& preset)
    {
        auto& processor = state.processor;

        for (auto* p : processor.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
            if (ranged == nullptr)
                continue;

            float normalised = ranged->getDefaultValue();
            for (const auto& [id, value] : preset.values)
                if (id == ranged->getParameterID())
                    normalised = ranged->convertTo0to1 (value);

            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (normalised);
            ranged->endChangeGesture();
        }
    }

    Preset capturePreset (juce::AudioProcessorValueTreeState& state, const juce::String& name)
    {
        Preset p { name, {} };
        for (auto* param : state.processor.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
                p.values.emplace_back (ranged->getParameterID(), ranged->convertFrom0to1 (ranged->getValue()));
        return p;
    }

    // ---- Files ----------------------------------------------------------------

    PresetFiles::PresetFiles (juce::File f) : folder (std::move (f)) {}

    juce::File PresetFiles::defaultFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("Subterra Software")
            .getChildFile ("ChoirSix")
            .getChildFile ("Presets");
    }

    juce::Array<juce::File> PresetFiles::list() const
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + kExtension);
        files.sort();
        return files;
    }

    juce::String PresetFiles::sanitiseName (const juce::String& name)
    {
        return juce::File::createLegalFileName (name.trim()).substring (0, 64).trim();
    }

    juce::File PresetFiles::save (const Preset& preset) const
    {
        const auto name = sanitiseName (preset.name);
        if (name.isEmpty() || ! folder.createDirectory().wasOk())
            return {};

        juce::XmlElement xml ("ChoirSixPreset");
        xml.setAttribute ("version", 1);
        xml.setAttribute ("name", name);
        for (const auto& [id, value] : preset.values)
        {
            auto* e = xml.createNewChildElement ("Param");
            e->setAttribute ("id", id);
            e->setAttribute ("value", value);
        }

        const auto file = folder.getChildFile (name + kExtension);
        return xml.writeTo (file) ? file : juce::File {};
    }

    std::optional<Preset> PresetFiles::load (const juce::File& file)
    {
        const auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName ("ChoirSixPreset"))
            return std::nullopt;

        Preset p { xml->getStringAttribute ("name", file.getFileNameWithoutExtension()), {} };
        for (const auto* e : xml->getChildWithTagNameIterator ("Param"))
            p.values.emplace_back (e->getStringAttribute ("id"), static_cast<float> (e->getDoubleAttribute ("value")));
        return p;
    }

    bool PresetFiles::remove (const juce::File& file) const
    {
        return file.isAChildOf (folder) && file.hasFileExtension (kExtension) && file.deleteFile();
    }
} // namespace choirsix
