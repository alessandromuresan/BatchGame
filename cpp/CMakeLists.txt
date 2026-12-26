cmake_minimum_required(VERSION 3.24)
project(BatchGame LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BATCHGAME_BUILD_APP "Build the SDL2 executable (downloads SDL2)" ON)
option(BATCHGAME_BUILD_TESTS "Build the tests (downloads doctest)" ON)
option(BATCHGAME_BUILD_SHOOTER "Build batchgame, the shooter prototype (its library and tests are always built)" OFF)

include(FetchContent)

function(batchgame_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wdouble-promotion -Wshadow)
  endif()
endfunction()

# ---- engine: ledger, journal, generic client/server, interfaces (no OS, no SDL) -----------
add_library(bg_engine engine/src/error.cpp engine/src/ledger.cpp engine/src/net.cpp engine/src/gfx.cpp engine/src/grid.cpp engine/src/json.cpp engine/src/gltf.cpp engine/src/skeleton.cpp engine/src/font.cpp engine/src/audio.cpp)
target_include_directories(bg_engine PUBLIC engine/include)
batchgame_warnings(bg_engine)

# ---- shooter: the game (templated on the simulation scalar) --------------------------------
add_library(bg_shooter shooter/src/mapper.cpp)
target_include_directories(bg_shooter PUBLIC shooter/include)
target_link_libraries(bg_shooter PUBLIC bg_engine)
batchgame_warnings(bg_shooter)

# ---- andesite: the ARPG port (templated on the simulation scalar) ---------------------------
add_library(bg_andesite andesite/src/data.cpp andesite/src/data_files.cpp andesite/src/area_gen.cpp andesite/src/world.cpp)
target_include_directories(bg_andesite PUBLIC andesite/include)
target_link_libraries(bg_andesite PUBLIC bg_engine)
batchgame_warnings(bg_andesite)

# ---- OS platform: clock and UDP -------------------------------------------------------------
add_library(bg_platform_os platform_os/src/os_platform.cpp)
target_include_directories(bg_platform_os PUBLIC platform_os/include)
target_link_libraries(bg_platform_os PUBLIC bg_engine)
if(WIN32)
  target_link_libraries(bg_platform_os PRIVATE ws2_32)
endif()
batchgame_warnings(bg_platform_os)

# ---- SDL platform and the executable --------------------------------------------------------
if(BATCHGAME_BUILD_APP)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  set(SDL2_DISABLE_SDL2MAIN ON CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL2
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(SDL2)

  add_library(bg_platform_sdl platform_sdl/src/sdl_platform.cpp platform_sdl/src/gl_renderer.cpp platform_sdl/src/png_writer.cpp platform_sdl/src/sdl_audio.cpp)
  target_include_directories(bg_platform_sdl PUBLIC platform_sdl/include)
  # PRIVATE: nothing outside this library can include SDL headers.
  target_link_libraries(bg_platform_sdl PUBLIC bg_engine PRIVATE SDL2::SDL2-static)
  batchgame_warnings(bg_platform_sdl)

  if(BATCHGAME_BUILD_SHOOTER)
    add_executable(batchgame app/main.cpp)
    target_link_libraries(batchgame PRIVATE bg_shooter bg_platform_os bg_platform_sdl)
    if(MINGW)
      target_link_options(batchgame PRIVATE -static) # runs without the MinGW runtime on PATH
    endif()
    batchgame_warnings(batchgame)
  endif()

  add_executable(andesite andesite/app/main.cpp)
  target_link_libraries(andesite PRIVATE bg_andesite bg_platform_os bg_platform_sdl)
  if(MINGW)
    target_link_options(andesite PRIVATE -static) # runs without the MinGW runtime on PATH
  endif()
  batchgame_warnings(andesite)
endif()

# ---- tests ----------------------------------------------------------------------------------
if(BATCHGAME_BUILD_TESTS)
  enable_testing()
  # Header only: SOURCE_SUBDIR points nowhere so doctest's own (CMake < 3.5) script is never run.
  FetchContent_Declare(doctest
    URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR header-only)
  FetchContent_MakeAvailable(doctest)
  add_library(doctest_header INTERFACE)
  target_include_directories(doctest_header SYSTEM INTERFACE ${doctest_SOURCE_DIR})
  add_library(doctest::doctest ALIAS doctest_header)

  add_executable(bg_tests tests/test_main.cpp tests/test_fixed.cpp tests/test_containers.cpp tests/test_ledger.cpp tests/test_gameplay.cpp tests/test_cross.cpp tests/test_3d.cpp tests/test_net.cpp tests/test_world.cpp
    tests/andesite/test_world.cpp tests/andesite/test_session.cpp tests/andesite/test_solo.cpp
    tests/andesite/test_combat.cpp tests/andesite/test_items.cpp tests/andesite/test_ui.cpp tests/andesite/test_audio.cpp
    tests/andesite/test_art.cpp platform_psx/src/qr.cpp)
  target_link_libraries(bg_tests PRIVATE bg_shooter bg_andesite doctest::doctest)
  target_compile_definitions(bg_tests PRIVATE ANDESITE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/andesite/data" ANDESITE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/andesite/assets" ANDESITE_PSX_MODELS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/platform_psx/models")
  target_include_directories(bg_tests PRIVATE platform_psx/src) # the format of the PlayStation's models
  if(MINGW)
    target_link_options(bg_tests PRIVATE -static)
  endif()
  batchgame_warnings(bg_tests)
  add_test(NAME bg_tests COMMAND bg_tests)

  # The C++ stand-in for the .NET banned-API analyzer.
  add_test(NAME determinism_lint COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeterminismLint.cmake)
endif()
