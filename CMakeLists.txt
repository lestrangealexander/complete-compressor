cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
endif()

project(CompleteCompressor VERSION 1.3.1 LANGUAGES C CXX)
add_compile_definitions(CC_VERSION_STRING="${PROJECT_VERSION}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows: link the C++ runtime statically so the plugin needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(CC_BUILD_TOOLS "Build the developer tools (snapshot, engine renderer)" OFF)

# ---------------------------------------------------------------- the engine (plain C++, no JUCE)
add_library(cc_engine STATIC
    Source/engine/Engine.cpp
    Source/engine/Slot.cpp
    Source/models/La2a.cpp
    Source/models/TubeAmp.cpp
    Source/models/M1176.cpp
    Source/models/La3a.cpp
    Source/models/Tg.cpp
    Source/models/M670.cpp
    Source/models/N33609.cpp
    Source/models/Clean.cpp)
target_include_directories(cc_engine PUBLIC Source)
set_target_properties(cc_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(cc_engine PRIVATE /O2 /fp:precise)
    target_compile_definitions(cc_engine PUBLIC _USE_MATH_DEFINES)
else()
    target_compile_options(cc_engine PRIVATE -O3)
endif()

# offline renderer: tests, validation and benchmarks without a DAW
add_executable(cc_render Tests/cc_render.cpp)
target_link_libraries(cc_render PRIVATE cc_engine)

# ---------------------------------------------------------------- the plugin
if(DEFINED CC_JUCE_PATH)
    add_subdirectory(${CC_JUCE_PATH} JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

if(APPLE)
    set(CC_FORMATS AU VST3)
else()
    set(CC_FORMATS VST3)
endif()

juce_add_binary_data(CCAssets SOURCES
    Resources/DMSans-Medium.ttf
    Resources/DMSans-SemiBold.ttf
    Resources/DMSans-Bold.ttf
    Resources/Yellowtail-Regular.ttf
    Resources/Pegasus.svg)

juce_add_plugin(CompleteCompressor
    COMPANY_NAME "Sound Aquarium"
    COMPANY_WEBSITE ""
    BUNDLE_ID com.soundaquarium.completecompressor
    PLUGIN_MANUFACTURER_CODE SqAu
    PLUGIN_CODE CcMp
    FORMATS ${CC_FORMATS}
    PRODUCT_NAME "Complete Compressor"
    DESCRIPTION "Five circuit-modelled compressors in two chainable slots"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Dynamics
    COPY_PLUGIN_AFTER_BUILD FALSE)

set(CC_PLUGIN_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ui/Theme.cpp
    Source/ui/Widgets.cpp
    Source/ui/Face.cpp)

target_sources(CompleteCompressor PRIVATE ${CC_PLUGIN_SOURCES})
target_include_directories(CompleteCompressor PRIVATE Source)

if(MSVC)
    target_compile_options(CompleteCompressor PRIVATE /utf-8 /bigobj)
endif()

target_compile_definitions(CompleteCompressor PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(CompleteCompressor
    PRIVATE
        CCAssets
        cc_engine
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(CC_BUILD_TOOLS)
    # renders the editor to PNG and drives its controls (run under xvfb-run on a headless box)
    juce_add_console_app(CCSnapshot PRODUCT_NAME "CCSnapshot")
    target_sources(CCSnapshot PRIVATE Tests/Snapshot.cpp ${CC_PLUGIN_SOURCES})
    target_include_directories(CCSnapshot PRIVATE Source)
    target_compile_definitions(CCSnapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(CCSnapshot PRIVATE CCAssets cc_engine juce::juce_audio_utils juce::juce_recommended_config_flags)
    if(MSVC)
        target_compile_options(CCSnapshot PRIVATE /utf-8 /bigobj)
    endif()
endif()
