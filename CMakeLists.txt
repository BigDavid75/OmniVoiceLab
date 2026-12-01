cmake_minimum_required(VERSION 3.22)
project(OmniVoiceLab VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
endif()

# JUCE 8 (AGPLv3 / commercial). Override with -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE for offline builds.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# Signalsmith Stretch (MIT): formant-preserving phase-vocoder pitch shifting for Auto-Tune High Quality mode.
# Header-only; signalsmith-linear (its FFT/STFT dependency) is declared first so Stretch reuses it.
FetchContent_Declare(signalsmith-linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG 0.6.6
    GIT_SHALLOW TRUE)
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG 1.4.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)
set(FETCHCONTENT_QUIET OFF)

add_subdirectory(plugin)
