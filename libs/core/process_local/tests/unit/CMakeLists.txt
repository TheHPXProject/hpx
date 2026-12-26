# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    bind_std_streams
    deprecated_child
    deprecated_child_headers
    on_host
    process_group
    set_args_quoting
    wait_for_exit_for
)

# what a failed launch leaves behind on POSIX systems (file descriptors, the
# child process)
if(NOT WIN32)
  list(APPEND tests failed_launch)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND tests pidfd_launch)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL NOLIBS
    DEPENDENCIES hpx_core
    FOLDER "Tests/Unit/Modules/Core/ProcessLocal"
  )

  add_hpx_unit_test("modules.process_local" ${test})
endforeach()
