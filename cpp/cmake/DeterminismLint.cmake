# Fails if engine or simulation code names a floating-point type, reads a clock, uses
# unseeded randomness, or uses exceptions (see bg/error.hpp). Presentation code (render.hpp, client_game.hpp, platforms) and the
# scalar definitions themselves (fixed.hpp) are deliberately not listed.
#   cmake -DROOT=<cpp dir> -P DeterminismLint.cmake

set(files
  engine/include/bg/bytes.hpp
  engine/include/bg/client.hpp
  engine/include/bg/error.hpp
  engine/include/bg/fixed_vector.hpp
  engine/include/bg/input.hpp
  engine/include/bg/ledger.hpp
  engine/include/bg/net.hpp
  engine/include/bg/server.hpp
  engine/include/bg/sim.hpp
  engine/include/bg/simulation.hpp
  engine/include/bg/vec2.hpp
  engine/include/bg/vec3.hpp
  engine/include/bg/delta.hpp
  engine/include/bg/reliable.hpp
  engine/include/bg/grid.hpp
  engine/include/bg/spatial.hpp
  engine/src/grid.cpp
  engine/src/ledger.cpp
  engine/src/net.cpp
  shooter/include/shooter/bot.hpp
  shooter/include/shooter/mapper.hpp
  shooter/include/shooter/rules.hpp
  shooter/include/shooter/simulation.hpp
  shooter/include/shooter/snapshot.hpp
  shooter/src/mapper.cpp
  engine/include/bg/json.hpp
  andesite/include/andesite/area_gen.hpp
  andesite/include/andesite/client_game.hpp
  andesite/include/andesite/command.hpp
  andesite/include/andesite/controller.hpp
  andesite/include/andesite/data.hpp
  andesite/include/andesite/game_state.hpp
  andesite/include/andesite/hero.hpp
  andesite/include/andesite/items.hpp
  andesite/include/andesite/local_game.hpp
  andesite/include/andesite/motion.hpp
  andesite/include/andesite/random.hpp
  andesite/include/andesite/save.hpp
  andesite/include/andesite/simulation.hpp
  andesite/include/andesite/combat.hpp
  andesite/include/andesite/snapshot.hpp
  andesite/include/andesite/wire.hpp
  andesite/include/andesite/world.hpp
  andesite/src/area_gen.cpp
  andesite/src/data.cpp
  andesite/src/world.cpp
)

# CMake regexes have no \b, so word boundaries are spelled out.
set(patterns
  "(^|[^A-Za-z0-9_])(float|double|long double)([^A-Za-z0-9_]|$)"
  "<(chrono|random|ctime|time\\.h)>"
  "(^|[^A-Za-z0-9_])(rand|srand|time|clock)[ ]*\\("
  "(steady_clock|system_clock|high_resolution_clock|random_device)"
)

# The journal reader (ledger.cpp) is a PC tool; a failed BG_ASSERT throws from error.cpp.
set(exceptionPattern "(^|[^A-Za-z0-9_])(throw|try|catch)([^A-Za-z0-9_]|$)")
set(mayThrow engine/src/ledger.cpp)

set(failures "")
foreach(file IN LISTS files)
  set(filePatterns "${patterns}")
  if(NOT file IN_LIST mayThrow)
    list(APPEND filePatterns "${exceptionPattern}")
  endif()
  file(STRINGS "${ROOT}/${file}" lines)
  set(number 0)
  foreach(line IN LISTS lines)
    math(EXPR number "${number} + 1")
    string(REGEX REPLACE "//.*$" "" code "${line}") # comments may talk about anything
    foreach(pattern IN LISTS filePatterns)
      if(code MATCHES "${pattern}")
        list(APPEND failures "${file}:${number}: ${line}")
      endif()
    endforeach()
  endforeach()
endforeach()

if(failures)
  list(JOIN failures "\n  " report)
  message(FATAL_ERROR "Determinism lint failed. Simulation code must use the scalar template, the ledger's time, GameRng and bg::Error:\n  ${report}")
endif()
list(LENGTH files count)
message(STATUS "Determinism lint: ${count} files clean")
