# Copyright (c) 2026 Janay Bhanushali
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(fuzzers input_archive)

foreach(fuzzer ${fuzzers})
  set(sources ${fuzzer}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${fuzzer}_fuzzer INTERNAL_FLAGS
    SOURCES ${sources}
    NOLIBS
    DEPENDENCIES hpx_core
    FOLDER "Tests/Fuzz/Modules/Core/Serialization"
  )
  target_compile_definitions(
    ${fuzzer}_fuzzer PRIVATE -DHPX_MODULE_STATIC_LINKING
  )
  target_compile_options(${fuzzer}_fuzzer PRIVATE -fsanitize=fuzzer)
  target_link_options(${fuzzer}_fuzzer PRIVATE -fsanitize=fuzzer)

  set(test_name tests.fuzz.modules.serialization.${fuzzer})
  add_hpx_pseudo_target(${test_name})
  add_hpx_pseudo_dependencies(tests.fuzz.modules.serialization ${test_name})
  add_hpx_pseudo_dependencies(${test_name} ${fuzzer}_fuzzer)

  # runs the seeds once; fuzzing for longer is done by hand
  add_test(NAME ${test_name}
           COMMAND ${fuzzer}_fuzzer -runs=0
                   ${CMAKE_CURRENT_SOURCE_DIR}/corpus/${fuzzer}
  )
endforeach()
