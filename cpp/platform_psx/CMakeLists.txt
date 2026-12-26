# The PlayStation 1 disc: andesite.bin + andesite.cue. A project of its own, because it is built
# with PSn00bSDK's compiler (https://github.com/Lameguy64/PSn00bSDK, release 0.24):
#
#   cmake -S cpp/platform_psx -B cpp/build-psx -G Ninja -DCMAKE_BUILD_TYPE=Release
#         -DCMAKE_TOOLCHAIN_FILE=<PSn00bSDK>/lib/libpsn00b/cmake/sdk.cmake
#   cmake --build cpp/build-psx
cmake_minimum_required(VERSION 3.21)
project(AndesitePsx LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The SDK links all of its libraries by default. Only these are used; not psxgte, parts of which
# come from Sony's library.
set(PSN00BSDK_EXECUTABLE_LINK_LIBRARIES psxgpu_exe_gprel psxspu_exe_gprel psxcd_exe_gprel psxetc_exe_gprel psxapi_exe_gprel c_exe_gprel)

option(ANDESITE_TOUR "Play by itself, tour every region and log the timings to the debug console" OFF)

set(CPP ${CMAKE_CURRENT_SOURCE_DIR}/..)
psn00bsdk_add_executable(andesite GPREL
  src/main.cpp src/characters.cpp src/automap.cpp src/card.cpp src/controls.cpp src/director.cpp src/menus.cpp src/qr.cpp src/report.cpp src/sounds.cpp src/style.cpp src/title.cpp src/effects.cpp src/hud.cpp src/runtime.cpp src/scenery.cpp src/screen.cpp src/data.s
  ${CPP}/engine/src/error.cpp ${CPP}/engine/src/grid.cpp ${CPP}/engine/src/json.cpp
  ${CPP}/andesite/src/data.cpp ${CPP}/andesite/src/area_gen.cpp ${CPP}/andesite/src/world.cpp)
add_custom_target(version COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/version/version.hpp -DIN=${CMAKE_CURRENT_SOURCE_DIR}
  -P ${CMAKE_CURRENT_SOURCE_DIR}/version.cmake BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/version/version.hpp)
add_dependencies(andesite version)
target_include_directories(andesite PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/version)
target_include_directories(andesite BEFORE PRIVATE std)
target_include_directories(andesite PRIVATE ${CPP}/engine/include ${CPP}/andesite/include)
target_compile_options(andesite PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -fno-strict-aliasing>)

if(ANDESITE_TOUR)
  target_compile_definitions(andesite PRIVATE ANDESITE_TOUR)
endif()

set(TUNING ${CPP}/andesite/data)
set_source_files_properties(src/data.s PROPERTIES COMPILE_OPTIONS "-I${TUNING};-I${CMAKE_CURRENT_SOURCE_DIR}/models")
file(GLOB TUNING_FILES ${TUNING}/*.json models/*.bin)
set_property(SOURCE src/data.s APPEND PROPERTY OBJECT_DEPENDS "${TUNING_FILES}")

psn00bsdk_add_cd_image(disc andesite iso.xml DEPENDS andesite system.cnf models/sounds.bin)
