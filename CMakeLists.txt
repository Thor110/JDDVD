cmake_minimum_required(VERSION 3.24)

project(JDDVD
    VERSION 0.1.0
    DESCRIPTION "Open engine reimplementation for Judge Dredd: Dredd vs Death (requires original game data)"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(JDDVD_BUILD_GAME   "Build the SDL3 engine executable" ON)
option(JDDVD_BUILD_TOOLS  "Build data inspection tools (asura-tool)" ON)
option(JDDVD_BUILD_TESTS  "Build unit tests" ON)
option(JDDVD_VENDORED_DEPS "Always fetch SDL3/zlib from source instead of using system packages" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

include(cmake/Dependencies.cmake)

# Shared warning settings for our own targets only.
add_library(jddvd_warnings INTERFACE)
if(MSVC)
    target_compile_options(jddvd_warnings INTERFACE /W4 /permissive- /utf-8)
    target_compile_definitions(jddvd_warnings INTERFACE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(jddvd_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
endif()

# ---------------------------------------------------------------------------
# Core library: platform-independent file formats and utilities (no SDL).
# ---------------------------------------------------------------------------
add_library(jddvd_core STATIC
    src/core/FileSystem.cpp
    src/core/Log.cpp
    src/formats/asura/AsuraArchive.cpp
    src/formats/asura/Resources.cpp
    src/formats/asura/Chunks.cpp
    src/formats/asura/Cmp.cpp
    src/formats/asura/Mesh.cpp
    src/formats/asura/Collision.cpp
    src/formats/asura/LevelMesh.cpp
    src/formats/asura/Skeleton.cpp
    src/formats/asura/Animation.cpp
    src/formats/asura/Sound.cpp
    src/formats/asura/Entity.cpp
    src/formats/asura/Cutscene.cpp
    src/formats/asura/Lights.cpp
    src/formats/asura/Particles.cpp
    src/formats/asura/Tannoy.cpp
    src/formats/asura/Objectives.cpp
    src/formats/asura/CharacterAi.cpp
    src/formats/asura/Visibility.cpp
    src/formats/asura/Navigation.cpp
    src/formats/asura/Logic.cpp
    src/formats/asura/SpriteAtlas.cpp
    src/formats/asura/Npc.cpp
    src/formats/asura/SoundBank.cpp
    src/game/Character.cpp
    src/game/Actors.cpp
    src/game/Skinning.cpp
    src/game/ViewArms.cpp
    src/game/Objectives.cpp
    src/game/ActorClips.cpp
    src/game/RapSheet.cpp
    src/game/Music.cpp
    src/game/Script.cpp
    src/game/CutscenePlayer.cpp
    src/game/ModelLighting.cpp
    src/game/Ambience.cpp
    src/game/LevelVisibility.cpp
    src/game/Navigation.cpp
    src/game/Lift.cpp
    src/game/Particles.cpp
    src/frontend/Profile.cpp
    src/render/Rasterizer.cpp
    src/formats/asura/ResourceIndex.cpp
    src/formats/bink/Bink.cpp
    src/formats/bink/BinkVideo.cpp
    src/formats/bink/BinkTables.cpp
    src/formats/image/Dds.cpp
    src/formats/image/Tga.cpp
    src/formats/image/Ico.cpp
    src/install/Installer.cpp
    src/formats/DataSurvey.cpp
)
target_include_directories(jddvd_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(jddvd_core PUBLIC ZLIB::ZLIB Threads::Threads PRIVATE jddvd_warnings)

# The per-pixel and per-sample code is optimised in every configuration: an
# unoptimised software rasterizer or video decoder is too slow to play with,
# and Visual Studio opens a folder in its Debug configuration by default.
set(JDDVD_HOT_SOURCES src/render/Rasterizer.cpp src/game/Skinning.cpp)
file(GLOB JDDVD_BINK_SOURCES CONFIGURE_DEPENDS src/formats/bink/*.cpp)
list(APPEND JDDVD_HOT_SOURCES ${JDDVD_BINK_SOURCES})
if(MSVC)
    # /O2 cannot be combined with the run-time checks Debug adds (/RTC1).
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    set_source_files_properties(${JDDVD_HOT_SOURCES} PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:/O2;/Ob2>")
else()
    set_source_files_properties(${JDDVD_HOT_SOURCES} PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

# ---------------------------------------------------------------------------
# Engine executable.
# ---------------------------------------------------------------------------
if(JDDVD_BUILD_GAME)
    add_executable(jddvd
        src/main.cpp
        src/engine/AssetBrowser.cpp
        src/engine/LevelPlay.cpp
        src/engine/Cutscenes.cpp
        src/engine/PlacedAnims.cpp
        src/engine/ViewArms.cpp
        src/engine/ObjectivesPlay.cpp
        src/engine/NpcOrders.cpp
        src/engine/Breakables.cpp
        src/engine/Speech.cpp
        src/engine/AudioMixer.cpp
        src/engine/Crash.cpp
        src/engine/MusicPlayer.cpp
    src/engine/GameHud.cpp
        src/engine/Engine.cpp
        src/engine/GameData.cpp
        src/engine/Input.cpp
        src/frontend/UiFont.cpp
        src/frontend/Menu.cpp
        src/frontend/FrontEnd.cpp
        src/frontend/Movie.cpp
    )
    target_link_libraries(jddvd PRIVATE jddvd_core SDL3::SDL3 jddvd_warnings)
    if(WIN32)
        target_link_libraries(jddvd PRIVATE dbghelp) # crash reports name the calls
        # No console window in any build: the log goes to jddvd.log; run
        # from a terminal, the program writes to that terminal (main.cpp).
        set_target_properties(jddvd PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
    if(APPLE)
        set_target_properties(jddvd PROPERTIES MACOSX_BUNDLE OFF)
    endif()
endif()

if(JDDVD_BUILD_TOOLS)
    add_executable(asura-tool tools/asura_tool.cpp)
    target_link_libraries(asura-tool PRIVATE jddvd_core jddvd_warnings)
endif()

if(JDDVD_BUILD_TESTS)
    enable_testing()
    add_executable(jddvd_tests tests/test_main.cpp)
    target_link_libraries(jddvd_tests PRIVATE jddvd_core jddvd_warnings)
    add_test(NAME jddvd_tests COMMAND jddvd_tests)
endif()
