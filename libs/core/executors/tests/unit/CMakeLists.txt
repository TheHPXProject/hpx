# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    annotating_executor
    annotation_property
    async_scope
    bulk_completion
    bulk_execute_dependent
    bulk_completion_scheduler
    bulk_scheduler_context
    bulk_scheduler_safety
    created_executor
    execution_policy_mappings
    executor_scheduler
    executor_algorithm_bulk
    explicit_scheduler_executor
    fork_join_executor
    fork_join_executor_from
    fork_join_executor_pools
    fork_join_executor_single_task
    limiting_executor
    parallel_executor
    parallel_executor_parameters
    parallel_executor_scheduler
    parallel_fork_executor
    parallel_policy_executor
    parallel_scheduler
    parallel_scheduler_named_pool
    policy_traits
    polymorphic_executor
    scheduler_executor
    sequenced_executor
    service_executors
    shared_parallel_executor
    shared_suspending_fork_join_executor
    slot_domains
    standalone_thread_pool_executor
    suspending_fork_join_executor
    suspending_fork_join_executor_interruption
    suspending_fork_join_executor_shutdown
    task_scheduler
    thread_pool_scheduler
)

if(HPX_WITH_CXX17_STD_EXECUTION_POLICES)
  set(tests ${tests} std_execution_policies)
endif()

if(HPX_WITH_CXX20_COROUTINES)
  set(tests ${tests} coroutine_task)
endif()

if(HPX_LIKWID_WITH_LIKWID)
  set(tests ${tests} likwid_executor)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  set(${test}_PARAMETERS THREADS_PER_LOCALITY 4)
  if(test STREQUAL "limiting_executor")
    list(APPEND limiting_executor_PARAMETERS TIMEOUT 45)
  endif()

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Core/Executors")

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  target_link_libraries(${test}_test PRIVATE hpx_executors_test_utilities)

  add_hpx_unit_test("modules.executors" ${test} ${${test}_PARAMETERS})

endforeach()

# the graphs of dependent jobs count their levels from 8 threads on
add_hpx_unit_test(
  "modules.executors" bulk_execute_dependent_8
  EXECUTABLE bulk_execute_dependent
  PSEUDO_DEPS_NAME bulk_execute_dependent
  THREADS_PER_LOCALITY 8
)

# fork_join_executor on a thread pool that doesn't start at worker thread 0
add_hpx_unit_test(
  "modules.executors" fork_join_executor_pools_offset
  EXECUTABLE fork_join_executor_pools
  PSEUDO_DEPS_NAME fork_join_executor_pools
  THREADS_PER_LOCALITY 4
  ARGS --pool-offset
)

if(HPX_WITH_CXX_MODULES AND (CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
  # Clang (last tested version is v23.1.6) crashes compiling the following tests
  # when C++ module support is enabled.
  set(failing_clang_tests parallel_scheduler)
  if(HPX_WITH_CXX20_COROUTINES)
    list(APPEND failing_clang_tests coroutine_task)
  endif()
  foreach(test ${failing_clang_tests})
    target_compile_definitions(
      ${test}_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endforeach()
endif()
