cmake_minimum_required(VERSION 3.21)

if (POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
if (POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

project(Clone-Signal
    VERSION 1.0.0
    DESCRIPTION "Clone-Signal — Precision Analog BBD Chorus / Stereo Chorus / Ensemble"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (MSVC)
    # Statically link MSVC runtime so the plugin binaries are self-contained in any DAW
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/Zc:__cplusplus /MP)
endif()

# ---------------------------------------------------------------------------
# Dependencies: CLAP, clap-wrapper, VST3 SDK
# ---------------------------------------------------------------------------
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include/clap/clap.h")
    set(CLAP_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap" CACHE PATH "Path to CLAP SDK" FORCE)
endif()

if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk/public.sdk/source/main/pluginfactory.cpp")
    set(VST3_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk" CACHE PATH "Path to VST3 SDK" FORCE)
endif()

if (DEFINED CLAP_SDK_ROOT AND DEFINED VST3_SDK_ROOT)
    set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES OFF CACHE BOOL "" FORCE)
else()
    set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES ON CACHE BOOL "" FORCE)
endif()

set(CLAP_WRAPPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CLAP_WRAPPER_BUILD_AUV2 OFF CACHE BOOL "" FORCE)
set(CLAP_WRAPPER_BUILD_AAX OFF CACHE BOOL "" FORCE)
set(CLAP_WRAPPER_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)

option(CLONE_SIGNAL_VST3_FOLDER "Build VST3 as a standard VST3 3.7 folder bundle on Windows" ON)
option(CLONE_SIGNAL_BUILD_TESTS "Build DSP, CLAP/VST3 host, and GUI verification tests" ON)

add_subdirectory(third_party/clap-wrapper EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# Core standalone DSP library (header-only C++20)
# ---------------------------------------------------------------------------
add_library(CloneSignal-dsp INTERFACE)
target_include_directories(CloneSignal-dsp INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(CloneSignal-dsp INTERFACE cxx_std_20)

# ---------------------------------------------------------------------------
# Static CLAP plugin implementation (wrapped into .clap and .vst3)
# ---------------------------------------------------------------------------
add_library(CloneSignal-impl STATIC
    src/plugin/Parameters.h
    src/plugin/Presets.h
    src/plugin/PluginEntry.h
    src/plugin/PluginInstance.h
    src/plugin/PluginInstance.cpp
    src/gui/PluginGui.h
    src/gui/GuiLayout.h
    src/gui/GuiRenderer.h
    src/gui/GuiRenderer.cpp
    src/gui/PluginGuiWin32.cpp
)

target_include_directories(CloneSignal-impl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(CloneSignal-impl PUBLIC CloneSignal-dsp clap clap-wrapper-extensions)

if (WIN32)
    target_link_libraries(CloneSignal-impl PUBLIC d2d1 dwrite user32 gdi32)
endif()

if (MSVC)
    target_compile_options(CloneSignal-impl PRIVATE /W4 /permissive- /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN)
    if (CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        target_compile_options(CloneSignal-impl PRIVATE /O2 /Oi /Ot)
    endif()
else()
    target_compile_options(CloneSignal-impl PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# Assemble CLAP and VST3 targets via clap-wrapper
# ---------------------------------------------------------------------------
set(CLONE_SIGNAL_FORMATS CLAP VST3)

make_clapfirst_plugins(
    TARGET_NAME CloneSignal
    IMPL_TARGET CloneSignal-impl
    OUTPUT_NAME "Clone-Signal"
    ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/PluginEntry.cpp"
    BUNDLE_IDENTIFIER "com.clonesignal.chorus"
    BUNDLE_VERSION "${PROJECT_VERSION}"
    COPY_AFTER_BUILD FALSE
    WINDOWS_FOLDER_VST3 ${CLONE_SIGNAL_VST3_FOLDER}
    PLUGIN_FORMATS ${CLONE_SIGNAL_FORMATS}
    ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins"
)

# Make the default build target build both CLAP and VST3
add_custom_target(Clone-Signal-All ALL DEPENDS CloneSignal_all)

# ---------------------------------------------------------------------------
# Verification & Audio Test Suite
# ---------------------------------------------------------------------------
if (CLONE_SIGNAL_BUILD_TESTS)
    add_executable(CloneSignal-DspTests tests/DspTests.cpp)
    target_link_libraries(CloneSignal-DspTests PRIVATE CloneSignal-dsp clap)

    add_executable(CloneSignal-PluginTests tests/PluginHostTests.cpp)
    target_link_libraries(CloneSignal-PluginTests PRIVATE CloneSignal-dsp clap)
    add_dependencies(CloneSignal-PluginTests CloneSignal_all)

    if (WIN32)
        add_executable(CloneSignal-GuiPreview
            tests/RenderGuiPreview.cpp
            src/gui/GuiRenderer.cpp
        )
        target_include_directories(CloneSignal-GuiPreview PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(CloneSignal-GuiPreview PRIVATE CloneSignal-dsp clap d2d1 dwrite windowscodecs ole32)
    endif()

    if (MSVC)
        foreach(t CloneSignal-DspTests CloneSignal-PluginTests)
            target_compile_options(${t} PRIVATE /W4 /permissive- /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN)
            if (CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
                target_compile_options(${t} PRIVATE /O2 /Oi /Ot)
            endif()
        endforeach()
        if (TARGET CloneSignal-GuiPreview)
            target_compile_options(CloneSignal-GuiPreview PRIVATE /W4 /permissive- /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN)
        endif()
    endif()
endif()
