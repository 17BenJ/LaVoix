cmake_minimum_required(VERSION 3.22)

# Must be set before project(): the oldest macOS the plugin will load on.
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")

project(LaVoix VERSION 0.5.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link the C++ runtime statically on Windows so users need no extra installer.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(LAVOIX_BUILD_TESTS "Build the test suite and developer tools" ON)

include(FetchContent)

FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(LAVOIX_FORMATS VST3)
if(APPLE)
    list(APPEND LAVOIX_FORMATS AU)
endif()

juce_add_plugin(LaVoix
    COMPANY_NAME "LaVoix"
    BUNDLE_ID "com.lavoix.LaVoix"
    PLUGIN_MANUFACTURER_CODE Lvox
    PLUGIN_CODE Lvx1
    PRODUCT_NAME "LaVoix"
    FORMATS ${LAVOIX_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx "Pitch Shift"
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(LaVoix PRIVATE
    src/BuildInfo.cpp
    src/PluginEditor.cpp
    src/PluginProcessor.cpp
    src/dsp/AntiPop.cpp
    src/dsp/Decimator.cpp
    src/dsp/DeEsser.cpp
    src/dsp/MouthCleaner.cpp
    src/dsp/BreathControl.cpp
    src/dsp/BreathJudge.cpp
    src/dsp/PitchCorrector.cpp
    src/dsp/PitchDetector.cpp
    src/dsp/PitchShifter.cpp
    src/dsp/SignalPath.cpp
    src/dsp/VoiceAnalyzer.cpp
    src/dsp/VoiceStack.cpp
    src/music/KeyDetector.cpp
    src/music/Scales.cpp
    src/params/ParameterLayout.cpp
    src/presets/Presets.cpp
    src/scan/Capture.cpp
    src/scan/Engine.cpp
    src/scan/Fingerprint.cpp
    src/scan/Recognizer.cpp
    src/scan/Replay.cpp
    src/scan/Scan.cpp
    src/ui/AutotunePanel.cpp
    src/ui/CleaningPanel.cpp
    src/ui/Controls.cpp
    src/ui/EffectsRack.cpp
    src/ui/HeaderBar.cpp
    src/ui/MeterBar.cpp
    src/ui/ModeSwitch.cpp
    src/ui/ModuleCatalog.cpp
    src/ui/PitchTrace.cpp
    src/ui/PresetMenu.cpp
    src/ui/ScaleKeyboard.cpp
    src/ui/TakeStrip.cpp
    src/ui/Theme.cpp)

target_include_directories(LaVoix PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

# A short code naming the commit a build was made from, shown in the window so
# that one build can be told from the next. Read when CMake configures.
set(LAVOIX_BUILD_ID "local")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE LAVOIX_GIT_ID
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE LAVOIX_GIT_RESULT)
    if(LAVOIX_GIT_RESULT EQUAL 0 AND LAVOIX_GIT_ID)
        set(LAVOIX_BUILD_ID "${LAVOIX_GIT_ID}")
    endif()
endif()
message(STATUS "LaVoix build id: ${LAVOIX_BUILD_ID}")
# Only this file sees the code, so a new commit recompiles one file, not all.
set_source_files_properties(src/BuildInfo.cpp PROPERTIES
    COMPILE_DEFINITIONS "LAVOIX_BUILD_ID=\"${LAVOIX_BUILD_ID}\";LAVOIX_VERSION=\"${PROJECT_VERSION}\"")

target_compile_definitions(LaVoix PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    # Lets the tests run JUCE's message loop for a while, so timers and
    # queued updates fire exactly as they do inside a host.
    JUCE_MODAL_LOOPS_PERMITTED=1)

target_link_libraries(LaVoix
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Source files contain accented text; make every compiler read them as UTF-8.
if(MSVC)
    target_compile_options(LaVoix PUBLIC /utf-8)
endif()

# GCC otherwise runs its link-time optimisation on a single core.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(LaVoix PUBLIC -flto=auto)
endif()

if(LAVOIX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)

    # Renders the plugin window to a PNG from the command line.
    add_executable(lavoix_snapshot tools/Snapshot.cpp)
    target_link_libraries(lavoix_snapshot PRIVATE LaVoix)
    target_include_directories(lavoix_snapshot PRIVATE
        $<TARGET_PROPERTY:LaVoix,INCLUDE_DIRECTORIES>
        "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_compile_definitions(lavoix_snapshot PRIVATE
        $<TARGET_PROPERTY:LaVoix,COMPILE_DEFINITIONS>)

    # Runs a WAV file (or a synthetic phrase) through the plugin and measures
    # the result, from the command line. It borrows the test voice.
    add_executable(lavoix_render tools/Render.cpp)
    target_link_libraries(lavoix_render PRIVATE LaVoix)
    target_include_directories(lavoix_render PRIVATE
        $<TARGET_PROPERTY:LaVoix,INCLUDE_DIRECTORIES>
        "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_compile_definitions(lavoix_render PRIVATE
        $<TARGET_PROPERTY:LaVoix,COMPILE_DEFINITIONS>)
endif()
