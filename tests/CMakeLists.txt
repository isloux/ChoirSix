include(${catch2_SOURCE_DIR}/extras/Catch.cmake)

# ---------------------------------------------------------------------------
# DSP tests: pure C++23, no JUCE
# ---------------------------------------------------------------------------
add_executable(choirsix_tests
    ConfigTests.cpp
    DiatonicMapperTests.cpp
    PitchDetectorTests.cpp
    PitchShifterTests.cpp
    EngineTests.cpp
    VoiceMixTests.cpp
    FeedbackTests.cpp
    AntiAliasTests.cpp
    Benchmark.cpp)

target_link_libraries(choirsix_tests
    PRIVATE
        choirsix::dsp
        Catch2::Catch2WithMain)

catch_discover_tests(choirsix_tests)

# ---------------------------------------------------------------------------
# Plugin tests: the real JUCE processor (parameters, state, processing),
# built as a console app from the same sources as the plugin.
# ---------------------------------------------------------------------------
juce_add_console_app(choirsix_plugin_tests
    PRODUCT_NAME "ChoirSix Plugin Tests")

target_sources(choirsix_plugin_tests
    PRIVATE
        PluginTests.cpp
        UiTests.cpp
        MidiPresetTests.cpp
        SyncTests.cpp
        ${CHOIRSIX_PLUGIN_SOURCES})

# The VST3 hosting test loads the built plugin like a host would.
add_dependencies(choirsix_plugin_tests ChoirSix_VST3)
target_compile_definitions(choirsix_plugin_tests PRIVATE
    JUCE_PLUGINHOST_VST3=1
    CHOIRSIX_VST3_PATH="${PROJECT_BINARY_DIR}/ChoirSix_artefacts/$<CONFIG>/VST3/ChoirSix.vst3")

# UI snapshots (PNG) for visual review are written here.
target_compile_definitions(choirsix_plugin_tests PRIVATE CHOIRSIX_SNAPSHOT_DIR="${PROJECT_BINARY_DIR}/ui-snapshots")

target_include_directories(choirsix_plugin_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/plugin)

target_compile_definitions(choirsix_plugin_tests
    PRIVATE
        JucePlugin_Name="ChoirSix"
        JUCE_MODAL_LOOPS_PERMITTED=1 # tests pump the message loop (runDispatchLoopUntil); never in the plugin
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)

target_link_libraries(choirsix_plugin_tests
    PRIVATE
        choirsix::dsp
        juce::juce_audio_utils
        juce::juce_dsp
        Catch2::Catch2WithMain
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

catch_discover_tests(choirsix_plugin_tests)
