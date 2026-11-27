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

# Option to build native Raylib + Dear ImGui GUI (disabled automatically for Emscripten)
option(BUILD_NATIVE_GUI "Build native Raylib/ImGui graphical interface" ON)
if(EMSCRIPTEN)
    set(BUILD_NATIVE_GUI OFF CACHE BOOL "Native Raylib/ImGui GUI is disabled for Emscripten builds" FORCE)
endif()

# --- Fetch Dependencies ---
include(FetchContent)

# 1. nlohmann-json (shared by core, CLI, native GUI, and WASM)
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(
        json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    )
    FetchContent_MakeAvailable(json)
endif()

# nlohmann_json handling (target name can vary between find_package and FetchContent)
if(TARGET nlohmann_json::nlohmann_json)
    set(JSON_LIB nlohmann_json::nlohmann_json)
else()
    set(JSON_LIB nlohmann_json)
endif()

# --- Core + Optimizer Static Library (zero GUI/graphics dependencies) ---
set(CORE_SOURCES
    ${CMAKE_SOURCE_DIR}/src/Core/BlueprintParser.cpp
    ${CMAKE_SOURCE_DIR}/src/Core/Debug.cpp
    ${CMAKE_SOURCE_DIR}/src/Core/GameData.cpp
    ${CMAKE_SOURCE_DIR}/src/Optimizer/CompactorLP.cpp
    ${CMAKE_SOURCE_DIR}/src/Optimizer/CompactorMT.cpp
    ${CMAKE_SOURCE_DIR}/src/Optimizer/CompactorSA.cpp
    ${CMAKE_SOURCE_DIR}/src/Optimizer/Router.cpp
    ${CMAKE_SOURCE_DIR}/src/Optimizer/StateHelpers.cpp
)

add_library(endfield_core STATIC ${CORE_SOURCES})
target_include_directories(endfield_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(endfield_core PUBLIC ${JSON_LIB})

# Linux-specific libs for native builds
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_link_libraries(endfield_core PUBLIC m pthread dl)
endif()

# --- WebAssembly Target (Emscripten) ---
if(EMSCRIPTEN)
    option(ENABLE_WASM_THREADS "Enable Emscripten pthreads for multi-threaded SA" OFF)
    set(WASM_OUTPUT_DIR "${CMAKE_SOURCE_DIR}/web/src/wasm/generated" CACHE PATH
        "Output directory for compiled Emscripten JS/WASM artifacts")

    # Enable native WebAssembly exceptions so nlohmann::json parse errors are caught cleanly
    target_compile_options(endfield_core PUBLIC -fwasm-exceptions)

    add_executable(endfield_wasm
        ${CMAKE_SOURCE_DIR}/src/WASM/WasmBindings.cpp
    )
    target_link_libraries(endfield_wasm PRIVATE endfield_core)
    target_compile_options(endfield_wasm PRIVATE -fwasm-exceptions)

    set_target_properties(endfield_wasm PROPERTIES
        SUFFIX ".js"
        RUNTIME_OUTPUT_DIRECTORY "${WASM_OUTPUT_DIR}"
    )

    set_property(TARGET endfield_wasm APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/data/facilities.json"
        "${CMAKE_SOURCE_DIR}/data/items.json"
        "${CMAKE_SOURCE_DIR}/data/recipes.json"
    )

    set(WASM_LINK_OPTIONS
        -lembind
        -fwasm-exceptions
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sEXPORT_NAME=createEndfieldModule
        -sALLOW_MEMORY_GROWTH=1
        -sINITIAL_MEMORY=33554432
        -sENVIRONMENT=web,worker,node
        -sFILESYSTEM=1
        "--embed-file=${CMAKE_SOURCE_DIR}/data@/data"
    )

    if(ENABLE_WASM_THREADS)
        target_compile_options(endfield_core PUBLIC -pthread)
        target_compile_options(endfield_wasm PRIVATE -pthread)
        list(APPEND WASM_LINK_OPTIONS
            -pthread
            -sPTHREAD_POOL_SIZE=navigator.hardwareConcurrency
        )
        message(STATUS "Emscripten WASM pthreads enabled (requires COOP/COEP headers)")
    endif()

    target_link_options(endfield_wasm PRIVATE ${WASM_LINK_OPTIONS})
endif()

# --- Native Executable (CLI + Optional Raylib/ImGui GUI) ---
if(NOT EMSCRIPTEN)
    set(APP_SOURCES
        ${CMAKE_SOURCE_DIR}/src/main.cpp
        ${CMAKE_SOURCE_DIR}/src/CLI/Arguments.cpp
        ${CMAKE_SOURCE_DIR}/src/CLI/HeadlessRunner.cpp
    )

    if(BUILD_NATIVE_GUI)
        # 2. Raylib (Try precompiled first, then system, then FetchContent)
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

        # 3. Dear ImGui (docking branch)
        FetchContent_Declare(
            imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            GIT_TAG         docking
            GIT_SHALLOW     TRUE
        )
        FetchContent_MakeAvailable(imgui)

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

        list(APPEND APP_SOURCES
            ${CMAKE_SOURCE_DIR}/src/GUI/AppWindow.cpp
            ${CMAKE_SOURCE_DIR}/src/GUI/EventHandlers.cpp
            ${CMAKE_SOURCE_DIR}/src/GUI/GuiRunner.cpp
            ${CMAKE_SOURCE_DIR}/src/GUI/ImGuiLayer.cpp
        )
    endif()

    add_executable(${PROJECT_NAME} ${APP_SOURCES})
    target_link_libraries(${PROJECT_NAME} PRIVATE endfield_core)

    if(BUILD_NATIVE_GUI)
        target_compile_definitions(${PROJECT_NAME} PRIVATE BUILD_NATIVE_GUI=1)
        target_link_libraries(${PROJECT_NAME} PRIVATE
            raylib
            imgui_lib
            rlimgui_lib
        )
    endif()
endif()