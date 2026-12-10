FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.16.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(lavoix_tests
    TestMain.cpp
    AntiPopTests.cpp
    MouthCleanerTests.cpp
    BreathControlTests.cpp
    CaptureTests.cpp
    CleaningTests.cpp
    DeEsserTests.cpp
    EditorTests.cpp
    ExtraVoicesTests.cpp
    FindingsTests.cpp
    FingerprintTests.cpp
    FormantTests.cpp
    KeyDetectorTests.cpp
    LevelMeterTests.cpp
    ParameterTests.cpp
    PitchCorrectorTests.cpp
    PitchDetectorTests.cpp
    PitchShifterTests.cpp
    PresetTests.cpp
    ProcessorTests.cpp
    RecognizerTests.cpp
    ReplayInPluginTests.cpp
    ReplayTests.cpp
    ScalesTests.cpp
    ScanModeTests.cpp
    TakeStripTests.cpp
    ScanTests.cpp
    SupportTests.cpp
    TimelineTests.cpp
    VoiceAnalyzerTests.cpp
    VoiceEffectsTests.cpp
    VoiceStackTests.cpp
    VoiceTests.cpp
    support/AllocationGuard.cpp)

# The tests reuse the plugin's own compiled code and JUCE build settings,
# so nothing is compiled twice and the tests see exactly what ships.
target_link_libraries(lavoix_tests PRIVATE LaVoix Catch2::Catch2)
target_include_directories(lavoix_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    $<TARGET_PROPERTY:LaVoix,INCLUDE_DIRECTORIES>)
target_compile_definitions(lavoix_tests PRIVATE
    $<TARGET_PROPERTY:LaVoix,COMPILE_DEFINITIONS>)

# Lets `ctest` find the suite, whatever folder the compiler puts it in.
add_test(NAME lavoix_tests COMMAND lavoix_tests)
