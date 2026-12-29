cmake_minimum_required(VERSION 3.22)

set(CASTA_VERSION "0.1.0" CACHE STRING "Version stamped into the plugins (x.y.z)")
project(CastA VERSION ${CASTA_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static MSVC runtime: users don't need the Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.7
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

add_subdirectory(shared)
include(cmake/CastAPlugin.cmake)

add_subdirectory(plugins/CastAMelody)
