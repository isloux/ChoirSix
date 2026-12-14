cmake_minimum_required(VERSION 3.22)

project(ChoirSix VERSION 1.0.0 LANGUAGES C CXX)

# Pre-release label for installer and archive names ("" for a final release).
set(CHOIRSIX_RELEASE_LABEL "rc1" CACHE STRING "Pre-release label, e.g. rc1; empty for a final release")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CHOIRSIX_BUILD_TESTS "Build DSP unit tests" ON)
# Raises the minimum CPU to Haswell (2013) / Excavator: the plugin will not load on older x86 CPUs.
option(CHOIRSIX_ENABLE_AVX2 "Compile the DSP core (and plugin) with AVX2 + FMA" ON)

# ---------------------------------------------------------------------------
# Dependencies (pinned versions)
# ---------------------------------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.6
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# DSP core: pure C++23, no JUCE dependency, unit-testable
# ---------------------------------------------------------------------------
add_library(choirsix_dsp INTERFACE)
add_library(choirsix::dsp ALIAS choirsix_dsp)
target_include_directories(choirsix_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(choirsix_dsp INTERFACE cxx_std_23)

# Optional AVX2. Attached to the INTERFACE target so the plugin, the DSP tests and the
# plugin tests are all built with the same flags (the DSP headers are compiled into each).
if(CHOIRSIX_ENABLE_AVX2)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64|x86|X86|x64)$" OR CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
        if(APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
            message(WARNING "CHOIRSIX_ENABLE_AVX2 ignored: universal macOS builds include arm64")
        elseif(MSVC)
            target_compile_options(choirsix_dsp INTERFACE /arch:AVX2)   # also enables FMA
        else()
            target_compile_options(choirsix_dsp INTERFACE -mavx2 -mfma)
        endif()
    else()
        message(WARNING "CHOIRSIX_ENABLE_AVX2 ignored: target processor '${CMAKE_SYSTEM_PROCESSOR}' is not x86-64")
    endif()
endif()

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
juce_add_plugin(ChoirSix
    COMPANY_NAME                "Subterra Software"
    BUNDLE_ID                   "tech.subterra.choirsix"
    PLUGIN_MANUFACTURER_CODE    Sbtr    # 4 chars, at least one upper-case
    PLUGIN_CODE                 Chsx    # 4 chars, exactly one upper-case
    FORMATS                     VST3 Standalone
    PRODUCT_NAME                "ChoirSix"
    VERSION                     ${PROJECT_VERSION}
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE    # MIDI key tracking (phase 7)
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    VST3_CATEGORIES             Fx Pitch Shift
    COPY_PLUGIN_AFTER_BUILD     FALSE   # copying to Program Files needs admin rights
    NEEDS_WEB_BROWSER           FALSE
    NEEDS_CURL                  FALSE)

# Shared with the plugin test target (tests/CMakeLists.txt).
set(CHOIRSIX_PLUGIN_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/Parameters.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/Presets.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/PresetBar.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/MidiLearnMenu.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/PluginProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/PluginEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/Theme.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/LevelMeter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/HarmonyGrid.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ui/VoiceStrip.cpp)

target_sources(ChoirSix
    PRIVATE
        ${CHOIRSIX_PLUGIN_SOURCES})

target_compile_definitions(ChoirSix
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(ChoirSix
    PRIVATE
        choirsix::dsp
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(CHOIRSIX_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.16.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(Catch2)

    enable_testing()
    add_subdirectory(tests)
endif()
