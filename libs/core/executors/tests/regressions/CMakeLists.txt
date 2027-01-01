# Copyright (c) 2021 ETH Zurich
# Copyright (c) 2022-2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    bulk_execution_8403
    bulk_then_execute_3182
    bulk_sync_wait
    fork_from_other_context
    fork_join_with_result
    future_then_async_executor
    hierarchical_spawning_7887
    hierarchical_spawning_annotated
    hierarchical_spawning_failed_launch
    hierarchical_spawning_stacksize
    parallel_executor_1781
    pu_count_6184
    wrapping_executor
)

# The executor asks for more processing units than the pool has, which makes the
# index queue spawning wrap around the worker threads.
set(bulk_execution_8403_PARAMETERS THREADS_PER_LOCALITY 2)

# parts must be larger than the hierarchical threshold (7) for the tasks that
# capture the launch policy to be posted: the 16 elements of the test give parts
# of 8 on 2 workers, but only parts of 4 on the default 4 workers
set(hierarchical_spawning_7887_PARAMETERS THREADS_PER_LOCALITY 2)

foreach(test ${tests})
  set(sources ${test}.cpp)

  if(NOT DEFINED ${test}_PARAMETERS)
    set(${test}_PARAMETERS THREADS_PER_LOCALITY 4)
  endif()

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Core/Executors"
  )

  add_hpx_regression_test("modules.executors" ${test} ${${test}_PARAMETERS})
endforeach()

if(HPX_WITH_COMPILE_ONLY_TESTS)
  set(compile_tests)
  # stdexec can't be compiled by nvcc with MSVC as the host compiler
  if((HPX_WITH_CUDA OR HPX_WITH_HIP) AND NOT (MSVC AND CMAKE_CUDA_COMPILER_ID
                                                       STREQUAL "NVIDIA")
  )
    list(APPEND compile_tests service_executor_cuda)
    set(service_executor_cuda_CUDA ON)
  endif()

  foreach(compile_test ${compile_tests})
    if(${${compile_test}_CUDA})
      set(sources ${compile_test}.cu)
    else()
      set(sources ${compile_test}.cpp)
    endif()

    source_group("Source Files" FILES ${sources})

    add_hpx_regression_compile_test(
      "modules.executors" ${compile_test}
      SOURCES ${sources} ${${compile_test}_FLAGS}
      FOLDER "Tests/Regressions/Modules/Core/Executors/CompileOnly"
    )
  endforeach()
endif()
