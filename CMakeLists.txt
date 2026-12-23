cmake_minimum_required(VERSION 3.20)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
project(BRITEEngine C CXX)

# raylib's bundled GLFW needs Objective-C for its Cocoa backend on macOS; enabled here, once,
# up front, so it doesn't surface as a confusing configure error deep inside FetchContent.
if(APPLE)
    enable_language(OBJC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------
# The web platform
# ---------------------------------------------------------
# Built with Emscripten's toolchain (EMSCRIPTEN), the engine is WebAssembly in a browser page: its GL is WebGL 2,
# OpenGL ES 3; it has no threads; and the page, not the program, owns the loop -- Application::Run hands RunFrame to
# the browser's frame callback (Framework/Application.cpp). What changes for it, each where it applies:
#   raylib       its web platform, on OpenGL ES 3 rather than its web default, ES 2 (WebGL 1);
#   Box2D        no AVX2 (WebAssembly has no AVX);
#   the shaders  GLSL ES 3.00 (the shader block below);
#   the tests    not built by default: BRITETests is a native program, and proves the same C++ natively.



# Configure release asset packing
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_definitions(USE_PACKED_ASSETS)
endif()

include(FetchContent)

# ---------------------------------------------------------
# What is built: the core, and one optional module per backend
# ---------------------------------------------------------
# The CORE is the ECS orchestrator: the Application and its fixed-timestep loop, the scene stack, the input layer,
# the ECS components and events, the render pass and the render system, and the interfaces every backend implements
# (application, input, render, physics). Its only API dependency is EnTT. It is always built.
#
# Each backend, and each optional service, is a MODULE: its own static library, its own include root, and its own
# third-party dependencies, fetched only when the module is on. Every module is ON by default, so a consumer that
# says nothing builds everything, as before the split; a consumer turns off what it does not use.
option(BRITE_BUILD_RAYLIB "Build the raylib application, input and render backends (and the raylib camera helpers)" ON)
option(BRITE_BUILD_BOX2D "Build the Box2D physics backend and the area-of-interest system" ON)
option(BRITE_BUILD_BOX3D "Build the Box3D physics backend" ON)
option(BRITE_BUILD_AUDIO "Build the audio module: SoLoud, and the sounds a scene keeps" ON)
option(BRITE_BUILD_PERSISTENCE "Build the persistence module: PhysicsFS, packed assets and a saved game state" ON)
option(BRITE_BUILD_CONTENT "Build the content module: shipped files named once, read through one root, and a manifest" ON)
option(BRITE_BUILD_DEBUG_UI "Fetch rlImGui and put it on the include path (a debug UI's raylib binding; needs raylib)" ON)
# The UI module: documents and stylesheets (RmlUi's RML and RCSS) laid out with no window and no GPU and drawn through the
# RenderPass. ON by default wherever the raylib module is (its fonts are rasterised by raylib), and OFF -- not an error --
# where raylib is off, so a headless build that switches raylib off need not know the module exists.
include(CMakeDependentOption)
cmake_dependent_option(BRITE_BUILD_UI
    "Build the UI module: RmlUi documents and stylesheets, drawn through RenderPass (needs raylib; reads through PhysicsFS)"
    ON "BRITE_BUILD_RAYLIB" OFF)
# The Tracy profiler is OFF by default. Tracy LISTENS ON THE NETWORK: a program built with it opens a port, and the first
# run on Windows asks the person at the keyboard for firewall access. A consumer that wants to profile sets this ON before
# add_subdirectory(). BRITE's ProfilerLifetimeTests are built only when it is ON, so a build that checks the profiler's
# lifetime configures with -DBRITE_ENABLE_PROFILER=ON.
option(BRITE_ENABLE_PROFILER "Build the Tracy profiler into the core (started and stopped by the Application). It listens on the network" OFF)

if(BRITE_BUILD_DEBUG_UI AND NOT BRITE_BUILD_RAYLIB)
    message(FATAL_ERROR "BRITE_BUILD_DEBUG_UI binds a debug UI to raylib: it needs BRITE_BUILD_RAYLIB")
endif()

# ---------------------------------------------------------
# Dependencies -- each fetched only by what needs it
# ---------------------------------------------------------

if(BRITE_BUILD_RAYLIB)
    # Raylib, PINNED to one commit of its master branch. It was fetched from master itself, so a fresh configure
    # compiled whatever master held that day, and master has renamed rlgl functions under code that calls them. The
    # pin is the commit most builds of the day compiled -- read from the pax header GitHub writes into a downloaded
    # master.tar.gz -- though not all: build directories that fetched master on other days hold other commits, and
    # each compiles raylib once more when it reconfigures onto the pin (a directory that fetched it downloads the
    # pinned archive). Move it on purpose, and build everything when you do.
    FetchContent_Declare(
        raylib
        URL https://github.com/raysan5/raylib/archive/dad422a430815ec595a5b241d65934ca612e5920.tar.gz
    )
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
    # Disable Raylib's internal audio module to prevent dr_wav symbol collisions with SoLoud
    set(CUSTOMIZE_BUILD ON CACHE BOOL "Allow customizing raylib" FORCE)
    set(SUPPORT_MODULE_RAUDIO OFF CACHE BOOL "Disable raylib audio" FORCE)
    # JPEG textures on. raylib leaves JPEG out by default -- its config.h says so,
    # and with CUSTOMIZE_BUILD the options above start from those same defaults --
    # so a model whose file carried a JPEG texture drew without it, with only a
    # raylib log line to say why. PNG is raylib's default and stays on. HDR stays
    # off: nothing here needs it yet.
    set(SUPPORT_FILEFORMAT_JPG ON CACHE BOOL "Load JPEG images and textures" FORCE)
    if(EMSCRIPTEN)
        # The web platform (above): WebGL 2, so raylib links -sMIN_WEBGL_VERSION=2 and -sMAX_WEBGL_VERSION=2 itself.
        set(GRAPHICS "GRAPHICS_API_OPENGL_ES3" CACHE STRING "raylib's graphics API" FORCE)
    endif()

    FetchContent_MakeAvailable(raylib)
endif()

# EnTT -- the core's one API dependency.
FetchContent_Declare(
    entt
    URL https://github.com/skypjack/entt/archive/refs/tags/v3.13.1.tar.gz
)
FetchContent_MakeAvailable(entt)

if(BRITE_BUILD_BOX2D)
    # Box2D
    FetchContent_Declare(
        box2d
        URL https://github.com/erincatto/box2d/archive/refs/tags/v3.0.0.tar.gz
    )
    set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
    set(BOX2D_VALIDATION OFF CACHE BOOL "" FORCE)
    if(EMSCRIPTEN)
        set(BOX2D_AVX2 OFF CACHE BOOL "" FORCE)
    endif()
    FetchContent_MakeAvailable(box2d)
endif()

if(BRITE_BUILD_BOX3D)
    # Box3D
    FetchContent_Declare(
        box3d
        URL https://github.com/erincatto/box3d/archive/refs/heads/main.zip
    )
    set(BOX3D_SAMPLES OFF CACHE BOOL "" FORCE)
    set(BOX3D_VALIDATION OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(box3d)
endif()

if(BRITE_BUILD_RAYLIB OR BRITE_BUILD_PERSISTENCE OR BRITE_BUILD_CONTENT)
    # nlohmann_json: the raylib module reads glTF materials with it, the persistence module writes the game state, the
    # content module reads and writes manifests.
    FetchContent_Declare(
        nlohmann_json
        URL https://github.com/nlohmann/json/archive/refs/tags/v3.11.3.tar.gz
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

if(BRITE_BUILD_PERSISTENCE OR BRITE_BUILD_UI)
    # PhysicsFS -- the persistence module's files, and every file the UI module reads -- pinned to one commit: a
    # branch's archive is a moving target, and a clean configure would build whatever upstream held that day. Not to
    # its newest release, release-3.2.0: its cmake_minimum_required(VERSION 3.0) is refused by CMake 4 ("Compatibility
    # with CMake < 3.5 has been removed"). This is main as of 2026-10-26 -- the 3.3.0 line every build until now
    # compiled, since it fetched main -- whose own minimum is 3.5...4.0. The hash makes the archive itself the pin: a
    # different download stops the configure rather than building something else.
    FetchContent_Declare(
        physfs
        URL https://github.com/icculus/physfs/archive/c30aa9086d4caf7548ee76655376aa7aa9098ffc.tar.gz
        URL_HASH SHA256=52a73e474b3226516ca4ae590fb1b7b20be3c29d04f64cb05270ed873b846744
    )
    set(PHYSFS_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(PHYSFS_BUILD_TEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(physfs)
endif()

if(BRITE_BUILD_UI)
    # RmlUi, the UI module's layout and styling, pinned to its 6.3 release by the archive's hash: a different download
    # stops the configure rather than building something else. Built static, with NO font engine of its own -- so
    # FreeType is neither fetched nor linked: the module hands RmlUi one on raylib's rasteriser -- and none of its
    # samples, bindings or plugins. Its options are its own (RMLUI_*), forced here as the other dependencies' are;
    # BUILD_SHARED_LIBS, which RmlUi reads and every other project might, is set for RmlUi alone and put back.
    FetchContent_Declare(
        rmlui
        URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
        URL_HASH SHA256=d977298bb6147610e5984d5db85ddf284020d655a8713913f6982074f1dbdede
    )
    set(RMLUI_FONT_ENGINE "none" CACHE STRING "" FORCE)
    set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
    set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
    set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
    set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
    set(RMLUI_HARFBUZZ_SAMPLE OFF CACHE BOOL "" FORCE)
    set(RMLUI_TRACY_PROFILING OFF CACHE BOOL "" FORCE)
    if(DEFINED BUILD_SHARED_LIBS)
        set(BRITE_SAVED_BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS}")
    endif()
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_MakeAvailable(rmlui)
    set_target_properties(rmlui_debugger PROPERTIES EXCLUDE_FROM_ALL TRUE) # its debugger: built only if linked
    if(DEFINED BRITE_SAVED_BUILD_SHARED_LIBS)
        set(BUILD_SHARED_LIBS "${BRITE_SAVED_BUILD_SHARED_LIBS}")
        unset(BRITE_SAVED_BUILD_SHARED_LIBS)
    else()
        unset(BUILD_SHARED_LIBS)
    endif()
endif()

if(BRITE_BUILD_DEBUG_UI)
    # rlImGui (Requires raylib and imgui)
    FetchContent_Declare(
        rlImGui
        URL https://github.com/raylib-extras/rlImGui/archive/refs/heads/main.zip
    )
    FetchContent_MakeAvailable(rlImGui)
endif()

# spdlog -- the core's log.
FetchContent_Declare(
    spdlog
    URL https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.tar.gz
)
FetchContent_MakeAvailable(spdlog)

if(BRITE_ENABLE_PROFILER)
    # Tracy Profiler
    FetchContent_Declare(
        tracy
        URL https://github.com/wolfpld/tracy/archive/refs/tags/v0.10.tar.gz
    )
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    # The profiler's lifetime is the framework's: it starts and stops with the Application
    # (include/Core/Profiler.hpp), so its threads end inside main() rather than during static
    # destruction, where a runtime that skips thread_local destructors for threads ending in
    # exit() leaves Tracy's queue writing into a dead thread's storage.
    set(TRACY_DELAYED_INIT ON CACHE BOOL "" FORCE)
    set(TRACY_MANUAL_LIFETIME ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(tracy)
endif()

if(BRITE_BUILD_AUDIO)
    # SoLoud (Compiling directly from source)
    FetchContent_Declare(
        soloud
        URL https://github.com/jarikomppa/soloud/archive/refs/tags/RELEASE_20200207.tar.gz
    )
    FetchContent_MakeAvailable(soloud)
    add_library(soloud STATIC
        ${soloud_SOURCE_DIR}/src/core/soloud.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_audiosource.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_bus.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_3d.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_basicops.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_faderops.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_filterops.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_getters.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_setters.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_voicegroup.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_core_voiceops.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_fader.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_fft.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_fft_lut.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_file.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_filter.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_misc.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_queue.cpp
        ${soloud_SOURCE_DIR}/src/core/soloud_thread.cpp
        ${soloud_SOURCE_DIR}/src/backend/miniaudio/soloud_miniaudio.cpp
        ${soloud_SOURCE_DIR}/src/audiosource/wav/soloud_wav.cpp
        ${soloud_SOURCE_DIR}/src/audiosource/wav/soloud_wavstream.cpp
        ${soloud_SOURCE_DIR}/src/audiosource/wav/dr_impl.cpp
        ${soloud_SOURCE_DIR}/src/audiosource/wav/stb_vorbis.c
    )
    target_compile_definitions(soloud PRIVATE WITH_MINIAUDIO)
    target_include_directories(soloud PUBLIC ${soloud_SOURCE_DIR}/include)
endif()

# ---------------------------------------------------------
# CMake Macros
# ---------------------------------------------------------

macro(brite_setup_assets TARGET_NAME)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_custom_command(
            TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../BRITE-Engine/assets" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
            COMMAND ${CMAKE_COMMAND} -E tar "cfv" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets.pak" --format=zip "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
            COMMENT "Packaging engine and client assets into assets.pak..."
        )
    else()
        add_custom_command(
            TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../BRITE-Engine/assets" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
            COMMENT "Merging engine and client assets to build directory..."
        )
    endif()
endmacro()

# The content module's build half: brite_add_content and brite_content_manifest.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/BriteContent.cmake)

# ---------------------------------------------------------
# The core
# ---------------------------------------------------------

add_library(BRITECore STATIC
    src/Core/InputManager.cpp
    src/Core/HeldRepeat.cpp
    src/Core/Profiler.cpp
    src/Systems/RenderSystem.cpp
    src/Systems/PhysicsSystem.cpp
    src/Framework/Application.cpp
    src/Framework/Scene.cpp
    src/Backends/MeshData.cpp
)
add_library(BRITE::Core ALIAS BRITECore)
target_include_directories(BRITECore PUBLIC include)
target_link_libraries(BRITECore PUBLIC EnTT::EnTT spdlog::spdlog)
if(BRITE_ENABLE_PROFILER)
    target_link_libraries(BRITECore PUBLIC TracyClient)
endif()
if(WIN32)
    target_link_libraries(BRITECore PUBLIC ws2_32 dbghelp)
endif()

# The math alone: header-only, no dependency at all, for code that wants BRITE's vectors and nothing else.
add_library(BRITEMath INTERFACE)
add_library(BRITE::Math ALIAS BRITEMath)
target_include_directories(BRITEMath INTERFACE include)

# ---------------------------------------------------------
# The modules
# ---------------------------------------------------------
# Every module links the core: it builds on the core's interfaces and log, and it takes the core's sanitizer flags
# (below) with them, so a module is instrumented exactly as the core is.

# Every module this configure builds, for the aggregate below.
set(BRITE_MODULES "")

if(BRITE_BUILD_RAYLIB)
    add_library(BRITERaylib STATIC
        modules/raylib/src/Backends/GltfMaterials.cpp
        modules/raylib/src/Backends/Raylib/RaylibApplicationBackend.cpp
        modules/raylib/src/Backends/Raylib/GamepadRecovery.cpp
        modules/raylib/src/Backends/Raylib/GamepadRecoveryWin32.cpp
        modules/raylib/src/Backends/Raylib/RaylibInputBackend.cpp
        modules/raylib/src/Backends/Raylib/RaylibRenderBackend.cpp
        modules/raylib/src/Backends/Raylib/RaylibPostChain.cpp
        modules/raylib/src/Backends/Raylib/RaylibSceneAssets.cpp
    )
    add_library(BRITE::Raylib ALIAS BRITERaylib)
    target_include_directories(BRITERaylib PUBLIC modules/raylib/include)
    # The PBR shader is compiled INTO the engine, so a client draws lit models
    # without staging any asset files. The GLSL stays in assets/shaders/ as the
    # editable source; it is read here at configure time into a generated header of
    # string literals, and listing the two files in CMAKE_CONFIGURE_DEPENDS makes a
    # build after editing them reconfigure on its own rather than link a stale copy.
    #
    # The HDR pass's own shaders (the bloom chain, the tone map, primitives through the tone curve) are embedded the
    # same way. A shader holding the line `#include "tone_curve.glsl"` has assets/shaders/tone_curve.glsl put in its
    # place here -- GLSL has no include of its own -- so the curve is written once for every shader that needs it.
    #
    # Each shader is written once, for desktop OpenGL: its first line is `#version 330`, and the desktop build embeds the
    # file as it is. A platform whose GL is OpenGL ES 3 -- the web's WebGL 2 -- reads GLSL ES 3.00 instead, which wants
    # its own version line and a default precision for floats and for every kind of sampler the shaders use. There the
    # first line is replaced by BRITE_SHADER_ES_PREAMBLE and nothing else changes, so the shaders themselves are written
    # in the GLSL both accept (no implicit int-to-float conversion, no name of a built-in reused). The backend inserts a
    # variant's defines after the first line, which stays the version line on both.
    set(BRITE_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders")
    if(EMSCRIPTEN)
        set(BRITE_SHADERS_GLSL_ES ON)
    else()
        set(BRITE_SHADERS_GLSL_ES OFF)
    endif()
    set(BRITE_SHADER_DESKTOP_VERSION "#version 330")
    set(BRITE_SHADER_ES_PREAMBLE "#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp samplerCube;
precision highp sampler2DShadow;")
    file(READ "${BRITE_SHADER_DIR}/tone_curve.glsl" BRITE_TONE_CURVE_GLSL)
    file(READ "${BRITE_SHADER_DIR}/motion_depth.glsl" BRITE_MOTION_DEPTH_GLSL)
    # On a GLSL ES platform nothing native compiles the ES text, so it is checked here, as it is embedded, by
    # glslangValidator when one is found: a shader the platform's compiler would refuse stops the configure, rather than
    # passing every native case and drawing nothing in the browser.
    if(BRITE_SHADERS_GLSL_ES)
        find_program(BRITE_GLSLANG_VALIDATOR glslangValidator
                     DOC "glslangValidator, which checks the embedded shaders' GLSL ES text as it is made")
        if(NOT BRITE_GLSLANG_VALIDATOR)
            message(WARNING "BRITE: no glslangValidator found, so the embedded shaders' GLSL ES text is NOT checked: "
                            "set BRITE_GLSLANG_VALIDATOR to one")
        endif()
    endif()
    # Reads assets/shaders/<file> into <variable> as the platform embeds it. Each further argument is a variant the
    # backend compiles the shader as -- the defines it inserts after the first line -- and is checked too.
    function(brite_read_shader variable file)
        file(READ "${BRITE_SHADER_DIR}/${file}" source)
        # The whole first line, without its line ending: `#version 330 core` would pass a test of its start and then
        # lose ` core` to nothing on ES.
        string(FIND "${source}" "\n" lineEnd)
        string(SUBSTRING "${source}" 0 ${lineEnd} firstLine)
        string(REGEX REPLACE "\r$" "" firstLine "${firstLine}")
        if(NOT firstLine STREQUAL BRITE_SHADER_DESKTOP_VERSION)
            message(FATAL_ERROR "assets/shaders/${file}'s first line is not `${BRITE_SHADER_DESKTOP_VERSION}`: every "
                                "embedded shader's is, so that each platform can be given its own version line")
        endif()
        if(BRITE_SHADERS_GLSL_ES)
            string(LENGTH "${firstLine}" versionLength)
            string(SUBSTRING "${source}" ${versionLength} -1 rest)
            set(source "${BRITE_SHADER_ES_PREAMBLE}${rest}")
        endif()
        string(REPLACE "#include \"tone_curve.glsl\"" "${BRITE_TONE_CURVE_GLSL}" source "${source}")
        string(REPLACE "#include \"motion_depth.glsl\"" "${BRITE_MOTION_DEPTH_GLSL}" source "${source}")
        if(BRITE_SHADERS_GLSL_ES AND BRITE_GLSLANG_VALIDATOR)
            if(file MATCHES "\\.vs$")
                set(stage vert)
            else()
                set(stage frag)
            endif()
            string(FIND "${source}" "\n" lineEnd)
            math(EXPR lineEnd "${lineEnd} + 1")
            string(SUBSTRING "${source}" 0 ${lineEnd} versionLine)
            string(SUBSTRING "${source}" ${lineEnd} -1 body)
            set(index 0)
            foreach(defines IN ITEMS "as it stands" ${ARGN})
                if(defines STREQUAL "as it stands")
                    set(text "${source}")
                else()
                    set(text "${versionLine}${defines}${body}")
                endif()
                set(checked "${CMAKE_CURRENT_BINARY_DIR}/shader_check/${file}.${index}.${stage}")
                file(WRITE "${checked}" "${text}")
                execute_process(COMMAND "${BRITE_GLSLANG_VALIDATOR}" -S ${stage} "${checked}"
                                RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
                if(NOT result EQUAL 0)
                    message(FATAL_ERROR "assets/shaders/${file} is refused as GLSL ES 3.00 (${defines}); the text "
                                        "checked is ${checked}:\n${log}")
                endif()
                math(EXPR index "${index} + 1")
            endforeach()
        endif()
        set(${variable} "${source}" PARENT_SCOPE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRITE_SHADER_DIR}/${file}")
    endfunction()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRITE_SHADER_DIR}/tone_curve.glsl")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRITE_SHADER_DIR}/motion_depth.glsl")
    # The variants the backend compiles (RaylibRenderBackend.cpp, EnsurePbrShader and the shadow pass;
    # RaylibPostChain.cpp, the motion velocity draw): an instanced vertex stage, the lit one skinned, and the lit
    # fragment stage with every combination of its features -- up to BRITE::MaxCascades shadow cascades
    # (ShadowCascades.hpp).
    set(BRITE_INSTANCED_VARIANT "#define BRITE_INSTANCED 1\n")
    # The skinned variant of the lit, shadow-depth and motion velocity vertex stages: a posed skinned model, skinned in
    # the shader.
    set(BRITE_SKINNED_VARIANT "#define BRITE_SKINNED 1\n")
    set(BRITE_PBR_FS_VARIANTS "")
    foreach(hdr 0 1)
        foreach(cascades 0 1 2 3 4)
            foreach(filter 0 1 2)
                foreach(reflections 0 1)
                    set(variant "#define BRITE_HDR ${hdr}\n#define BRITE_SHADOW_CASCADES ${cascades}\n")
                    string(APPEND variant "#define BRITE_SHADOW_FILTER ${filter}\n#define BRITE_REFLECTIONS ${reflections}\n")
                    list(APPEND BRITE_PBR_FS_VARIANTS "${variant}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
    brite_read_shader(BRITE_PBR_VS pbr.vs "${BRITE_INSTANCED_VARIANT}" "${BRITE_SKINNED_VARIANT}")
    brite_read_shader(BRITE_PBR_FS pbr.fs ${BRITE_PBR_FS_VARIANTS})
    configure_file(modules/raylib/src/Backends/Raylib/PbrShaderSource.hpp.in
                   "${CMAKE_CURRENT_BINARY_DIR}/generated/Backends/Raylib/PbrShaderSource.hpp" @ONLY)
    brite_read_shader(BRITE_POST_FULLSCREEN_VS post_fullscreen.vs)
    brite_read_shader(BRITE_POST_BLOOM_DOWN_FS post_bloom_down.fs)
    brite_read_shader(BRITE_POST_BLOOM_UP_FS post_bloom_up.fs)
    brite_read_shader(BRITE_POST_TONEMAP_FS post_tonemap.fs)
    brite_read_shader(BRITE_AUTHORED_COLOUR_VS authored_colour.vs)
    brite_read_shader(BRITE_AUTHORED_COLOUR_FS authored_colour.fs)
    brite_read_shader(BRITE_SHADOW_DEPTH_VS shadow_depth.vs "${BRITE_INSTANCED_VARIANT}" "${BRITE_SKINNED_VARIANT}")
    brite_read_shader(BRITE_SHADOW_DEPTH_FS shadow_depth.fs)
    brite_read_shader(BRITE_MOTION_VELOCITY_VS motion_velocity.vs "${BRITE_INSTANCED_VARIANT}" "${BRITE_SKINNED_VARIANT}")
    brite_read_shader(BRITE_MOTION_VELOCITY_FS motion_velocity.fs)
    brite_read_shader(BRITE_MOTION_RESOLVE_FS motion_resolve.fs)
    brite_read_shader(BRITE_MOTION_TILES_FS motion_tiles.fs)
    brite_read_shader(BRITE_MOTION_GATHER_FS motion_gather.fs)
    brite_read_shader(BRITE_REFLECTION_BLUR_FS reflection_blur.fs)
    configure_file(modules/raylib/src/Backends/Raylib/PostShaderSource.hpp.in
                   "${CMAKE_CURRENT_BINARY_DIR}/generated/Backends/Raylib/PostShaderSource.hpp" @ONLY)
    target_include_directories(BRITERaylib PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(BRITERaylib PUBLIC BRITECore raylib nlohmann_json::nlohmann_json)
    list(APPEND BRITE_MODULES BRITERaylib)
endif()

if(BRITE_BUILD_BOX2D)
    add_library(BRITEBox2D STATIC
        modules/box2d/src/Systems/Box2DBackend.cpp
        modules/box2d/src/Systems/AoISystem.cpp
    )
    add_library(BRITE::Box2D ALIAS BRITEBox2D)
    target_include_directories(BRITEBox2D PUBLIC modules/box2d/include)
    target_link_libraries(BRITEBox2D PUBLIC BRITECore box2d)
    list(APPEND BRITE_MODULES BRITEBox2D)
endif()

if(BRITE_BUILD_BOX3D)
    add_library(BRITEBox3D STATIC modules/box3d/src/Systems/Box3DBackend.cpp)
    add_library(BRITE::Box3D ALIAS BRITEBox3D)
    target_include_directories(BRITEBox3D PUBLIC modules/box3d/include)
    target_link_libraries(BRITEBox3D PUBLIC BRITECore box3d)
    list(APPEND BRITE_MODULES BRITEBox3D)
endif()

if(BRITE_BUILD_AUDIO)
    add_library(BRITEAudio STATIC modules/audio/src/Audio/SceneSounds.cpp)
    add_library(BRITE::Audio ALIAS BRITEAudio)
    target_include_directories(BRITEAudio PUBLIC modules/audio/include)
    target_link_libraries(BRITEAudio PUBLIC BRITECore soloud)
    list(APPEND BRITE_MODULES BRITEAudio)
endif()

if(BRITE_BUILD_CONTENT)
    # Shipped files named once and read through one root, checked against the manifest the build writes
    # (cmake/BriteContent.cmake). Plain files; IContentSource is the seam an archive source would plug into.
    add_library(BRITEContent STATIC
        modules/content/src/Content/Sha256.cpp
        modules/content/src/Content/Manifest.cpp
        modules/content/src/Content/ContentRoot.cpp
        modules/content/src/Content/Folders.cpp
    )
    add_library(BRITE::Content ALIAS BRITEContent)
    target_include_directories(BRITEContent PUBLIC modules/content/include)
    target_link_libraries(BRITEContent PUBLIC BRITECore PRIVATE nlohmann_json::nlohmann_json)
    if(WIN32)
        # SHGetKnownFolderPath and CoTaskMemFree.
        target_link_libraries(BRITEContent PRIVATE shell32 ole32)
    endif()
    list(APPEND BRITE_MODULES BRITEContent)
    if(BRITE_BUILD_RAYLIB)
        # raylib's file loads routed through a content root: built when both modules are.
        target_sources(BRITERaylib PRIVATE modules/raylib/src/Backends/Raylib/RaylibContentLoads.cpp)
        target_link_libraries(BRITERaylib PUBLIC BRITEContent)
    endif()
endif()

if(BRITE_BUILD_PERSISTENCE)
    add_library(BRITEPersistence STATIC modules/persistence/src/Persistence/SaveStore.cpp)
    add_library(BRITE::Persistence ALIAS BRITEPersistence)
    target_include_directories(BRITEPersistence PUBLIC modules/persistence/include ${physfs_SOURCE_DIR}/src)
    target_link_libraries(BRITEPersistence PUBLIC BRITECore nlohmann_json::nlohmann_json physfs-static)
    list(APPEND BRITE_MODULES BRITEPersistence)
endif()

if(BRITE_BUILD_UI)
    # The UI module (modules/ui/include/UI/UiContext.hpp says what it does and leaves out). RmlUi, raylib and PhysicsFS
    # are its PRIVATE dependencies: no RmlUi type crosses its headers, so a consumer reaches the module's API and
    # nothing of RmlUi's.
    add_library(BRITEUi STATIC
        modules/ui/src/UI/UiContext.cpp
        modules/ui/src/UI/RenderInterface.cpp
        modules/ui/src/UI/FontEngine.cpp
        modules/ui/src/UI/Interfaces.cpp
    )
    add_library(BRITE::UI ALIAS BRITEUi)
    target_include_directories(BRITEUi PUBLIC modules/ui/include PRIVATE ${physfs_SOURCE_DIR}/src)
    target_link_libraries(BRITEUi PUBLIC BRITECore PRIVATE RmlUi::Core raylib physfs-static)
    list(APPEND BRITE_MODULES BRITEUi)
endif()

if(BRITE_BUILD_DEBUG_UI)
    # Today the module is rlImGui's sources on the include path and nothing more: ImGui itself is not fetched and
    # nothing is compiled, so a consumer cannot call it yet. It is kept so that a debug UI can be built on it.
    add_library(BRITEDebugUI INTERFACE)
    add_library(BRITE::DebugUI ALIAS BRITEDebugUI)
    target_include_directories(BRITEDebugUI INTERFACE ${rlimgui_SOURCE_DIR})
    target_link_libraries(BRITEDebugUI INTERFACE BRITERaylib)
    list(APPEND BRITE_MODULES BRITEDebugUI)
endif()

# ---------------------------------------------------------
# BRITEEngine: the core and every module this configure builds
# ---------------------------------------------------------
# What a consumer linked before the split, and still may: with every module on, it carries what the one engine
# library did.
add_library(BRITEEngine INTERFACE)
target_link_libraries(BRITEEngine INTERFACE BRITECore ${BRITE_MODULES})

# ---------------------------------------------------------
# Sanitizers (ASan + UBSan)
# ---------------------------------------------------------
# These MUST be usage requirements on the core target, not directory-level
# add_compile_options(). Directory properties are snapshotted by a target when it
# is created, so a bare add_compile_options() placed after add_library() misses
# the engine entirely, and never reaches clients at all (clients add_subdirectory()
# this file before declaring their own targets, and directory properties only
# flow parent -> child). PUBLIC on the core propagates to every module (each links
# the core), to BRITETests and to every client executable that links BRITEEngine or
# any module, so the whole program is instrumented consistently.
if(CMAKE_BUILD_TYPE MATCHES Debug)
    set(BRITE_SANITIZERS_DEFAULT ON)
else()
    set(BRITE_SANITIZERS_DEFAULT OFF)
endif()
option(BRITE_ENABLE_SANITIZERS "Build BRITE and its clients with AddressSanitizer and UBSan"
       ${BRITE_SANITIZERS_DEFAULT})

if(BRITE_ENABLE_SANITIZERS)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        target_compile_options(BRITECore PUBLIC
            -fsanitize=address -fsanitize=undefined -fno-omit-frame-pointer)
        target_link_options(BRITECore PUBLIC
            -fsanitize=address -fsanitize=undefined)
        message(STATUS "BRITE: ASan + UBSan enabled (engine, tests, and clients)")
        # RmlUi does not link the core, so it would be the one uninstrumented library that hands the module standard
        # containers it grows itself -- where AddressSanitizer's container checks see half the story. It is built
        # under AddressSanitizer as the module is.
        if(TARGET rmlui_core)
            target_compile_options(rmlui_core PRIVATE -fsanitize=address -fno-omit-frame-pointer)
        endif()
        # Tracy's crash handler goes first in the vectored exception chain and, while a profiler
        # is connected, takes any access violation for a crash -- including the first-chance faults
        # AddressSanitizer raises on purpose to commit its shadow memory -- and ends the process.
        # With the sanitizers on, crashes are AddressSanitizer's to report.
        if(BRITE_ENABLE_PROFILER)
            target_compile_definitions(TracyClient PUBLIC TRACY_NO_CRASH_HANDLER)
        endif()
    else()
        message(WARNING "BRITE_ENABLE_SANITIZERS is ON but compiler '${CMAKE_CXX_COMPILER_ID}' is unsupported; ignoring")
    endif()
endif()

enable_testing()

# BRITE's own suite is built and registered with ctest when BRITE is the project being configured, and not when another
# project adds BRITE with add_subdirectory: that project's ctest is its own suite, and the engine's would otherwise
# run inside it -- and be linked by its every build -- whatever the project was testing. BRITE_BUILD_TESTS turns the
# suite on there too. Top level is read as CMAKE_SOURCE_DIR being this directory, which every CMake this file accepts
# can say; PROJECT_IS_TOP_LEVEL says the same from 3.21 on.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND NOT EMSCRIPTEN)
    set(BRITE_BUILD_TESTS_DEFAULT ON)
else()
    set(BRITE_BUILD_TESTS_DEFAULT OFF)
endif()
option(BRITE_BUILD_TESTS
       "Build BRITETests and register it with ctest (default: only when BRITE is the top-level project, not on the web)"
       ${BRITE_BUILD_TESTS_DEFAULT})

if(BRITE_BUILD_TESTS)
    # GoogleTest: fetched for BRITE's own suite and nothing else. A project that adds BRITE and has tests of its own
    # declares GoogleTest itself; were it to declare the same before adding BRITE, FetchContent's first declaration
    # would be the one both use.
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    # The core's cases always, and each module's only when the module is built.
    set(BRITE_TEST_SOURCES
        tests/InputManagerTests.cpp
        tests/HeldRepeatTests.cpp
        tests/TickFractionTests.cpp
        tests/FrameStepTests.cpp
        tests/ApplicationLifetimeTests.cpp
        tests/SceneStackTests.cpp
        tests/FixedTickHookTests.cpp
        tests/ScenePhysicsTests.cpp
        tests/PhysicsSystemTests.cpp
        tests/RenderSystemTests.cpp
        tests/ToneCurveTests.cpp
        tests/ShadowCascadeTests.cpp
        tests/ModuleBoundaryTests.cpp
    )
    if(BRITE_ENABLE_PROFILER)
        list(APPEND BRITE_TEST_SOURCES tests/ProfilerLifetimeTests.cpp)
    endif()
    if(BRITE_BUILD_RAYLIB)
        list(APPEND BRITE_TEST_SOURCES
            tests/GamepadRecoveryTests.cpp
            tests/MeshDataTests.cpp
            tests/ModelMaterialTests.cpp
            tests/ModelReadbackTests.cpp
            tests/SkeletalAnimationTests.cpp
            tests/MultisampleTests.cpp
            tests/GltfMaterialsTests.cpp
            tests/WindowModeTests.cpp
            tests/DepthWriteTests.cpp
            tests/TranslucentDrawOrderTests.cpp
            tests/RenderTargetTests.cpp
            tests/HdrPassTests.cpp
            tests/BloomTests.cpp
            tests/MotionBlurTests.cpp
            tests/AdditiveBlendTests.cpp
            tests/SunShadowTests.cpp
            tests/ReflectionTests.cpp
            tests/MaterialSpecularTests.cpp
            tests/ReflectionBlurTests.cpp
            tests/ReflectionMultisampleTests.cpp
            tests/InstancingTests.cpp
            tests/RaylibSceneAssetsTests.cpp
        )
        # The wheel and key-repeat cases call GLFW, which links only from a static raylib on its Desktop (GLFW) platform.
        get_target_property(BRITE_RAYLIB_TYPE raylib TYPE)
        if(BRITE_RAYLIB_TYPE STREQUAL "STATIC_LIBRARY" AND (NOT PLATFORM OR PLATFORM STREQUAL "Desktop"))
            list(APPEND BRITE_TEST_SOURCES tests/RaylibInputBackendTests.cpp)
        endif()
    endif()
    if(BRITE_BUILD_BOX2D)
        # The backend and the area of interest, each driven on a registry with no window or application.
        list(APPEND BRITE_TEST_SOURCES tests/Box2DBackendTests.cpp tests/AoISystemTests.cpp)
    endif()
    if(BRITE_BUILD_BOX3D)
        list(APPEND BRITE_TEST_SOURCES tests/Box3DBackendTests.cpp)
    endif()
    if(BRITE_BUILD_RAYLIB AND BRITE_BUILD_BOX2D)
        # Scenes on raylib's window, swapped as fast as they tick, each stepping a Box2D world.
        list(APPEND BRITE_TEST_SOURCES tests/SceneFuzzTest.cpp)
    endif()
    if(BRITE_BUILD_PERSISTENCE)
        list(APPEND BRITE_TEST_SOURCES tests/SaveStoreTests.cpp)
    endif()
    if(BRITE_BUILD_CONTENT)
        list(APPEND BRITE_TEST_SOURCES tests/ContentTests.cpp tests/ContentManifestScriptTests.cpp
                                       tests/ContentBuildTests.cpp)
        if(BRITE_BUILD_RAYLIB)
            list(APPEND BRITE_TEST_SOURCES tests/RaylibContentLoadsTests.cpp)
        endif()
    endif()
    if(BRITE_BUILD_AUDIO)
        list(APPEND BRITE_TEST_SOURCES tests/SceneSoundsTests.cpp)
    endif()
    if(BRITE_BUILD_RAYLIB)
        # The raylib backend drawing RenderPass's 2D geometry, under a hidden window.
        list(APPEND BRITE_TEST_SOURCES tests/Geometry2DTests.cpp)
    endif()
    if(BRITE_BUILD_UI)
        # The UI module, headless: no window and no GPU, its drawing recorded by a backend that keeps what it is given.
        list(APPEND BRITE_TEST_SOURCES tests/UiDocumentTests.cpp)
    endif()
    add_executable(BRITETests ${BRITE_TEST_SOURCES})
    target_link_libraries(BRITETests PRIVATE BRITEEngine gtest_main)
    # Which modules this configure builds, for ModuleBoundaryTests: each one's headers must be reachable exactly then.
    set_source_files_properties(tests/ModuleBoundaryTests.cpp PROPERTIES COMPILE_DEFINITIONS
        "BRITE_TEST_MODULE_UI=$<BOOL:${BRITE_BUILD_UI}>;BRITE_TEST_MODULE_RAYLIB=$<BOOL:${BRITE_BUILD_RAYLIB}>;BRITE_TEST_MODULE_BOX2D=$<BOOL:${BRITE_BUILD_BOX2D}>;BRITE_TEST_MODULE_BOX3D=$<BOOL:${BRITE_BUILD_BOX3D}>;BRITE_TEST_MODULE_AUDIO=$<BOOL:${BRITE_BUILD_AUDIO}>;BRITE_TEST_MODULE_PERSISTENCE=$<BOOL:${BRITE_BUILD_PERSISTENCE}>;BRITE_TEST_MODULE_DEBUG_UI=$<BOOL:${BRITE_BUILD_DEBUG_UI}>;BRITE_TEST_MODULE_CONTENT=$<BOOL:${BRITE_BUILD_CONTENT}>")
    # Whether the content module is built, for ModelReadbackTests: its case of a model loaded through a routing.
    set_source_files_properties(tests/ModelReadbackTests.cpp PROPERTIES COMPILE_DEFINITIONS
        "BRITE_TEST_MODULE_CONTENT=$<BOOL:${BRITE_BUILD_CONTENT}>")
    # ContentManifestScriptTests runs the manifest script as a build would.
    set_source_files_properties(tests/ContentManifestScriptTests.cpp PROPERTIES COMPILE_DEFINITIONS
        "BRITE_TEST_CMAKE_COMMAND=\"${CMAKE_COMMAND}\";BRITE_TEST_MANIFEST_SCRIPT=\"${BRITE_CONTENT_MANIFEST_SCRIPT}\"")
    if(BRITE_BUILD_UI)
        # UiDocumentTests mounts its documents' folder, and the folder of raylib's own example font (Anonymous Pro, under
        # the SIL Open Font License, which the file carries in its name table) -- read where they are, never copied.
        # And one document packed as an application packs assets.pak -- a zip -- at build time, beside BRITETests.
        set(BRITE_TEST_UI_PAK "${CMAKE_CURRENT_BINARY_DIR}/ui_fixture.pak")
        add_custom_command(OUTPUT "${BRITE_TEST_UI_PAK}"
            COMMAND ${CMAKE_COMMAND} -E tar cf "${BRITE_TEST_UI_PAK}" --format=zip swatch.rml swatch.rcss
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui"
            DEPENDS tests/ui/swatch.rml tests/ui/swatch.rcss
            COMMENT "Packing the UI test fixture into ui_fixture.pak")
        add_custom_target(BRITETestUiPak DEPENDS "${BRITE_TEST_UI_PAK}")
        add_dependencies(BRITETests BRITETestUiPak)
        set_source_files_properties(tests/UiDocumentTests.cpp PROPERTIES COMPILE_DEFINITIONS
            "BRITE_TEST_UI_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/ui\";BRITE_TEST_FONT_DIR=\"${raylib_SOURCE_DIR}/examples/text/resources\";BRITE_TEST_UI_PAK=\"${BRITE_TEST_UI_PAK}\""
            INCLUDE_DIRECTORIES "${physfs_SOURCE_DIR}/src") # PhysicsFS itself, to mount as an application would
    endif()
    if(WIN32)
        # ProfilerLifetimeTests finds its own profiler's port in the table of listening sockets.
        target_link_libraries(BRITETests PRIVATE iphlpapi)
    endif()

    if(BRITE_BUILD_CONTENT)
        # The content module's build half, used as a client would: a content set staged beside BRITETests and the
        # manifest that names it, read back by ContentBuildTests. Building BRITETests alone leaves the manifest
        # unwritten -- build every target, as ctest expects.
        brite_add_content(BRITETestContent FROM tests/content INTO content)
        brite_content_manifest(BRITETests APP BRITETests CONTENT BRITETestContent VERSION test SEQUENCE 1
                               PROPERTIES purpose=fixture)
    endif()

    include(GoogleTest)
    gtest_discover_tests(BRITETests)
endif()

# ---------------------------------------------------------
# The examples
# ---------------------------------------------------------
# examples/hello is the smallest application that draws something that moves, and the README quotes it. It is built with
# the engine so that it cannot go stale -- and only when BRITE is the project being configured, as the tests are: a
# project that adds BRITE with add_subdirectory (a client) never gets the example's target. BRITE_BUILD_EXAMPLES turns
# it on there too. It is not run by ctest: it opens a visible window, and the profiler (on by default) makes a new
# program ask Windows for network access.
#
# examples/lit_cube draws a cube through the lit (PBR) path, and builds for the web platform as a page: the smallest
# proof that the engine draws, lit, in a browser.
#
# examples/ui_menu is a menu written as a document and a stylesheet, drawn by the UI module (when it is built), also
# for the web platform as a page.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(BRITE_BUILD_EXAMPLES_DEFAULT ON)
else()
    set(BRITE_BUILD_EXAMPLES_DEFAULT OFF)
endif()
option(BRITE_BUILD_EXAMPLES
       "Build examples/hello and examples/lit_cube (default: only when BRITE is the top-level project; needs raylib)"
       ${BRITE_BUILD_EXAMPLES_DEFAULT})
if(BRITE_BUILD_EXAMPLES AND BRITE_BUILD_RAYLIB)
    add_subdirectory(examples/hello)
    add_subdirectory(examples/lit_cube)
    if(BRITE_BUILD_UI)
        # examples/ui_menu: a document and a stylesheet drawn by the UI module, on the desktop and as a page.
        add_subdirectory(examples/ui_menu)
    endif()
endif()
