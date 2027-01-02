# ReviChoir EN - English formant-grain choir instrument (SPEC.md)
cmake_minimum_required(VERSION 3.22)
# Deployment target MUST be set before project() (standing rule).
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
project(ReviChoirEN VERSION 1.10.0)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(ReviChoirEN
    COMPANY_NAME "keiso"
    COMPANY_COPYRIGHT "Copyright (c) 2026 keiso"
    BUNDLE_ID "com.keiso.revichoiren"
    PLUGIN_MANUFACTURER_CODE Keis
    PLUGIN_CODE RVCE
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "ReviChoir EN"
    DESCRIPTION "English formant-grain choir synthesizer with three classic singing-voice engines"
    IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT FALSE IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)
juce_generate_juce_header(ReviChoirEN)
target_sources(ReviChoirEN PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/ParameterSnapshot.h Source/PluginDSP.h Source/Lyrics.h Source/CmudictData.h)
target_compile_definitions(ReviChoirEN PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ReviChoirEN PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp juce::juce_gui_basics PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Headless DSP test harness (Linux local check). Build with
# -DREVICHOIREN_BUILD_TESTS=ON and run the produced console app.
option(REVICHOIREN_BUILD_TESTS "Build the DSP test harness" OFF)
if(REVICHOIREN_BUILD_TESTS)
    juce_add_console_app(ReviChoirENTest PRODUCT_NAME "ReviChoirENTest" VERSION 1.10.0)
    juce_generate_juce_header(ReviChoirENTest)
    target_sources(ReviChoirENTest PRIVATE Test/TestMain.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/ParameterSnapshot.h Source/PluginDSP.h Source/Lyrics.h Source/CmudictData.h)
    target_compile_definitions(ReviChoirENTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="ReviChoir EN" JucePlugin_Desc="English formant-grain choir synthesizer with three classic singing-voice engines" JucePlugin_Manufacturer="keiso" JucePlugin_ManufacturerCode=0x4b656973 JucePlugin_PluginCode=0x52564345 JucePlugin_VersionString="1.10.0")
    target_link_libraries(ReviChoirENTest PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp juce::juce_gui_basics PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()

# UI capture tool (Linux local check): renders the editor without a
# window frame to ui-capture.png in the project folder. Build with
# -DREVICHOIREN_BUILD_CAPTURE=ON, run the console app from the
# project folder, then LOOK at the PNG for overflow / overlap /
# clipped labels (standing rule, 2026-12-07).
option(REVICHOIREN_BUILD_CAPTURE "Build the UI capture tool" OFF)
if(REVICHOIREN_BUILD_CAPTURE)
    juce_add_console_app(ReviChoirENCapture PRODUCT_NAME "ReviChoirENCapture" VERSION 1.10.0)
    juce_generate_juce_header(ReviChoirENCapture)
    target_sources(ReviChoirENCapture PRIVATE Tools/CaptureMain.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/ParameterSnapshot.h Source/PluginDSP.h Source/Lyrics.h Source/CmudictData.h)
    target_compile_definitions(ReviChoirENCapture PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="ReviChoir EN" JucePlugin_Desc="English formant-grain choir synthesizer with three classic singing-voice engines" JucePlugin_Manufacturer="keiso" JucePlugin_ManufacturerCode=0x4b656973 JucePlugin_PluginCode=0x52564345 JucePlugin_VersionString="1.10.0")
    target_link_libraries(ReviChoirENCapture PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp juce::juce_gui_basics PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()
