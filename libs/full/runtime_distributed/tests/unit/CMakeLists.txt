# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests dijkstra_termination_forwarding get_plugin_factory
          shutdown_function_registers
)

# report_error_stop_distributed, thread_mapper_parcel_pools and
# termination_detection_invalid_setting run a single locality with networking
# enabled, which needs the TCP parcelport to bootstrap. All of them listen on
# the default port (hpx.expect_connecting_localities), so they must not run at
# the same time as each other or as other networking tests.
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} report_error_stop_distributed thread_mapper_parcel_pools
            termination_detection_invalid_setting
  )
  set(report_error_stop_distributed_PARAMETERS RUN_SERIAL)
  set(termination_detection_invalid_setting_PARAMETERS RUN_SERIAL)
  set(thread_mapper_parcel_pools_PARAMETERS THREADS_PER_LOCALITY 4 RUN_SERIAL)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/RuntimeDistribtued"
  )

  add_hpx_unit_test("modules.runtime_distributed" ${test} ${${test}_PARAMETERS})

endforeach()
