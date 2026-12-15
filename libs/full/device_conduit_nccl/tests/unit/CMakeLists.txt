# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests device_memory launch_order stall)

set(device_memory_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 4 RUN_SERIAL)
set(launch_order_PARAMETERS LOCALITIES 4 THREADS_PER_LOCALITY 4 RUN_SERIAL)
set(stall_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 4 RUN_SERIAL)

# the kernel keeping the GPUs busy during the exchanges
set(launch_order_CUDA_SOURCE launch_order_kernels)

foreach(test ${tests})
  set(sources ${test}.cpp)
  foreach(src ${${test}_CUDA_SOURCE})
    list(APPEND sources ${src}.cu)
  endforeach()

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/DeviceConduitNCCL"
  )

  # the CUDA (or HIP) runtime for the device memory of the test
  target_link_libraries(${test}_test PRIVATE HPX::nccl)

  add_hpx_unit_test("modules.device_conduit_nccl" ${test} ${${test}_PARAMETERS})
endforeach()
