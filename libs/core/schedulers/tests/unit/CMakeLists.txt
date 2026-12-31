# Copyright (c) 2011 Bryce Adelstein-Lelbach
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    adaptive_spin_tuner
    idle_round_limit
    idle_tuning_table
    local_queue_stealing_mode
    lockfree_fifo_double_backend
    min_tasks_to_steal_staged
    numa_hint_schedulers
    numa_stealing_domains
    polling_rule_tuner
    polling_workers_tuning
    queue_length_all_threads
    run_now_placement
    schedule_last
    schedule_hint_none_stale_queue_6978
    scheduler_mode_overrides
    scheduler_tuning
    scheduler_tuning_update
    shared_priority_queue_external_cleanup
    shared_priority_queue_thread_creation
    steal_pending_early
    steal_staged_early
    thread_queue_get_next_threads
    thread_queue_parameters
    tuner_driver
    wake_by_task_size
)

if(HPX_WITH_WORK_REQUESTING_SCHEDULERS)
  list(
    APPEND
    tests
    workrequesting_has_work_for
    workrequesting_numa
    workrequesting_numa_hint
    workrequesting_pending_boost
    workrequesting_random_victim
    workrequesting_run_as_child
    workrequesting_steal
    workrequesting_scheduler_mode
    workrequesting_staged_stealing
    workrequesting_suspend_resume
    workrequesting_tuned
  )
  set(workrequesting_has_work_for_PARAMETERS THREADS_PER_LOCALITY 1)
  set(workrequesting_staged_stealing_PARAMETERS THREADS_PER_LOCALITY 4)
  set(workrequesting_tuned_PARAMETERS THREADS_PER_LOCALITY 4)
  set(workrequesting_pending_boost_PARAMETERS THREADS_PER_LOCALITY 1)
endif()

set(workrequesting_numa_hint_PARAMETERS THREADS_PER_LOCALITY 4)

set(local_queue_stealing_mode_PARAMETERS THREADS_PER_LOCALITY 1)
set(min_tasks_to_steal_staged_PARAMETERS THREADS_PER_LOCALITY 4)
set(numa_hint_schedulers_PARAMETERS THREADS_PER_LOCALITY 4)
set(queue_length_all_threads_PARAMETERS THREADS_PER_LOCALITY 1)
set(idle_tuning_table_PARAMETERS THREADS_PER_LOCALITY 2)

# with a single worker the task's last reference is dropped by the external
# thread, see the test
set(shared_priority_queue_external_cleanup_PARAMETERS THREADS_PER_LOCALITY 1)
set(shared_priority_queue_thread_creation_PARAMETERS THREADS_PER_LOCALITY 2)

set(run_now_placement_PARAMETERS THREADS_PER_LOCALITY 2)
set(steal_staged_early_PARAMETERS THREADS_PER_LOCALITY 4)
set(steal_pending_early_PARAMETERS THREADS_PER_LOCALITY 4)
set(wake_by_task_size_PARAMETERS THREADS_PER_LOCALITY 4)
# 4 workers (the test also sets hpx.os_threads itself)
set(tuner_driver_PARAMETERS THREADS_PER_LOCALITY 4)
# the stop of a suspended pool needs a second pool, see the test
set(scheduler_tuning_update_PARAMETERS THREADS_PER_LOCALITY 2)
# the tests expect four workers
set(polling_workers_tuning_PARAMETERS THREADS_PER_LOCALITY 4)
set(polling_rule_tuner_PARAMETERS THREADS_PER_LOCALITY 4)

# ##############################################################################
foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS} ${${test}_LIBRARIES}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/Schedulers"
  )

  add_hpx_unit_test("modules.schedulers" ${test} ${${test}_PARAMETERS})
endforeach()

add_hpx_unit_test(
  "modules.schedulers" shared_priority_queue_thread_creation_shared_queue
  EXECUTABLE shared_priority_queue_thread_creation
  PSEUDO_DEPS_NAME shared_priority_queue_thread_creation
  THREADS_PER_LOCALITY 2
  ARGS --shared-normal-queue --hpx:ini=hpx.thread_queue.cached_threads_count=8
)

add_hpx_unit_test(
  "modules.schedulers" shared_priority_queue_thread_creation_shared_high_queue
  EXECUTABLE shared_priority_queue_thread_creation
  PSEUDO_DEPS_NAME shared_priority_queue_thread_creation
  THREADS_PER_LOCALITY 2
  ARGS --shared-high-queue --hpx:ini=hpx.thread_queue.cached_threads_count=8
)

add_hpx_unit_test(
  "modules.schedulers" run_now_placement_tuned
  EXECUTABLE run_now_placement
  PSEUDO_DEPS_NAME run_now_placement
  THREADS_PER_LOCALITY 2
  ARGS --scheduler=tuned
)

# with no thread cache the normal priority threads keep round-robin placement
add_hpx_unit_test(
  "modules.schedulers" run_now_placement_no_cache
  EXECUTABLE run_now_placement
  PSEUDO_DEPS_NAME run_now_placement
  THREADS_PER_LOCALITY 2
  ARGS --hpx:ini=hpx.thread_queue.cached_threads_count=0
)

# with a single worker nobody else could convert the staged tasks
add_hpx_unit_test(
  "modules.schedulers" min_tasks_to_steal_staged_single_worker
  EXECUTABLE min_tasks_to_steal_staged
  PSEUDO_DEPS_NAME min_tasks_to_steal_staged
  THREADS_PER_LOCALITY 1
)

# the work-requesting scheduler sends tasks to the workers requesting them, it
# has to honor the minimum as well (--scheduler is used instead of --hpx:queuing
# to avoid conflicts with HPX_WITH_TESTS_COMMAND_LINE)
if(HPX_WITH_WORK_REQUESTING_SCHEDULERS)
  add_hpx_unit_test(
    "modules.schedulers" min_tasks_to_steal_staged_workrequesting
    EXECUTABLE min_tasks_to_steal_staged
    PSEUDO_DEPS_NAME min_tasks_to_steal_staged
    THREADS_PER_LOCALITY 4
    ARGS --scheduler=workrequesting
  )
endif()

# One busy worker and one yielding worker, with no idle thief (#8837).
add_hpx_unit_test(
  "modules.schedulers" steal_staged_early_yield
  EXECUTABLE steal_staged_early
  PSEUDO_DEPS_NAME steal_staged_early
  THREADS_PER_LOCALITY 2
)

# the same tests in fast idle mode
add_hpx_unit_test(
  "modules.schedulers" steal_staged_early_fast_idle
  EXECUTABLE steal_staged_early
  PSEUDO_DEPS_NAME steal_staged_early
  THREADS_PER_LOCALITY 4
  ARGS --mode=fast-idle
)
add_hpx_unit_test(
  "modules.schedulers" steal_pending_early_fast_idle
  EXECUTABLE steal_pending_early
  PSEUDO_DEPS_NAME steal_pending_early
  THREADS_PER_LOCALITY 4
  ARGS --mode=fast-idle
)

if(HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF)
  # without spinning idle workers
  add_hpx_unit_test(
    "modules.schedulers" wake_by_task_size_no_spin
    EXECUTABLE wake_by_task_size
    PSEUDO_DEPS_NAME wake_by_task_size
    THREADS_PER_LOCALITY 4
    ARGS --hpx:ini=hpx.min_idle_backoff_time=0
  )
endif()
