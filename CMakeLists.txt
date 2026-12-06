cmake_minimum_required(VERSION 3.20...4.0)
project(Endfield_Factory_Optimizer VERSION 1.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /O2")
else()
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3")
endif()

# Option to enable debug output (disabled by default for performance)
option(ENABLE_DEBUG_OUTPUT "Enable detailed debug logging to stderr" OFF)
if(ENABLE_DEBUG_OUTPUT)
    add_compile_definitions(DEBUG_OUTPUT)
    message(STATUS "Debug output enabled (DEBUG_OUTPUT defined)")
endif()

# Option to build native Raylib + Dear ImGui GUI (disabled automatically for Emscripten)
option(BUILD_NATIVE_GUI "Build native Raylib/ImGui graphical interface" ON)
if(EMSCRIPTEN)
    set(BUILD_NATIVE_GUI OFF CACHE BOOL "Native Raylib/ImGui GUI is disabled for Emscripten builds" FORCE)
endif()

# Optional sanitizer mode for native GCC/Clang builds: OFF, asan (ASan+UBSan), or tsan (TSan)
set(ENABLE_SANITIZER "OFF" CACHE STRING "Enable sanitizer instrumentation (OFF, asan, tsan)")
set_property(CACHE ENABLE_SANITIZER PROPERTY STRINGS "OFF" "asan" "tsan")

# --- Shared C++ Dependencies ---
include(FetchContent)

# nlohmann-json (shared by core, CLI, native GUI, and WASM)
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(
        json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
        URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
    )
    FetchContent_MakeAvailable(json)
endif()

if(TARGET nlohmann_json::nlohmann_json)
    set(JSON_LIB nlohmann_json::nlohmann_json)
else()
    set(JSON_LIB nlohmann_json)
endif()

# --- C++ Engine Targets ---
include(CTest)
add_subdirectory(engine)
