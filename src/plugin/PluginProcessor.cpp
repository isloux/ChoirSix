#include "PluginProcessor.h"

#include "PluginEditor.h"

#include "dsp/TempoSync.hpp"

namespace choirsix
{
    namespace
    {
        // Lock-free "keep the maximum" for meter peaks.
        void storeMax (std::atomic<float>& target, float value) noexcept
        {
            float previous = target.load (std::memory_order_relaxed);
            while (value > previous && ! target.compare_exchange_weak (previous, value, std::memory_order_relaxed))
            {
            }
        }
    } // namespace

    PluginProcessor::PluginProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          state (*this, nullptr, "ChoirSixState", createParameterLayout())
    {
        outputGainDb = state.getRawParameterValue (ParamID::outputGain);
        mixPercent = state.getRawParameterValue (ParamID::mix);
        keyIndex = state.getRawParameterValue (ParamID::key);
        scaleIndex = state.getRawParameterValue (ParamID::scale);
        feedbackPercent = state.getRawParameterValue (ParamID::feedback);
        loopDelayMs = state.getRawParameterValue (ParamID::loopDelay);
        loopSync = state.getRawParameterValue (ParamID::loopSync);
        loopDivision = state.getRawParameterValue (ParamID::loopDivision);
        loopFeedbackPercent = state.getRawParameterValue (ParamID::loopFeedback);
        midiKeyOn = state.getRawParameterValue (ParamID::midiKey);

        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            auto& p = voiceParams[v];
            const auto get = [this, v] (const char* suffix)
            {
                auto* raw = state.getRawParameterValue (ParamID::voice (v, suffix));
                jassert (raw != nullptr);
                return raw;
            };
            p.interval = get ("Interval");
            p.detune = get ("Detune");
            p.delayMs = get ("Delay");
            p.sync = get ("Sync");
            p.division = get ("Division");
            p.levelDb = get ("Level");
            p.pan = get ("Pan");
            p.mute = get ("Mute");
            p.solo = get ("Solo");
        }

        // Applies learned MIDI controller moves on the message thread.
        startTimerHz (30);
    }

    PluginProcessor::~PluginProcessor()
    {
        stopTimer();
    }

    void PluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
    {
        outputGain.reset (sampleRate, kGainRampSeconds);
        outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputGainDb->load(), kMinOutputGainDb));

        mix.reset (sampleRate, kGainRampSeconds);
        mix.setCurrentAndTargetValue (mixPercent->load() * 0.01f);

        // Allocations: fine here, never in processBlock.
        const auto scratchSize = static_cast<std::size_t> (std::max (samplesPerBlock, 32));
        wetLeft.assign (scratchSize, 0.0f);
        wetRight.assign (scratchSize, 0.0f);

        pushParametersToEngine();
        engine.prepare (sampleRate);
    }

    double PluginProcessor::getTailLengthSeconds() const
    {
        // Longest voice delay + shifter, plus loop repeats until they fall below -60 dB.
        double tail = kMaxVoiceDelaySeconds + 1.5 * kMaxSpliceSeconds;

        const double loopGain = loopFeedbackPercent->load() * 0.01 * kMaxLoopFeedbackGain;
        if (loopGain > 0.0)
            tail += loopDelaySeconds (lastBpm.load (std::memory_order_relaxed)) * std::log (0.001) / std::log (loopGain);

        const double feedbackGain = feedbackPercent->load() * 0.01 * kMaxFeedbackGain;
        if (feedbackGain > 0.0)
            tail += (kMaxVoiceDelaySeconds + kMaxSpliceSeconds) * std::log (0.001) / std::log (feedbackGain);

        return std::min (tail, 120.0);
    }

    void PluginProcessor::releaseResources()
    {
        engine.reset();
    }

    bool PluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
    {
        // Mono in or stereo in (summed to mono); always stereo out.
        const auto in = layouts.getMainInputChannelSet();
        const auto out = layouts.getMainOutputChannelSet();

        return out == juce::AudioChannelSet::stereo()
            && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
    }

    double PluginProcessor::currentBpm() const
    {
        if (auto* host = getPlayHead())
            if (const auto position = host->getPosition())
                if (const auto bpm = position->getBpm())
                    return *bpm;
        return 120.0;
    }

    double PluginProcessor::loopDelaySeconds (double bpm) const
    {
        return loopSync->load() >= 0.5f
                 ? divisionSeconds (static_cast<std::size_t> (loopDivision->load()), bpm, kMaxLoopDelaySeconds)
                 : loopDelayMs->load() / 1000.0;
    }

    void PluginProcessor::handleMidi (const juce::MidiBuffer& midi) noexcept
    {
        const bool keyFromMidi = midiKeyOn->load() >= 0.5f;
        if (! keyFromMidi)
            midiKeyOverride.store (-1, std::memory_order_relaxed);

        for (const auto metadata : midi)
        {
            const auto message = metadata.getMessage();
            if (keyFromMidi && message.isNoteOn())
                midiKeyOverride.store (message.getNoteNumber() % 12, std::memory_order_relaxed);
            else if (message.isController())
                midiLearn.handleController (message.getControllerNumber(), message.getControllerValue());
        }
    }

    void PluginProcessor::pushParametersToEngine()
    {
        const int overrideKey = midiKeyOverride.load (std::memory_order_relaxed);
        const int key = overrideKey >= 0 ? overrideKey : static_cast<int> (keyIndex->load());
        effectiveKey.store (key, std::memory_order_relaxed);
        engine.setKey (key);
        engine.setScale (static_cast<Scale> (static_cast<int> (scaleIndex->load())));

        const double bpm = currentBpm();
        lastBpm.store (bpm, std::memory_order_relaxed);

        engine.setFeedback (feedbackPercent->load() * 0.01f);
        engine.setLoopFeedback (loopFeedbackPercent->load() * 0.01f);
        engine.setLoopDelaySeconds (loopDelaySeconds (bpm));

        for (std::size_t v = 0; v < kNumVoices; ++v)
        {
            const auto& p = voiceParams[v];

            engine.setVoiceInterval (v, static_cast<int> (p.interval->load()));
            engine.setVoiceDetuneCents (v, p.detune->load());

            const bool synced = p.sync->load() >= 0.5f;
            const double delaySeconds = synced ? divisionSeconds (static_cast<std::size_t> (p.division->load()), bpm)
                                               : p.delayMs->load() / 1000.0;
            engine.setVoiceDelaySeconds (v, delaySeconds);

            const float levelDb = p.levelDb->load();
            engine.setVoiceLevel (v, levelDb <= kMinVoiceLevelDb ? 0.0f : juce::Decibels::decibelsToGain (levelDb));
            engine.setVoicePan (v, p.pan->load() / 100.0f);
            engine.setVoiceMute (v, p.mute->load() >= 0.5f);
            engine.setVoiceSolo (v, p.solo->load() >= 0.5f);
        }
    }

    void PluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        handleMidi (midi);

        const auto numIn = getTotalNumInputChannels();
        const auto numOut = getTotalNumOutputChannels();
        const auto numSamples = buffer.getNumSamples();

        if (numOut < 2 || numIn < 1)
        {
            buffer.clear();
            return;
        }

        // Sum the input to mono in channel 0.
        if (numIn >= 2)
        {
            buffer.addFrom (0, 0, buffer, 1, 0, numSamples);
            buffer.applyGain (0, 0, numSamples, 0.5f);
        }

        storeMax (meters.input, buffer.getMagnitude (0, 0, numSamples));

        pushParametersToEngine();
        mix.setTargetValue (mixPercent->load() * 0.01f);
        outputGain.setTargetValue (juce::Decibels::decibelsToGain (outputGainDb->load(), kMinOutputGainDb));

        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        // Hosts may exceed the announced block size: work in chunks of the scratch buffers.
        for (auto start = 0; start < numSamples;)
        {
            const auto n = std::min (numSamples - start, static_cast<int> (wetLeft.size()));
            engine.process (left + start, wetLeft.data(), wetRight.data(), static_cast<std::size_t> (n));

            for (auto i = 0; i < n; ++i)
            {
                const auto j = static_cast<std::size_t> (i);
                const float dry = left[start + i];
                const float m = mix.getNextValue();
                const float g = outputGain.getNextValue();
                left[start + i] = g * (dry + (wetLeft[j] - dry) * m);
                right[start + i] = g * (dry + (wetRight[j] - dry) * m);
            }
            start += n;
        }

        for (auto ch = 2; ch < numOut; ++ch)
            buffer.clear (ch, 0, numSamples);

        storeMax (meters.outLeft, buffer.getMagnitude (0, 0, numSamples));
        storeMax (meters.outRight, buffer.getMagnitude (1, 0, numSamples));
        trackedNote.store (engine.getTrackedNote(), std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* PluginProcessor::createEditor()
    {
        return new PluginEditor (*this);
    }

    // ---- State: parameters + MIDI learn map (by parameter ID) + preset name ----

    void PluginProcessor::getStateInformation (juce::MemoryBlock& destData)
    {
        auto tree = state.copyState();
        tree.setProperty ("presetName", getPresetName(), nullptr);
        tree.setProperty ("program", currentProgram.load(), nullptr);

        if (auto old = tree.getChildWithName ("MidiMap"); old.isValid())
            tree.removeChild (old, nullptr);

        juce::ValueTree map ("MidiMap");
        const auto& params = getParameters();
        for (const auto& [cc, index] : midiLearn.getMappings())
            if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (params[index]))
                map.appendChild (juce::ValueTree ("Map", { { "cc", cc }, { "param", p->getParameterID() } }), nullptr);
        tree.appendChild (map, nullptr);

        if (const auto xml = tree.createXml())
            copyXmlToBinary (*xml, destData);
    }

    void PluginProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        const auto xml = getXmlFromBinary (data, sizeInBytes);
        if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
            return;

        auto tree = juce::ValueTree::fromXml (*xml);

        midiLearn.forgetAll();
        if (const auto map = tree.getChildWithName ("MidiMap"); map.isValid())
        {
            for (const auto& entry : map)
                if (const int index = parameterIndex (entry["param"].toString()); index >= 0)
                    midiLearn.setMapping (static_cast<int> (entry["cc"]), index);
            tree.removeChild (map, nullptr);
        }

        setPresetName (tree.getProperty ("presetName", getPresetName()).toString());
        currentProgram.store (juce::jlimit (0, getNumPrograms() - 1, static_cast<int> (tree.getProperty ("program", 0))));
        state.replaceState (tree);

        // replaceState() skips a parameter whose snapped value already matches.
        // A host may have left a bool at a raw 0.37 ("off"): restoring "off" then
        // leaves 0.37, which hosts and pluginval see as not restored. Push the
        // saved value explicitly wherever the raw value differs.
        for (auto* param : getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
            if (ranged == nullptr)
                continue;

            const auto saved = tree.getChildWithProperty ("id", ranged->getParameterID());
            const float target = saved.isValid() ? ranged->convertTo0to1 (static_cast<float> (saved.getProperty ("value")))
                                                 : ranged->getDefaultValue();
            if (std::abs (ranged->getValue() - target) > 1.0e-6f)
                ranged->setValueNotifyingHost (target);
        }
    }

    // ---- MIDI learn -----------------------------------------------------------

    int PluginProcessor::parameterIndex (const juce::String& parameterId) const
    {
        const auto& params = getParameters();
        for (int i = 0; i < params.size(); ++i)
            if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (params[i]); p != nullptr && p->getParameterID() == parameterId)
                return i;
        return -1;
    }

    void PluginProcessor::applyPendingMidiControllers()
    {
        const auto& params = getParameters();
        midiLearn.drain ([&params] (int index, float normalised)
        {
            if (juce::isPositiveAndBelow (index, params.size()))
                params[index]->setValueNotifyingHost (normalised);
        });
    }

    // ---- Programs and presets -------------------------------------------------

    int PluginProcessor::getNumPrograms()
    {
        return static_cast<int> (factoryPresets().size());
    }

    const juce::String PluginProcessor::getProgramName (int index)
    {
        const auto& presets = factoryPresets();
        return juce::isPositiveAndBelow (index, static_cast<int> (presets.size())) ? presets[static_cast<std::size_t> (index)].name
                                                                                   : juce::String {};
    }

    void PluginProcessor::setCurrentProgram (int index)
    {
        const auto& presets = factoryPresets();
        if (! juce::isPositiveAndBelow (index, static_cast<int> (presets.size())))
            return;

        currentProgram.store (index);
        setPresetName (presets[static_cast<std::size_t> (index)].name);
        applyPreset (state, presets[static_cast<std::size_t> (index)]);
    }

    std::vector<PluginProcessor::PresetEntry> PluginProcessor::getPresetEntries() const
    {
        std::vector<PresetEntry> entries;
        const auto& presets = factoryPresets();
        for (std::size_t i = 0; i < presets.size(); ++i)
            entries.push_back ({ presets[i].name, static_cast<int> (i), {} });
        for (const auto& file : presetFiles.list())
            entries.push_back ({ file.getFileNameWithoutExtension(), -1, file });
        return entries;
    }

    void PluginProcessor::loadPresetEntry (const PresetEntry& entry)
    {
        if (entry.factoryIndex >= 0)
            setCurrentProgram (entry.factoryIndex);
        else
            loadUserPreset (entry.file);
    }

    bool PluginProcessor::loadUserPreset (const juce::File& file)
    {
        const auto preset = PresetFiles::load (file);
        if (! preset)
            return false;

        applyPreset (state, *preset);
        setPresetName (preset->name);
        return true;
    }

    juce::File PluginProcessor::saveUserPreset (const juce::String& name)
    {
        const auto file = presetFiles.save (capturePreset (state, PresetFiles::sanitiseName (name)));
        if (file != juce::File {})
            setPresetName (file.getFileNameWithoutExtension());
        return file;
    }

    void PluginProcessor::stepPreset (int delta)
    {
        const auto entries = getPresetEntries();
        if (entries.empty())
            return;

        const auto name = getPresetName();
        int current = 0;
        for (std::size_t i = 0; i < entries.size(); ++i)
            if (entries[i].name == name)
                current = static_cast<int> (i);

        const int count = static_cast<int> (entries.size());
        const int next = ((current + delta) % count + count) % count;
        loadPresetEntry (entries[static_cast<std::size_t> (next)]);
    }
} // namespace choirsix

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new choirsix::PluginProcessor();
}
