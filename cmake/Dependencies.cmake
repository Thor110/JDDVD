# Dependency resolution: prefer system packages, fall back to pinned sources.
include(FetchContent)

set(JDDVD_SDL3_TAG release-3.4.8 CACHE STRING "SDL3 git tag used when fetching")
set(JDDVD_ZLIB_TAG v1.3.1        CACHE STRING "zlib git tag used when fetching")

# ---------------------------------------------------------------- zlib
if(NOT JDDVD_VENDORED_DEPS)
    find_package(ZLIB QUIET)
endif()
if(NOT TARGET ZLIB::ZLIB)
    message(STATUS "JDDVD: fetching zlib ${JDDVD_ZLIB_TAG}")
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG        ${JDDVD_ZLIB_TAG}
        GIT_SHALLOW    TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(zlib)
    # zlib's own CMake does not attach include dirs to its targets.
    target_include_directories(zlibstatic INTERFACE ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
else()
    message(STATUS "JDDVD: using system zlib")
endif()

# ---------------------------------------------------------------- SDL3
if(JDDVD_BUILD_GAME)
    if(NOT JDDVD_VENDORED_DEPS)
        find_package(SDL3 CONFIG QUIET)
    endif()
    if(NOT TARGET SDL3::SDL3)
        message(STATUS "JDDVD: fetching SDL3 ${JDDVD_SDL3_TAG}")
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON  CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG        ${JDDVD_SDL3_TAG}
            GIT_SHALLOW    TRUE
            EXCLUDE_FROM_ALL)
        FetchContent_MakeAvailable(SDL3)
    else()
        message(STATUS "JDDVD: using system SDL3")
    endif()
endif()
