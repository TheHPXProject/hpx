# Copyright (c) 2011 Bryce Adelstein-Lelbach
# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    execution_agent
    polling_functions
    polling_role
    scoped_annotation_description
    scheduling_policy_idle_step
    set_thread_affinity
    set_thread_state_timed_self
    sized_function
    stack_size_launch
    stack_sized_function
    suspension_timeout
    task_size_annotations
    task_size_hint
    thread_description_address
    thread_description_concurrent
    thread_exit_callbacks
    thread_data_is_background
    thread_tsan_fibers_one_worker
    thread_tsan_fibers_several_workers
    timed_function
    underlying_function
    with_annotations
    yield_while_abort
)

if(HPX_WITH_TRACY)
  set(tests ${tests} task_sampling)
endif()

if(HPX_WITH_THREAD_BACKTRACE_ON_SUSPENSION)
  set(tests ${tests} suspended_thread_backtrace)
endif()

if(HPX_WITH_THREAD_IDLE_RATES)
  set(tests ${tests} idle_rate_tracker)
endif()

set(thread_description_concurrent_PARAMETERS THREADS_PER_LOCALITY 4)

# the ThreadSanitizer fiber checks: the first runs every HPX thread on the same
# worker thread, the second lets them migrate between four of them (the
# ThreadSanitizer CI job caps every test at two threads with
# HPX_WITH_TESTS_MAX_THREADS_PER_LOCALITY, which clamps this value)
set(thread_tsan_fibers_one_worker_PARAMETERS THREADS_PER_LOCALITY 1)
set(thread_tsan_fibers_several_workers_PARAMETERS THREADS_PER_LOCALITY 4)

foreach(test ${tests})
  set(sources ${test}.cpp)

  if(test MATCHES "^thread_tsan_fibers")
    set(sources ${sources} thread_tsan_fibers_checks.hpp)
  endif()

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/ThreadingBase"
  )

  add_hpx_unit_test("modules.threading_base" ${test} ${${test}_PARAMETERS})
endforeach()

# A race between two HPX threads has to be reported under ThreadSanitizer, so
# this test passes only when that report is there (see #8499); without
# ThreadSanitizer it returns without finding anything.
if(HPX_WITH_SANITIZERS AND CMAKE_CXX_FLAGS MATCHES "-fsanitize=thread")
  set(sources thread_tsan_race_negative.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    thread_tsan_race_negative_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/ThreadingBase"
  )

  add_hpx_unit_test(
    "modules.threading_base" thread_tsan_race_negative THREADS_PER_LOCALITY 2
  )
  # The test passes only when the report names the racy access in this file.
  # WILL_FAIL would accept any non-zero exit code, and with halt_on_error=1 a
  # report from somewhere else (the scheduler paths behind #8499) ends the
  # process before the accesses below, which would make the test pass without
  # ever having detected the race it is written for. The pattern matches the
  # summary line of the report together with the source file and the line of the
  # access. Matching the executable name would not do: every report of this test
  # carries it in its frames, so a report from the scheduler would satisfy it.
  # GCC prints "file.cpp:33" in the summary line and Clang "file.cpp:33:9", so
  # the column is not part of the pattern.
  set_tests_properties(
    tests.unit.modules.threading_base.thread_tsan_race_negative
    PROPERTIES
      PASS_REGULAR_EXPRESSION
      "SUMMARY: ThreadSanitizer: data race .*thread_tsan_race_negative\\.cpp:[0-9]+"
  )
endif()

# two different annotations on one type have to be rejected, which needs a
# compiler that supports annotations
if(HPX_WITH_COMPILE_ONLY_TESTS
   AND HPX_WITH_FAIL_COMPILE_TESTS
   AND HPX_WITH_CXX26_REFLECTION
   AND HPX_WITH_CXX26_REFLECTION_ANNOTATIONS
)
  set(sources fail_task_size_annotations.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_unit_compile_test(
    "modules.threading_base" fail_task_size_annotations
    SOURCES ${sources}
    FAILURE_EXPECTED
    FOLDER "Tests/Unit/Modules/Core/ThreadingBase/CompileOnly"
  )
endif()
