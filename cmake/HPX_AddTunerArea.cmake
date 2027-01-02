# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# hpx_add_tuner_area(<name> SOURCES <files> [HEADERS <files>])
#
# Add an area to hpx_tune (tools/tuners) from outside the tool, for instance
# from a module of another repository: its sources register the area with
# HPX_TUNE_REGISTER_AREA (tools/tuners/area.hpp) and are compiled into the tool,
# so they include area.hpp and child.hpp by name. Relative paths are relative to
# the calling directory. The files have to exist when CMake runs: a generated
# file's GENERATED property may not reach the tool's directory. The tool may be
# configured before or after the caller: the sources go into the tool if it
# exists already, and are kept for it otherwise (the global property
# HPX_TUNER_AREA_SOURCES). Without the tool (HPX_WITH_TUNING_TOOL=OFF) nothing
# is built.
function(hpx_add_tuner_area name)
  set(multi_value_args SOURCES HEADERS)
  cmake_parse_arguments(area "" "" "${multi_value_args}" ${ARGN})

  if(NOT area_SOURCES)
    hpx_error("hpx_add_tuner_area(${name}): no SOURCES given")
  endif()

  set(files)
  foreach(file ${area_SOURCES} ${area_HEADERS})
    get_filename_component(
      file "${file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    list(APPEND files "${file}")
  endforeach()

  if(TARGET hpx_tune)
    target_sources(hpx_tune PRIVATE ${files})
  else()
    set_property(GLOBAL APPEND PROPERTY HPX_TUNER_AREA_SOURCES ${files})
  endif()
endfunction()
