# Copyright (c) 2020-2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    concurrent_exit_callbacks
    deadlock_detection_event_waits
    numa_sensitive
    pool_timer
    report_error_stop
    shutdown_functions
    thread_mapper
    termination_detection
    termination_detection_priority
    thread_pool_sampler
    thread_pool_sampler_bad_interval
    thread_pool_sampler_start_stop
    thread_pool_sampler_suspend
)

set(pool_timer_PARAMETERS THREADS_PER_LOCALITY 4 TIMEOUT 60 ARGS
                          --hpx:ini=hpx.threadpools.timer_pool_size=1
)
set(concurrent_exit_callbacks_PARAMETERS THREADS_PER_LOCALITY 4 TIMEOUT 60)
set(thread_pool_sampler_PARAMETERS THREADS_PER_LOCALITY 4)
set(thread_pool_sampler_bad_interval_PARAMETERS THREADS_PER_LOCALITY 4)
set(thread_pool_sampler_start_stop_PARAMETERS THREADS_PER_LOCALITY 4)
set(thread_pool_sampler_suspend_PARAMETERS THREADS_PER_LOCALITY 4)
set(thread_mapper_PARAMETERS THREADS_PER_LOCALITY 4)
set(termination_detection_PARAMETERS THREADS_PER_LOCALITY 4)
set(termination_detection_priority_PARAMETERS THREADS_PER_LOCALITY 1)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/RuntimeLocal"
  )

  add_hpx_unit_test("modules.runtime_local" ${test} ${${test}_PARAMETERS})

endforeach()

add_hpx_unit_test(
  "modules.runtime_local" numa_sensitive_disabled
  EXECUTABLE numa_sensitive
  PSEUDO_DEPS_NAME numa_sensitive
  ARGS --hpx:numa-sensitive=0
)
add_hpx_unit_test(
  "modules.runtime_local" numa_sensitive_bind_none
  EXECUTABLE numa_sensitive
  PSEUDO_DEPS_NAME numa_sensitive
  ARGS --hpx:bind=none
)
add_hpx_unit_test(
  "modules.runtime_local" numa_sensitive_implicit
  EXECUTABLE numa_sensitive
  PSEUDO_DEPS_NAME numa_sensitive
  ARGS --hpx:numa-sensitive
)
add_hpx_unit_test(
  "modules.runtime_local" numa_sensitive_enabled
  EXECUTABLE numa_sensitive
  PSEUDO_DEPS_NAME numa_sensitive
  ARGS --hpx:numa-sensitive=1
)
add_hpx_unit_test(
  "modules.runtime_local" numa_sensitive_strict
  EXECUTABLE numa_sensitive
  PSEUDO_DEPS_NAME numa_sensitive
  ARGS --hpx:numa-sensitive=2
)
