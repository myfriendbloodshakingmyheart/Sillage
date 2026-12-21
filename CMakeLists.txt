cmake_minimum_required(VERSION 3.22)

project(Sillage VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
endif()

option(SILLAGE_BUILD_TESTS "Build the DSP tests" OFF)
option(SILLAGE_BUILD_PLUGIN "Build the plugin" ON)

# JUCE: use a local copy if JUCE_DIR is given, otherwise download it.
set(JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout (optional)")
if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.7
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Shared DSP core (plain C++), also used by the Max external in max/
set(SILLAGE_DSP_SOURCES
    Source/core/Analyzer.cpp
    Source/core/Renderer.cpp
    Source/core/Voice.cpp
    Source/core/Engine.cpp)

set(SILLAGE_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND SILLAGE_FORMATS AU)
endif()

if(SILLAGE_BUILD_PLUGIN)
juce_add_plugin(Sillage
    PRODUCT_NAME "Sillage"
    COMPANY_NAME "Sillage"
    BUNDLE_ID "org.sillage.sillage"
    PLUGIN_MANUFACTURER_CODE Slge
    PLUGIN_CODE Slg1
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Sampler
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    FORMATS ${SILLAGE_FORMATS})

target_sources(Sillage PRIVATE
    ${SILLAGE_DSP_SOURCES}
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ui/SillageLookAndFeel.cpp
    Source/ui/WaveformView.cpp
    Source/ui/SpectrumView.cpp)

target_compile_definitions(Sillage PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Sillage
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(Sillage PRIVATE /utf-8)
endif()

endif()

if(SILLAGE_BUILD_TESTS)
    add_executable(SillageTests Tests/TestMain.cpp ${SILLAGE_DSP_SOURCES})
    find_package(Threads REQUIRED)
    target_link_libraries(SillageTests PRIVATE Threads::Threads)
    set_target_properties(SillageTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/SillageTests_artefacts/$<CONFIG>")
    if(MSVC)
        target_compile_options(SillageTests PRIVATE /utf-8)
    endif()
endif()

# End-to-end check of the plugin (development tool, Linux/macOS)
if(SILLAGE_BUILD_TESTS AND SILLAGE_BUILD_PLUGIN)
    juce_add_console_app(SillagePluginCheck PRODUCT_NAME "SillagePluginCheck")
    target_sources(SillagePluginCheck PRIVATE
        Tests/PluginCheck.cpp
        ${SILLAGE_DSP_SOURCES}
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/ui/SillageLookAndFeel.cpp
        Source/ui/WaveformView.cpp
        Source/ui/SpectrumView.cpp)
    target_compile_definitions(SillagePluginCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(SillagePluginCheck
        PRIVATE juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
