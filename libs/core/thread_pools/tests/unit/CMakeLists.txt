# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    bound_thread_yield
    create_background_thread
    fast_idle_cap
    polling_role_handover
    reset_counters_concurrently
    scheduler_utilization
    scheduling_counters_concurrent_reads
    stack_release_when_idle
    stop_background_thread
    thread_pool_startup
)

if(HPX_WITH_NETWORKING)
  set(tests ${tests} idle_background_work)
endif()

if(HPX_WITH_THREAD_IDLE_RATES)
  set(tests ${tests} idle_rate_no_data)
endif()

if(HPX_WITH_THREAD_IDLE_RATES AND HPX_WITH_THREAD_CREATION_AND_CLEANUP_RATES)
  set(tests ${tests} creation_cleanup_idle_rate_reset)
endif()

set(bound_thread_yield_PARAMETERS THREADS_PER_LOCALITY 4)
set(polling_role_handover_PARAMETERS THREADS_PER_LOCALITY 4)
set(reset_counters_concurrently_PARAMETERS THREADS_PER_LOCALITY 4)
set(thread_pool_startup_PARAMETERS TIMEOUT 30)

# needs a second worker to create a background thread for
set(create_background_thread_PARAMETERS THREADS_PER_LOCALITY 2)

# two workers: the dirty stacks end up in the queues of more than one worker
set(stack_release_when_idle_PARAMETERS THREADS_PER_LOCALITY 2)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/ThreadPools"
  )

  add_hpx_unit_test("modules.thread_pools" ${test} ${${test}_PARAMETERS})
endforeach()

set_tests_properties(
  tests.unit.modules.thread_pools.thread_pool_startup
  PROPERTIES SKIP_REGULAR_EXPRESSION
             "thread_pool_startup requires four available PUs"
)

# hpx.stacks.unbind_on_reset=3 with the schedulers that release dirty stacks
# when idle; the default run above uses local-priority-fifo (or the scheduler of
# HPX_WITH_TESTS_COMMAND_LINE)
set(stack_release_when_idle_schedulers local shared-priority)
if(HPX_WITH_WORK_REQUESTING_SCHEDULERS)
  list(APPEND stack_release_when_idle_schedulers local-workrequesting-fifo)
endif()

# the leading '!' makes the variant's scheduler win over a --hpx:queuing given
# with HPX_WITH_TESTS_COMMAND_LINE
foreach(scheduler ${stack_release_when_idle_schedulers})
  add_hpx_unit_test(
    "modules.thread_pools" stack_release_when_idle_${scheduler}
    EXECUTABLE stack_release_when_idle
    PSEUDO_DEPS_NAME stack_release_when_idle
    THREADS_PER_LOCALITY 2
    ARGS --hpx:queuing=!${scheduler}
  )
endforeach()
