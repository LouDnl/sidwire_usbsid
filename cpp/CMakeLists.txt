cmake_minimum_required(VERSION 3.22)

# Must be set before project() to take effect on macOS
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS version")

project(MidiSid VERSION 0.3.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MSID_BUILD_TESTS  "Build the core unit + parity tests (Catch2)" ON)
option(MSID_BUILD_PLUGIN "Build the JUCE plugin (VST3/AU/Standalone)" ON)
option(MSID_COPY_PLUGINS "Copy built plugins to ~/Library/Audio/Plug-Ins" ON)

if(MSID_BUILD_TESTS)
    enable_testing()
endif()

if(MSVC)
    # sources are UTF-8; many small objects in the JUCE modules
    add_compile_options(/utf-8 /bigobj)
endif()

# Windows: the standalone app plays Stream C64U audio through ASIO as well as Windows Audio.
# The ASIO SDK is Steinberg's, used under its GPLv3 option (compatible with SIDwire's AGPLv3).
# It is downloaded at configure time and checked against its hash, never kept in this repo.
if(WIN32)
    option(MSID_ASIO "Build with ASIO (downloads Steinberg's ASIO SDK)" ON)
endif()
if(MSID_ASIO)
    include(FetchContent)
    FetchContent_Declare(asiosdk
        URL      https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.5_2026-12-10.zip
        URL_HASH SHA256=ef5c3d2d6ce0ee83adfd90dad9fc1c77a7e0e82e46218312ff610919503d8da6
        SOURCE_SUBDIR no-cmake)   # only its headers are needed: don't build its own CMake project
    FetchContent_MakeAvailable(asiosdk)
endif()

add_subdirectory(core)

if(MSID_BUILD_PLUGIN)
    # JUCE 9.0.4 — local clone at external/JUCE (same commit as roughstomp)
    add_subdirectory(external/JUCE)
    add_subdirectory(plugin)
endif()
