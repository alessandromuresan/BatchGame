# Which commit a disc was built from, for its reports: cmake -DOUT=<file> -DIN=<source> -P version.cmake
execute_process(COMMAND git -C ${IN} describe --always --dirty=+ --abbrev=7 --exclude=* OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT version)
  set(version unknown)
endif()
file(CONFIGURE OUTPUT ${OUT} CONTENT "#pragma once\n// Made by version.cmake. A + stands for changes that were not committed.\nconstexpr char Version[] = \"${version}\";\n")
