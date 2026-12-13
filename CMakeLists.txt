cmake_minimum_required(VERSION 3.24)

project(RE100R VERSION 0.4.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)   # the VST3 plugin is a shared library

# Static MSVC runtime -> the .exe runs on a clean Windows 11 without the VC++ redistributable
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(RE100R_BUILD_CLI "Build the command line test renderer" ON)
option(RE100R_BUILD_APP "Build the GUI application" ON)
option(RE100R_BUILD_PLUGIN "Build the VST3 plugin" ON)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# ---------------------------------------------------------------- dependencies
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.18-security
    GIT_SHALLOW    ON)

# Signalsmith Stretch (MIT) + its FFT library
FetchContent_Declare(signalsmith-linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG        0.6.6
    GIT_SHALLOW    ON)
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG        88061fd4eda56a2353c5d65c74aa3f4ccf76f9da)

# Rubber Band Library v4 (GPL v2+) - built from its single-file compilation unit
FetchContent_Declare(rubberband
    GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
    GIT_TAG        v4.0.0
    GIT_SHALLOW    ON
    SOURCE_SUBDIR  do-not-add-subdirectory)

FetchContent_MakeAvailable(JUCE signalsmith-linear signalsmith-stretch rubberband)

# treat third-party headers as system headers (no warnings from them)
set_target_properties(signalsmith-stretch signalsmith-linear PROPERTIES SYSTEM TRUE)

add_library(rubberband_single STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
target_include_directories(rubberband_single SYSTEM PUBLIC ${rubberband_SOURCE_DIR})
if(MSVC)
    target_compile_definitions(rubberband_single PRIVATE _USE_MATH_DEFINES NOMINMAX)
    target_compile_options(rubberband_single PRIVATE /O2 /fp:fast /W0)
else()
    target_compile_options(rubberband_single PRIVATE -O3 -w)
endif()

# ---------------------------------------------------------------- DSP core (shared by app + CLI)
set(RE100R_DSP_SOURCES
    Source/dsp/WarpMap.cpp
    Source/dsp/StretchEngines.cpp
    Source/dsp/OfflineRenderer.cpp
    Source/dsp/Analysis.cpp
    Source/dsp/KeyDetection.cpp
    Source/dsp/AudioFileIO.cpp
    Source/dsp/Batch.cpp)

function(re100r_common_setup target)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_link_libraries(${target} PRIVATE rubberband_single signalsmith-stretch)
    target_compile_definitions(${target} PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1 JUCE_USE_FLAC=1 JUCE_USE_OGGVORBIS=1 JUCE_USE_WINDOWS_MEDIA_FORMAT=1
        JUCE_STRICT_REFCOUNTEDPOINTER=1)
    if(MSVC)
        target_compile_options(${target} PRIVATE /O2 /fp:fast /bigobj)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endfunction()

# ---------------------------------------------------------------- GUI (shared by the application and the VST3 plugin)
set(RE100R_UI_SOURCES
    Source/MainComponent.cpp
    Source/Project.cpp
    Source/audio/AudioEngine.cpp
    Source/ui/Theme.cpp
    Source/ui/WarpView.cpp
    Source/ui/SpectrumView.cpp
    Source/ui/LevelMeter.cpp
    Source/ui/Controls.cpp
    Source/ui/BatchWindow.cpp)

if(RE100R_BUILD_APP OR RE100R_BUILD_PLUGIN)
    juce_add_binary_data(RE100R_BinaryData SOURCES
        Resources/fonts/Inter-Medium.otf
        Resources/fonts/Inter-Bold.otf)
endif()

# ---------------------------------------------------------------- GUI application
if(RE100R_BUILD_APP)
juce_add_gui_app(RE100R
    PRODUCT_NAME "RE-100R"
    COMPANY_NAME "VoyagerSquare"
    BUNDLE_ID    com.voyagersquare.re100r
    VERSION      ${PROJECT_VERSION}
    ICON_BIG     ${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon.png)

target_sources(RE100R PRIVATE ${RE100R_DSP_SOURCES} ${RE100R_UI_SOURCES} Source/Main.cpp)

re100r_common_setup(RE100R)
target_link_libraries(RE100R PRIVATE
    RE100R_BinaryData
    juce::juce_gui_extra juce::juce_dsp juce::juce_audio_formats juce::juce_audio_utils juce::juce_audio_devices
    juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

target_compile_definitions(RE100R PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:RE100R,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:RE100R,JUCE_VERSION>"
    JUCE_DISPLAY_SPLASH_SCREEN=0)
endif()

# ---------------------------------------------------------------- VST3 plugin
if(RE100R_BUILD_PLUGIN)
juce_add_plugin(RE100R_Plugin
    PRODUCT_NAME            "RE-100R"
    COMPANY_NAME            "VoyagerSquare"
    BUNDLE_ID               com.voyagersquare.re100r.plugin
    VERSION                 ${PROJECT_VERSION}
    PLUGIN_MANUFACTURER_CODE Vysq
    PLUGIN_CODE             R1r0
    FORMATS                 VST3
    IS_SYNTH                TRUE
    NEEDS_MIDI_INPUT        TRUE
    NEEDS_MIDI_OUTPUT       FALSE
    IS_MIDI_EFFECT          FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES         Instrument Sampler
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(RE100R_Plugin PRIVATE ${RE100R_DSP_SOURCES} ${RE100R_UI_SOURCES} Source/plugin/PluginProcessor.cpp)

re100r_common_setup(RE100R_Plugin)
target_link_libraries(RE100R_Plugin PRIVATE
    RE100R_BinaryData
    juce::juce_audio_utils juce::juce_gui_extra juce::juce_dsp juce::juce_audio_formats juce::juce_audio_devices
    juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

target_compile_definitions(RE100R_Plugin PUBLIC
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

# a minimal VST3 host that tests the plugin like a DAW (sync, loops, state, automation, editor)
juce_add_console_app(re100r_plugintest PRODUCT_NAME "re100r-plugintest")
target_sources(re100r_plugintest PRIVATE tools/plugintest.cpp Source/Project.cpp)
target_include_directories(re100r_plugintest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_compile_definitions(re100r_plugintest PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(re100r_plugintest PRIVATE
    juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_extra juce::juce_recommended_config_flags)
add_dependencies(re100r_plugintest RE100R_Plugin_VST3)
endif()

# ---------------------------------------------------------------- CLI test renderer
if(RE100R_BUILD_CLI)
    juce_add_console_app(re100r_cli PRODUCT_NAME "re100r-cli")
    target_sources(re100r_cli PRIVATE tools/cli.cpp Source/audio/AudioEngine.cpp Source/Project.cpp ${RE100R_DSP_SOURCES})
    re100r_common_setup(re100r_cli)
    target_link_libraries(re100r_cli PRIVATE juce::juce_audio_formats juce::juce_audio_devices juce::juce_events juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
