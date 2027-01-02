# Copyright (c) 2007-2018 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    all_counters
    arithmetics_counters
    coroutine_stack_counters
    counter_raw_values
    path_elements
    pool_thread_counter_index
    print_counters_jsonl
    reinit_counters
    scheduler_tuning_counters
    scheduler_tuning_settings_pools
    stack_counters
    statistics_parameters
    statistics_reset
)

# a pool with the tuned scheduler and one with another scheduler
set(scheduler_tuning_counters_PARAMETERS THREADS_PER_LOCALITY 2)
set(scheduler_tuning_settings_pools_PARAMETERS THREADS_PER_LOCALITY 2)
# two pools with one worker each
set(pool_thread_counter_index_PARAMETERS THREADS_PER_LOCALITY 2)

# one worker, so that all tasks share a queue and its cache
set(stack_counters_PARAMETERS THREADS_PER_LOCALITY 1)
# one worker, so that the threads run one after the other on it and its thread
# objects are reused
set(coroutine_stack_counters_PARAMETERS THREADS_PER_LOCALITY 1)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/PerformanceCounters/"
  )

  add_hpx_unit_test(
    "modules.performance_counters" ${test} ${${test}_PARAMETERS}
  )

endforeach()

# the same checks with the other schedulers that count (the default is
# local-priority-tuned-fifo)
add_hpx_unit_test(
  "modules.performance_counters" stack_counters_local
  EXECUTABLE stack_counters
  PSEUDO_DEPS_NAME stack_counters ${stack_counters_PARAMETERS}
  ARGS --scheduler=local
)

if(HPX_WITH_WORK_REQUESTING_SCHEDULERS)
  add_hpx_unit_test(
    "modules.performance_counters" stack_counters_workrequesting
    EXECUTABLE stack_counters
    PSEUDO_DEPS_NAME stack_counters ${stack_counters_PARAMETERS}
    ARGS --scheduler=workrequesting
  )
endif()
