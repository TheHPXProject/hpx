# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# The smoke test of the idle area, and of the parts all areas share (the driver,
# child.hpp, the report): tests.unit.tools.tuners.hpx_tune

add_hpx_executable(
  hpx_tune_test INTERNAL_FLAGS
  SOURCES hpx_tune.cpp ../child.cpp
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Tools/Tuners"
)

# the tool it runs, and where it writes its files
add_dependencies(hpx_tune_test hpx_tune)
target_compile_definitions(
  hpx_tune_test
  PRIVATE "HPX_TUNE_EXECUTABLE=\"$<TARGET_FILE:hpx_tune>\""
          "HPX_TUNE_TEST_DIRECTORY=\"${CMAKE_CURRENT_BINARY_DIR}\""
          "HPX_TUNE_CMAKE_COMMAND=\"${CMAKE_COMMAND}\""
)

add_hpx_unit_test("tools.tuners" hpx_tune)

# The idle area end to end: hpx_tune --check of files the tool wrote and of
# files written by hand, the pools' idle settings read back by its children:
# tests.unit.tools.tuners.hpx_tune_idle_end_to_end

add_hpx_executable(
  hpx_tune_idle_end_to_end_test INTERNAL_FLAGS
  SOURCES idle_end_to_end.cpp
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Tools/Tuners"
)

add_dependencies(hpx_tune_idle_end_to_end_test hpx_tune)
target_compile_definitions(
  hpx_tune_idle_end_to_end_test
  PRIVATE "HPX_TUNE_EXECUTABLE=\"$<TARGET_FILE:hpx_tune>\""
          "HPX_TUNE_TEST_DIRECTORY=\"${CMAKE_CURRENT_BINARY_DIR}\""
)

add_hpx_unit_test("tools.tuners" hpx_tune_idle_end_to_end)

# The idle area's effect: the runtime started with the tool's file and files
# written by hand, the default pool's mode, fast idle rounds and spin observed,
# and the adaptive tuner from the tool's file and from its defaults on all cores
# where every idle period is on the path of the program, checked for workers
# that stay without a spin:
# tests.unit.tools.tuners.hpx_tune_idle_effect_end_to_end

# (only with idle backoff: without it no worker sleeps or spins)
if(HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF)
  add_hpx_executable(
    hpx_tune_idle_effect_end_to_end_test INTERNAL_FLAGS
    SOURCES idle_effect_end_to_end.cpp
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Tools/Tuners"
  )

  add_dependencies(hpx_tune_idle_effect_end_to_end_test hpx_tune)
  target_compile_definitions(
    hpx_tune_idle_effect_end_to_end_test
    PRIVATE "HPX_TUNE_EXECUTABLE=\"$<TARGET_FILE:hpx_tune>\""
            "HPX_TUNE_TEST_DIRECTORY=\"${CMAKE_CURRENT_BINARY_DIR}\""
  )

  # alone: tests that ctest runs alongside lengthen the idle periods for real,
  # and the adaptive tuner then rightly stops spinning on many workers (part 4)
  add_hpx_unit_test("tools.tuners" hpx_tune_idle_effect_end_to_end RUN_SERIAL)
endif()
