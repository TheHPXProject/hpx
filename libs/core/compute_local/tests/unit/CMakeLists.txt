# Copyright (c) 2019 John Biddiscombe
# Copyright (c) 2016-2022 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests block_allocator block_fork_join_executor numa_allocator vector_copy
          vector_resize
)

# NB. threads = -2 = threads = 'cores' NB. threads = -1 = threads = 'all'
set(numa_allocator_PARAMETERS
    THREADS_PER_LOCALITY
    -2
    ARGS
    --size=128
    --nb=512
    --tiles-per-domain=2
    --col-proc=1
    --row-proc=1
)

set(block_allocator_CONFIG_FLAGS SCAN_FOR_MODULES On)
set(block_fork_join_executor_CONFIG_FLAGS SCAN_FOR_MODULES On)
set(numa_allocator_CONFIG_FLAGS SCAN_FOR_MODULES Off)
set(vector_copy_CONFIG_FLAGS SCAN_FOR_MODULES On)
set(vector_resize_CONFIG_FLAGS SCAN_FOR_MODULES On)

set(_hpx_prev_scan "${CMAKE_CXX_SCAN_FOR_MODULES}")
if(HPX_WITH_CXX_MODULES)
  set(CMAKE_CXX_SCAN_FOR_MODULES Off)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add test executable
  hpx_debug("${test}_CONFIG_FLAGS: ${${test}_CONFIG_FLAGS}")
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX} ${${test}_CONFIG_FLAGS}
    FOLDER "Tests/Unit/Modules/Core/ComputeLocal"
  )

  target_include_directories(${test}_test SYSTEM PRIVATE ${CUDA_INCLUDE_DIRS})
  add_hpx_unit_test("modules.compute_local" ${test} ${${test}_PARAMETERS})

endforeach()

set(CMAKE_CXX_SCAN_FOR_MODULES "${_hpx_prev_scan}")
