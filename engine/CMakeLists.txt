set(ENGINE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

if(MSVC)
    set(ENDFIELD_WARNING_FLAGS /W4)
else()
    set(ENDFIELD_WARNING_FLAGS -Wall -Wextra)
endif()

set(ENDFIELD_SANITIZER_COMPILE_FLAGS "")
set(ENDFIELD_SANITIZER_LINK_FLAGS "")
if(NOT EMSCRIPTEN AND NOT MSVC AND ENABLE_SANITIZER AND NOT ENABLE_SANITIZER STREQUAL "OFF")
    string(TOLOWER "${ENABLE_SANITIZER}" SANITIZER_MODE)
    if(SANITIZER_MODE STREQUAL "asan")
        set(ENDFIELD_SANITIZER_COMPILE_FLAGS -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
        set(ENDFIELD_SANITIZER_LINK_FLAGS -fsanitize=address,undefined)
    elseif(SANITIZER_MODE STREQUAL "tsan")
        set(ENDFIELD_SANITIZER_COMPILE_FLAGS -O1 -g -fsanitize=thread -fno-omit-frame-pointer)
        set(ENDFIELD_SANITIZER_LINK_FLAGS -fsanitize=thread)
    else()
        message(FATAL_ERROR "Unsupported ENABLE_SANITIZER='${ENABLE_SANITIZER}' (expected OFF, asan, or tsan)")
    endif()
    message(STATUS "Sanitizer enabled: ${SANITIZER_MODE}")
endif()

# --- Core + Optimizer Static Library (zero GUI/graphics dependencies) ---
set(CORE_SOURCES
    ${ENGINE_SRC_DIR}/core/BlueprintParser.cpp
    ${ENGINE_SRC_DIR}/core/Debug.cpp
    ${ENGINE_SRC_DIR}/core/GameData.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorLP.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorLP1D.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorMT.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorSA.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorSAMetrics.cpp
    ${ENGINE_SRC_DIR}/optimizer/CompactorSAPerturb.cpp
    ${ENGINE_SRC_DIR}/optimizer/ConstraintGeometry.cpp
    ${ENGINE_SRC_DIR}/optimizer/IncrementalRouter.cpp
    ${ENGINE_SRC_DIR}/optimizer/OptimizerSessionEdits.cpp
    ${ENGINE_SRC_DIR}/optimizer/Router.cpp
    ${ENGINE_SRC_DIR}/optimizer/RouterVerify.cpp
    ${ENGINE_SRC_DIR}/optimizer/StateHelpers.cpp
    ${ENGINE_SRC_DIR}/optimizer/WolongGeometry.cpp
)

add_library(endfield_core STATIC ${CORE_SOURCES})
target_include_directories(endfield_core PUBLIC "${ENGINE_SRC_DIR}")
target_link_libraries(endfield_core PUBLIC ${JSON_LIB})
target_compile_options(endfield_core PRIVATE ${ENDFIELD_WARNING_FLAGS})
if(ENDFIELD_SANITIZER_COMPILE_FLAGS)
    target_compile_options(endfield_core PUBLIC ${ENDFIELD_SANITIZER_COMPILE_FLAGS})
    target_link_options(endfield_core PUBLIC ${ENDFIELD_SANITIZER_LINK_FLAGS})
endif()

# Linux-specific libs for native builds
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_link_libraries(endfield_core PUBLIC m pthread dl)
endif()

# --- WebAssembly Target (Emscripten) ---
if(EMSCRIPTEN)
    option(ENABLE_WASM_THREADS "Enable Emscripten pthreads for multi-threaded SA" OFF)
    set(WASM_OUTPUT_DIR "${CMAKE_SOURCE_DIR}/web/generated/wasm" CACHE PATH
        "Output directory for compiled Emscripten JS/WASM artifacts")
    file(MAKE_DIRECTORY "${WASM_OUTPUT_DIR}")

    # Enable native WebAssembly exceptions so nlohmann::json parse errors are caught cleanly
    target_compile_options(endfield_core PUBLIC -fwasm-exceptions)

    add_executable(endfield_wasm
        ${ENGINE_SRC_DIR}/wasm/WasmBindings.cpp
    )
    target_link_libraries(endfield_wasm PRIVATE endfield_core)
    target_compile_options(endfield_wasm PRIVATE -fwasm-exceptions ${ENDFIELD_WARNING_FLAGS})

    set_target_properties(endfield_wasm PROPERTIES
        SUFFIX ".js"
        RUNTIME_OUTPUT_DIRECTORY "${WASM_OUTPUT_DIR}"
    )

    file(GLOB ENDFIELD_LANG_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/data/lang/*.json")
    set_property(TARGET endfield_wasm APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/data/facilities.json"
        "${CMAKE_SOURCE_DIR}/data/items.json"
        "${CMAKE_SOURCE_DIR}/data/recipes.json"
        ${ENDFIELD_LANG_FILES}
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

# --- Native CLI Executable ---
if(NOT EMSCRIPTEN)
    set(APP_SOURCES
        ${ENGINE_SRC_DIR}/cli/main.cpp
        ${ENGINE_SRC_DIR}/cli/Arguments.cpp
        ${ENGINE_SRC_DIR}/cli/HeadlessRunner.cpp
    )

    add_executable(${PROJECT_NAME} ${APP_SOURCES})
    set_target_properties(${PROJECT_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    )
    target_link_libraries(${PROJECT_NAME} PRIVATE endfield_core)
    target_compile_options(${PROJECT_NAME} PRIVATE ${ENDFIELD_WARNING_FLAGS})

    if(BUILD_TESTING)
        add_executable(endfield_compactor_lp_tests
            ${CMAKE_SOURCE_DIR}/tests/engine/CompactorLPTests.cpp
        )
        target_link_libraries(endfield_compactor_lp_tests PRIVATE endfield_core)
        target_compile_options(endfield_compactor_lp_tests PRIVATE ${ENDFIELD_WARNING_FLAGS})
        add_test(NAME CompactorLPTests
            COMMAND endfield_compactor_lp_tests
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        )

        add_executable(endfield_router_tests
            ${CMAKE_SOURCE_DIR}/tests/engine/RouterTests.cpp
        )
        target_link_libraries(endfield_router_tests PRIVATE endfield_core)
        target_compile_options(endfield_router_tests PRIVATE ${ENDFIELD_WARNING_FLAGS})
        add_test(NAME RouterTests
            COMMAND endfield_router_tests
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        )

        add_executable(endfield_router_bench
            ${CMAKE_SOURCE_DIR}/tests/benchmarks/RouterBenchmark.cpp
        )
        target_link_libraries(endfield_router_bench PRIVATE endfield_core)
        target_compile_options(endfield_router_bench PRIVATE ${ENDFIELD_WARNING_FLAGS})
    endif()
endif()
