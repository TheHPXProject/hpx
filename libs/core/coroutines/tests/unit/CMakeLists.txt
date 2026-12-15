# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests coroutine_stack_recycling coroutine_tsan_fibers thread_id_type)

# Checks the mmap'd stacks of posix_utility.hpp and their guard page against
# /proc/self/maps, which exist only on Linux.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
   AND HPX_WITH_THREAD_STACK_MMAP
   AND HPX_WITH_THREAD_GUARD_PAGE
)
  list(APPEND tests coroutine_stack_page_size)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL NOLIBS
    DEPENDENCIES hpx_core
    FOLDER "Tests/Unit/Modules/Core/Coroutines"
  )

  add_hpx_unit_test("modules.coroutines" ${test} ${${test}_PARAMETERS})
  target_compile_definitions(${test}_test PRIVATE -DHPX_MODULE_STATIC_LINKING)
endforeach()
