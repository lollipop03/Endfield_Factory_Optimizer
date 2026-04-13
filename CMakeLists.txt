cmake_minimum_required(VERSION 3.20...4.0)
project(Endfield_Factory_Optimizer LANGUAGES CXX)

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

# --- Fetch Dependencies ---
include(FetchContent)

# 1. Raylib (Try precompiled first, then system, then FetchContent)
set(RAYLIB_ROOT "${CMAKE_SOURCE_DIR}/vendor/raylib_lib")
set(RAYLIB_LIB_DIR "${RAYLIB_ROOT}/lib")
set(RAYLIB_INCLUDE_DIR "${RAYLIB_ROOT}/include")

if(EXISTS "${RAYLIB_LIB_DIR}/libraylib.a" AND EXISTS "${RAYLIB_INCLUDE_DIR}/raylib.h")
    # Use vendor-provided precompiled raylib
    add_library(raylib STATIC IMPORTED)
    set_target_properties(raylib PROPERTIES
        IMPORTED_LOCATION "${RAYLIB_LIB_DIR}/libraylib.a"
        INTERFACE_INCLUDE_DIRECTORIES "${RAYLIB_INCLUDE_DIR}"
    )
    message(STATUS "Using precompiled raylib from vendor/raylib_lib")
else()
    # Try to find raylib installed in the system (e.g., via apt)
    find_package(raylib QUIET)
    if(raylib_FOUND)
        message(STATUS "Using system-installed raylib")
    else()
        # Fallback to FetchContent (Build from source)
        message(STATUS "Raylib not found. Fetching from GitHub...")
        set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            raylib
            GIT_REPOSITORY https://github.com/raysan5/raylib.git
            GIT_TAG 5.5
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(raylib)
    endif()
endif()

# 2. Dear ImGui (docking branch)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG         docking
    GIT_SHALLOW     TRUE
)
FetchContent_MakeAvailable(imgui)

# 3. nlohmann-json
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(
        json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    )
    FetchContent_MakeAvailable(json)
endif()

# Build Dear ImGui as a library
add_library(imgui_lib STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
)
target_include_directories(imgui_lib PUBLIC ${imgui_SOURCE_DIR})

# 4. rlImGui (Raylib ImGui binding)
FetchContent_Declare(
    rlimgui
    GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git
    GIT_TAG         main
    GIT_SHALLOW     TRUE
)
FetchContent_MakeAvailable(rlimgui)

add_library(rlimgui_lib STATIC
    ${rlimgui_SOURCE_DIR}/rlImGui.cpp
)
target_include_directories(rlimgui_lib PUBLIC ${rlimgui_SOURCE_DIR})
target_link_libraries(rlimgui_lib PUBLIC raylib imgui_lib)

# --- Collect Sources ---
file(GLOB_RECURSE SOURCES
    ${CMAKE_SOURCE_DIR}/src/*.cpp
)

# --- Main Executable ---
add_executable(${PROJECT_NAME} ${SOURCES})
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/src)

# nlohmann_json handling (target name can vary between find_package and FetchContent)
if(TARGET nlohmann_json::nlohmann_json)
    set(JSON_LIB nlohmann_json::nlohmann_json)
else()
    set(JSON_LIB nlohmann_json)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE 
    raylib 
    imgui_lib 
    rlimgui_lib 
    ${JSON_LIB}
)

# Linux-specific libs
if(UNIX AND NOT APPLE)
    target_link_libraries(${PROJECT_NAME} PRIVATE m pthread dl)
endif()