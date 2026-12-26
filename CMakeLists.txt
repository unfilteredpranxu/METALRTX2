cmake_minimum_required(VERSION 3.20)
project(MetalRTX VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(METALRTX_BUILD_TESTS "Build cross-platform C++ unit tests" ON)
option(METALRTX_ENABLE_UI "Build Material 3 UIKit overlay (iOS/Apple only)" ON)
option(METALRTX_ENABLE_LOGGING "Enable os_log diagnostics" ON)
option(METALRTX_FETCH_UPSTREAM_SHADERS "Fetch glslang, SPIRV-Cross, and stb_image via FetchContent" OFF)
option(METALRTX_ENABLE_SPIRV_OPT "Fetch SPIRV-Tools & SPIRV-Headers to optimize translated SPIR-V" OFF)

find_package(ZLIB REQUIRED)

# 1. Cross-platform pure C++ core + Iris engine (compiles & tests cleanly on Linux, macOS, and iOS)
add_library(metalrtx_core STATIC
    src/core/pack_math.cpp
    src/core/shader_options.cpp
    src/core/cache_key.cpp
    src/iris/zip_reader.cpp
    src/iris/glsl_preprocessor.cpp
    src/iris/iris_directives.cpp
    src/iris/rain_fix.cpp
    src/iris/atlas_classifier.cpp
    src/iris/bedrock_frame.cpp
    src/iris/metal_translator.cpp
    src/iris/draw_capture.cpp
    src/iris/pack_options_ui.cpp
    src/iris/pbr_atlas.cpp
    src/iris/iris_block_entity.cpp
    src/iris/iris_program_exec.cpp
    src/iris/iris_expr.cpp
    src/iris/spirv_rewriter.cpp
    src/iris/glsl_rewriter.cpp
    src/iris/iris_cache.cpp
    src/iris/iris_atlas_match.cpp
    src/iris/shadow_and_world.cpp
    src/iris/world_replay.cpp
    src/iris/world_draw_runtime.cpp
    src/iris/iris_pipeline.cpp
    src/iris/iris_translate.cpp
    src/iris/iris_gles.cpp
    src/iris/debug_save.cpp
)
target_include_directories(metalrtx_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(metalrtx_core PUBLIC ZLIB::ZLIB)
target_compile_options(metalrtx_core PRIVATE -Wall -Wextra -Wpedantic)

# 2. Optional upstream shader compiler dependencies (glslang + SPIRV-Cross + stb_image)
if(METALRTX_FETCH_UPSTREAM_SHADERS)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
    if(METALRTX_ENABLE_SPIRV_OPT)
        set(ENABLE_OPT ON CACHE BOOL "" FORCE)
        set(ALLOW_EXTERNAL_SPIRV_TOOLS ON CACHE BOOL "" FORCE)
        set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
        set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
        set(SKIP_SPIRV_TOOLS_INSTALL ON CACHE BOOL "" FORCE)
        set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
        set(SPIRV-Headers_SOURCE_DIR "" CACHE PATH "" FORCE)
        FetchContent_Declare(SPIRV-Headers
            GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Headers.git
            GIT_TAG        main
            GIT_SHALLOW    TRUE
        )
        FetchContent_Declare(SPIRV-Tools
            GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Tools.git
            GIT_TAG        main
            GIT_SHALLOW    TRUE
        )
        FetchContent_MakeAvailable(SPIRV-Headers SPIRV-Tools)
    else()
        set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    endif()

    FetchContent_Declare(spirv_cross
        GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
        GIT_TAG        main
        GIT_SHALLOW    TRUE
    )
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG        main
        GIT_SHALLOW    TRUE
    )
    FetchContent_Declare(stb
        GIT_REPOSITORY https://github.com/nothings/stb.git
        GIT_TAG        master
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(spirv_cross glslang stb)

    target_compile_definitions(metalrtx_core PUBLIC METALRTX_HAS_UPSTREAM_SHADERS=1)
    target_link_libraries(metalrtx_core PUBLIC
        spirv-cross-core
        spirv-cross-glsl
        spirv-cross-msl
        glslang
        glslang-default-resource-limits
    )
    # Guard for newer glslang releases where SPIRV was merged into glslang target
    if(TARGET SPIRV)
        target_link_libraries(metalrtx_core PUBLIC SPIRV)
    endif()
    if(METALRTX_ENABLE_SPIRV_OPT AND TARGET SPIRV-Tools-opt)
        target_compile_definitions(metalrtx_core PUBLIC METALRTX_HAS_SPIRV_OPT=1)
        target_link_libraries(metalrtx_core PUBLIC SPIRV-Tools-opt)
        if(TARGET SPIRV-Tools-static)
            target_link_libraries(metalrtx_core PUBLIC SPIRV-Tools-static)
        elseif(TARGET SPIRV-Tools)
            target_link_libraries(metalrtx_core PUBLIC SPIRV-Tools)
        endif()
    endif()
    target_include_directories(metalrtx_core PUBLIC
        "${glslang_SOURCE_DIR}"
        "${spirv_cross_SOURCE_DIR}"
        "${stb_SOURCE_DIR}"
    )
    if(METALRTX_ENABLE_SPIRV_OPT AND DEFINED spirv-tools_SOURCE_DIR)
        target_include_directories(metalrtx_core PUBLIC "${spirv-tools_SOURCE_DIR}/include")
    endif()
endif()

if(METALRTX_BUILD_TESTS)
    enable_testing()
    add_executable(metalrtx_tests tests/test_core.cpp)
    target_link_libraries(metalrtx_tests PRIVATE metalrtx_core)
    add_test(NAME metalrtx_core_tests COMMAND metalrtx_tests)
    if(METALRTX_FETCH_UPSTREAM_SHADERS)
        add_executable(metalrtx_bsl_test tests/test_bsl_translate.cpp)
        target_link_libraries(metalrtx_bsl_test PRIVATE metalrtx_core)
    endif()
endif()

# 3. Apple iOS ARM64 dynamic library target (MetalRTX.dylib)
if(APPLE)
    enable_language(OBJC OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

    set(METALRTX_APPLE_SOURCES
        src/core/entry.mm
        src/core/hooks.mm
        src/core/settings.mm
        src/render/auto_logger.mm
        src/render/shader_classifier.mm
        src/render/metalrtx_encoder.mm
        src/render/metalrtx_renderer.mm
        src/render/java_packs.mm
    )
    if(METALRTX_ENABLE_UI)
        list(APPEND METALRTX_APPLE_SOURCES
            src/ui/theme.mm
            src/ui/metalrtx_window.mm
            src/ui/metalrtx_fps_capsule.mm
            src/ui/metalrtx_controls.mm
            src/ui/metalrtx_content.mm
            src/ui/metalrtx_menu.mm
        )
    endif()

    add_library(MetalRTX SHARED ${METALRTX_APPLE_SOURCES})
    target_link_libraries(MetalRTX PRIVATE
        metalrtx_core
        "-framework Foundation"
        "-framework CoreFoundation"
        "-framework CoreGraphics"
        "-framework UIKit"
        "-framework UniformTypeIdentifiers"
        "-framework QuartzCore"
        "-framework Metal"
        c++
        objc
    )
    target_compile_options(MetalRTX PRIVATE -fobjc-arc -Wall -Wextra)

    if(METALRTX_ENABLE_LOGGING)
        target_compile_definitions(MetalRTX PRIVATE METALRTX_ENABLE_LOGGING=1)
    endif()

    set_target_properties(MetalRTX PROPERTIES
        OUTPUT_NAME "MetalRTX"
        PREFIX ""
        SUFFIX ".dylib"
        XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
    )
endif()
