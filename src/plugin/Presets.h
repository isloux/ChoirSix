#pragma once

// Factory presets (original designs) and user preset files.
//
// A preset is a set of (parameter ID, value) pairs. Applying one sets every
// parameter to its default first, then the listed values, so presets are
// complete and don't depend on what was loaded before. Unknown IDs are
// ignored and missing ones fall back to the default, so preset files survive
// parameters being added or removed in later versions.
//
// All of this runs on the message thread.

#include <juce_audio_processors/juce_audio_processors.h>

#include <optional>
#include <vector>

namespace choirsix
{
    struct Preset
    {
        juce::String name;
        std::vector<std::pair<juce::String, float>> values; // parameter ID -> plain (denormalised) value
    };

    [[nodiscard]] const std::vector<Preset>& factoryPresets();

    // Defaults for everything, then the preset's values. Each change is a host gesture.
    void applyPreset (juce::AudioProcessorValueTreeState&, const Preset&);

    // The current parameter values as a preset.
    [[nodiscard]] Preset capturePreset (juce::AudioProcessorValueTreeState&, const juce::String& name);

    // User presets: one XML file per preset (".choirsixpreset") in a folder.
    class PresetFiles
    {
    public:
        static constexpr const char* kExtension = ".choirsixpreset";

        explicit PresetFiles (juce::File folder = defaultFolder());

        // %APPDATA%/Subterra Software/ChoirSix/Presets (or the macOS/Linux equivalent).
        [[nodiscard]] static juce::File defaultFolder();

        [[nodiscard]] const juce::File& getFolder() const noexcept { return folder; }
        [[nodiscard]] juce::Array<juce::File> list() const; // sorted by name

        // Writes (or overwrites) <folder>/<name>.choirsixpreset. Returns the file, or {} on failure.
        juce::File save (const Preset&) const;
        [[nodiscard]] static std::optional<Preset> load (const juce::File&);
        bool remove (const juce::File&) const;

        // Names can't contain path separators or characters that are illegal in file names.
        [[nodiscard]] static juce::String sanitiseName (const juce::String&);

    private:
        juce::File folder;
    };
} // namespace choirsix
