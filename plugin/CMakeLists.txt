cmake_minimum_required(VERSION 3.22)
project(SpectralMorphPlugin VERSION 1.0.0 LANGUAGES C CXX OBJC OBJCXX)

if(NOT APPLE)
  message(FATAL_ERROR "This plugin targets Logic Pro on macOS only (spec.md section 1).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Apple Silicon first (spec.md section 1)")
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "")

# --- JUCE 8 (free Starter tier; personal use; spec.md section 5) ---------------------------------------
include(FetchContent)
FetchContent_Declare(
  JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.17-security
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# --- the engine library (Phase 4) ---------------------------------------------------------------------
set(CROSSVP_ENGINE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../engine ${CMAKE_CURRENT_BINARY_DIR}/engine)

# --- the plugin -----------------------------------------------------------------------------------------
# No IRCAM or SuperVP names anywhere here (spec.md section 2, clean-room rule 4).
juce_add_plugin(SpectralMorph
  VERSION ${PROJECT_VERSION}          # 1.0.0 - also what the AU reports and the UI shows
  COMPANY_NAME "Paul Jebanasam"
  BUNDLE_ID "com.pauljebanasam.spectralmorph"
  PLUGIN_MANUFACTURER_CODE Pjeb
  PLUGIN_CODE Spmo
  FORMATS AU Standalone
  PRODUCT_NAME "Spectral Morph"
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  AU_MAIN_TYPE "kAudioUnitType_Effect"
  COPY_PLUGIN_AFTER_BUILD TRUE)   # installs to ~/Library/Audio/Plug-Ins/Components/ (spec.md section 5, "Install")

target_sources(SpectralMorph PRIVATE
  source/PluginProcessor.cpp
  source/PluginEditor.cpp)

target_compile_definitions(SpectralMorph PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)

target_include_directories(SpectralMorph PRIVATE source)

target_link_libraries(SpectralMorph PUBLIC
  crossvp
  juce::juce_audio_utils
  juce::juce_audio_processors
  juce::juce_gui_basics
  juce::juce_dsp
  juce::juce_recommended_config_flags
  juce::juce_recommended_lto_flags
  juce::juce_recommended_warning_flags)

# Exercises SpectralMorphAudioProcessor's processBlock() directly, without CoreAudio/AudioComponent (spec 5's
# bus wiring, the sidechain-duplicate quirk, latency reporting, state save/restore). Links the already-built
# shared-code library so it tests the exact object code the AU/Standalone formats ship.
add_executable(processor_test tests/processor_test.cpp)
target_link_libraries(processor_test PRIVATE SpectralMorph)
target_include_directories(processor_test PRIVATE source)
# Only this console test needs a local dispatch loop (to flush the background thread's asynchronous latency
# update, PluginProcessor.cpp run(), juce::AsyncUpdater); the shipped plugin targets do not get this definition.
target_compile_definitions(processor_test PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1)

# T2 of docs/features/dry-wet-envelope.md (dry/wet alignment over every window/overlap/transients setting).
# Its own executable because it takes about two minutes (feature spec section 10).
add_executable(mix_alignment_test tests/mix_alignment_test.cpp)
target_link_libraries(mix_alignment_test PRIVATE SpectralMorph)
target_include_directories(mix_alignment_test PRIVATE source)

# T3 of docs/features/dry-wet-envelope.md: unit tests for source/EnvelopeFollower.h. Plain C++, no JUCE.
add_executable(envelope_test tests/envelope_test.cpp)
target_compile_features(envelope_test PRIVATE cxx_std_17)

enable_testing()
add_test(NAME processor_test COMMAND processor_test)
add_test(NAME mix_alignment_test COMMAND mix_alignment_test)
add_test(NAME envelope_test COMMAND envelope_test)

# Phase 7 ABX helper (spec 6, criterion 7): renders a WAV through the same AudioProcessor code the AU ships,
# with no Logic/CoreAudio session needed. See plugin/tools/README.md.
add_executable(offline_render tools/offline_render.cpp)
target_link_libraries(offline_render PRIVATE SpectralMorph)
target_include_directories(offline_render PRIVATE source)
# Needs a local dispatch loop to flush the background reinit thread's latency update before rendering
# (same reason as processor_test's JUCE_MODAL_LOOPS_PERMITTED, see CMakeLists.txt above).
target_compile_definitions(offline_render PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1)
