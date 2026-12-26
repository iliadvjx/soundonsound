cmake_minimum_required(VERSION 3.22)

project(AuroraSustain VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically link the MSVC runtime so the VST3 runs on any Windows machine
# without requiring the exact newest VC++ Redistributable (avoids MSVCP140 crashes in FL Studio).
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /bigobj)
endif()

option(AURORA_BUILD_TESTS "Build Catch2 unit tests" ON)
option(AURORA_BUILD_STANDALONE "Build Standalone application" OFF)
option(AURORA_BUILD_AU "Build AU plugin (macOS only)" OFF)

include(FetchContent)

# Pin JUCE 9.0.7 as specified in the project requirements
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.7
    GIT_SHALLOW TRUE
    GIT_PROGRESS TRUE
)
FetchContent_MakeAvailable(JUCE)

set(AURORA_PLUGIN_FORMATS VST3)
if(AURORA_BUILD_STANDALONE)
    list(APPEND AURORA_PLUGIN_FORMATS Standalone)
endif()
if(APPLE AND AURORA_BUILD_AU)
    list(APPEND AURORA_PLUGIN_FORMATS AU)
endif()

juce_add_plugin(AuroraSustain
    COMPANY_NAME                "Aurora Audio"
    PLUGIN_MANUFACTURER_CODE    AuAd
    PLUGIN_CODE                 AuSu
    FORMATS                     ${AURORA_PLUGIN_FORMATS}
    PRODUCT_NAME                "Aurora Sustain"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CAN_REPLACE_VST2       FALSE
    VST3_CATEGORIES             Fx Delay Reverb
    AU_MAIN_TYPE                kAudioUnitType_MusicEffect
    BUNDLE_ID                   com.auroraaudio.aurorasustain
)

set(AURORA_DSP_CONTROL_SOURCES
    Source/dsp/LoopEngine.cpp
    Source/dsp/SpectralHold.cpp
)

set(AURORA_PLUGIN_SOURCES
    Source/Parameters.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ui/LookAndFeel.cpp
    ${AURORA_DSP_CONTROL_SOURCES}
)

target_sources(AuroraSustain
    PRIVATE
        ${AURORA_PLUGIN_SOURCES}
)

target_include_directories(AuroraSustain
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(AuroraSustain
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_MODAL_LOOPS_PERMITTED=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_DONT_DECLARE_PROJECTINFO=1
)

target_link_libraries(AuroraSustain
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Avoid treating third-party / minor JUCE warnings as fatal on CI while keeping strict warnings
if(MSVC)
    target_compile_options(AuroraSustain PRIVATE /W3 /wd4244 /wd4267 /wd4458)
else()
    target_compile_options(AuroraSustain PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Unit tests
if(AURORA_BUILD_TESTS)
    enable_testing()

    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.8.1
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
    )
    FetchContent_MakeAvailable(Catch2)

    add_executable(AuroraSustainTests
        Tests/AuroraTests.cpp
        ${AURORA_DSP_CONTROL_SOURCES}
    )

    target_include_directories(AuroraSustainTests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/Source
    )

    target_compile_definitions(AuroraSustainTests
        PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_GLOBAL_IGNORE_SETTINGS_INCLUDED=1
            JUCE_MODAL_LOOPS_PERMITTED=0
            JUCE_STRICT_REFCOUNTEDPOINTER=1
            JUCE_STANDALONE_APPLICATION=1
    )

    target_link_libraries(AuroraSustainTests
        PRIVATE
            Catch2::Catch2WithMain
            juce::juce_core
            juce::juce_audio_basics
            juce::juce_dsp
            juce::juce_data_structures
            juce::juce_events
    )

    if(MSVC)
        target_compile_options(AuroraSustainTests PRIVATE /W3 /wd4244 /wd4267 /wd4458)
    endif()

    include(CTest)
    add_test(NAME AuroraSustainTests COMMAND AuroraSustainTests)
endif()
