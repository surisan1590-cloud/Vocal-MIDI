cmake_minimum_required(VERSION 3.22)
project(VocaMIDI VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(VOCA_COPY_AFTER_BUILD "Copy the VST3 into the system VST3 folder after building" OFF)
option(VOCA_BUILD_TESTS "Build the stand-alone DSP tests (no JUCE needed)" OFF)

# ---- DSP unit tests (optional, JUCE-free) ----
if(VOCA_BUILD_TESTS)
  add_executable(voca_core_test tests/core_test.cpp)
  target_include_directories(voca_core_test PRIVATE Source/Core)
endif()

# ---- JUCE (downloaded automatically at configure time) ----
include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.4
  GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(VocaMIDI
  COMPANY_NAME "VocaMIDI"
  PLUGIN_MANUFACTURER_CODE Vcmd
  PLUGIN_CODE Vcmi
  PRODUCT_NAME "VocaMIDI"
  FORMATS VST3 Standalone
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT TRUE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  VST3_CATEGORIES Fx Tools
  COPY_PLUGIN_AFTER_BUILD ${VOCA_COPY_AFTER_BUILD})

target_sources(VocaMIDI PRIVATE
  Source/PluginProcessor.cpp
  Source/PluginEditor.cpp)

target_include_directories(VocaMIDI PRIVATE Source)

target_compile_definitions(VocaMIDI PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(VocaMIDI
  PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags)
