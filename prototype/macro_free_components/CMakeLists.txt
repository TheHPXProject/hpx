# Copyright (c) 2026 Adhithya Ragavan
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Standalone prototype. Build it against an existing HPX build tree by passing
# -DHPX_DIR=<hpx-build>/lib/cmake/HPX to cmake.

cmake_minimum_required(VERSION 3.22)
project(macro_free_components CXX)

find_package(HPX REQUIRED)

add_executable(macro_free_component_test main.cpp)
target_link_libraries(macro_free_component_test PRIVATE HPX::hpx HPX::wrap_main)

# Baseline: a plain component without HPX_REGISTER_COMPONENT. Passes when
# hpx::new_ fails, which shows what the prototype has to provide.
add_executable(baseline_test baseline.cpp)
target_link_libraries(baseline_test PRIVATE HPX::hpx HPX::wrap_main)

# A component defined in a shared library and used from the executable too, once
# with default symbol visibility (HPX's default on macOS and with clang) and
# once with hidden visibility (HPX's default with gcc on Linux).
foreach(visibility default hidden)
  add_library(shared_counter_${visibility} SHARED shared_counter.cpp)
  target_link_libraries(shared_counter_${visibility} PUBLIC HPX::hpx)

  add_executable(shared_component_${visibility}_test shared_main.cpp)
  target_link_libraries(
    shared_component_${visibility}_test PRIVATE shared_counter_${visibility}
                                                HPX::wrap_main
  )

  set_target_properties(
    shared_counter_${visibility} shared_component_${visibility}_test
    PROPERTIES CXX_VISIBILITY_PRESET ${visibility}
               VISIBILITY_INLINES_HIDDEN $<STREQUAL:${visibility},hidden>
  )
endforeach()

# Control: the same shared library test using HPX_REGISTER_COMPONENT.
foreach(visibility default hidden)
  add_library(macro_counter_${visibility} SHARED shared_counter.cpp)
  target_link_libraries(macro_counter_${visibility} PUBLIC HPX::hpx)
  target_compile_definitions(
    macro_counter_${visibility} PUBLIC USE_REGISTRATION_MACRO
  )

  add_executable(macro_component_${visibility}_test shared_main.cpp)
  target_link_libraries(
    macro_component_${visibility}_test PRIVATE macro_counter_${visibility}
                                               HPX::wrap_main
  )

  set_target_properties(
    macro_counter_${visibility} macro_component_${visibility}_test
    PROPERTIES CXX_VISIBILITY_PRESET ${visibility}
               VISIBILITY_INLINES_HIDDEN $<STREQUAL:${visibility},hidden>
  )
endforeach()
