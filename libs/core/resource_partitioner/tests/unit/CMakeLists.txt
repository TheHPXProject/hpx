# Copyright (c) 2017-2023 Hartmut Kaiser
# Copyright (c) 2026 Shivansh Singh
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    background_scheduler
    cross_pool_injection
    default_scheduler_mode
    named_pool_executor
    resource_partitioner_info
    scheduler_binding_check
    scheduler_pool_pus
    scheduler_priority_check
    scheduling_policy_wiring
    shared_pu_thread_count
    shutdown_left_bound_work
    shutdown_left_work
    shutdown_suspended_pus
    suspend_disabled
    suspend_pool
    suspend_pool_external
    suspend_runtime
    suspend_thread
    suspend_thread_external
    # suspend_thread_timed
    used_pus
    worker_thread_num_pools
)

set(background_scheduler_PARAMETERS THREADS_PER_LOCALITY 2)

set(cross_pool_injection_PARAMETERS THREADS_PER_LOCALITY -1 TIMEOUT 300)
set(default_scheduler_mode_PARAMETERS THREADS_PER_LOCALITY 2)
set(scheduler_binding_check_PARAMETERS THREADS_PER_LOCALITY -1)

set(named_pool_executor_PARAMETERS THREADS_PER_LOCALITY 4)
set(resource_partitioner_info_PARAMETERS THREADS_PER_LOCALITY 4)
set(used_pus_PARAMETERS THREADS_PER_LOCALITY 4 RUN_SERIAL)

set(scheduler_pool_pus_PARAMETERS THREADS_PER_LOCALITY -1)
set(scheduler_priority_check_PARAMETERS THREADS_PER_LOCALITY -1)
# passes its own number of threads to hpx::local::init
set(shared_pu_thread_count_PARAMETERS THREADS_PER_LOCALITY 1)
# the default pool and three workers of the pool "work"
set(shutdown_left_bound_work_PARAMETERS THREADS_PER_LOCALITY 4)
# the default pool and two workers of the pool "work"
set(shutdown_left_work_PARAMETERS THREADS_PER_LOCALITY 3)
set(shutdown_suspended_pus_PARAMETERS THREADS_PER_LOCALITY 4)
# the default pool (offset 0) and the other workers in the pool "custom"
set(worker_thread_num_pools_PARAMETERS THREADS_PER_LOCALITY 2)

# The simulated topology requires CORE objects and unshifted core indices.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
   AND NOT HPX_TOPOLOGY_WITH_ADDITIONAL_HWLOC_TESTING
   AND NOT HPX_PLATFORM_UC STREQUAL "XEONPHI"
)
  list(APPEND tests unequal_cores_used_pus)
endif()

if(CMAKE_SYSTEM_NAME MATCHES "Linux")
  set(additional_parameters "--hpx:ini=hpx.stacks.use_guard_pages=0")
endif()

set(suspend_disabled_PARAMETERS THREADS_PER_LOCALITY 4 ${additional_parameters})
set(suspend_pool_PARAMETERS THREADS_PER_LOCALITY 4 ${additional_parameters})
set(suspend_pool_external_PARAMETERS THREADS_PER_LOCALITY 4
                                     ${additional_parameters}
)
set(suspend_runtime_PARAMETERS THREADS_PER_LOCALITY 4 ${additional_parameters})
set(suspend_thread_PARAMETERS THREADS_PER_LOCALITY 4 ${additional_parameters})
set(suspend_thread_external_PARAMETERS THREADS_PER_LOCALITY 4
                                       ${additional_parameters}
)
set(suspend_thread_timed_PARAMETERS THREADS_PER_LOCALITY 4
                                    ${additional_parameters}
)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/ResourcePartitioner/"
  )

  add_hpx_unit_test(
    "modules.resource_partitioner" ${test} ${${test}_PARAMETERS}
  )

endforeach()

if(TEST tests.unit.modules.resource_partitioner.unequal_cores_used_pus)
  set_tests_properties(
    tests.unit.modules.resource_partitioner.unequal_cores_used_pus
    PROPERTIES
      ENVIRONMENT
      "HWLOC_XMLFILE=${PROJECT_SOURCE_DIR}/libs/core/affinity/tests/unit/numa_balanced_unequal_cores.xml"
  )
endif()
