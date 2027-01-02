# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests assigned_cores dijkstra_termination_forwarding
          shutdown_function_registers
)

# get_plugin_factory looks up the plugins of a plugin library of its own, of a
# kind whose factory base class lives in another library, as an application
# would define one. A plugin library is loaded dynamically.
if(NOT HPX_WITH_STATIC_LINKING)
  set(tests ${tests} get_plugin_factory)

  add_hpx_library(
    get_plugin_factory_test_base INTERNAL_FLAGS
    SOURCES get_plugin_factory_test_base.cpp
    HEADERS get_plugin_factory_test_base.hpp
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/RuntimeDistribtued"
  )

  target_compile_definitions(
    get_plugin_factory_test_base
    PRIVATE HPX_GET_PLUGIN_FACTORY_TEST_BASE_EXPORTS
  )

  # The runtime looks for plugins in lib/hpx, where a plugin library that is
  # excluded from all doesn't go by default
  add_hpx_library(
    get_plugin_factory_test_plugin INTERNAL_FLAGS PLUGIN
    SOURCES get_plugin_factory_test_plugin.cpp
    DEPENDENCIES get_plugin_factory_test_base
    OUTPUT_SUFFIX hpx
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/RuntimeDistribtued"
  )

  set(get_plugin_factory_FLAGS DEPENDENCIES get_plugin_factory_test_base)
endif()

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

# A locality gets the cores of one that is gone: launches itself as connecting
# localities
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} released_cores)
  set(released_cores_FLAGS DEPENDENCIES process_component)
  # Force use of the TCP parcelport
  set(released_cores_PARAMETERS
      THREADS_PER_LOCALITY
      1
      RUN_SERIAL
      TIMEOUT
      300
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
endif()

# A locality that connects late repeats its registration if the answer to it was
# lost. The test launches itself as connecting localities
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} lost_registration_answer)
  set(lost_registration_answer_FLAGS DEPENDENCIES process_component)
  # Force use of the TCP parcelport
  set(lost_registration_answer_PARAMETERS
      THREADS_PER_LOCALITY
      2
      RUN_SERIAL
      TIMEOUT
      300
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
endif()

# A request of a locality other than the root locality to abort the suspended
# threads is ignored
if(HPX_WITH_NETWORKING)
  set(tests ${tests} abort_request_from_other_locality)
  set(abort_request_from_other_locality_PARAMETERS LOCALITIES 2
                                                   THREADS_PER_LOCALITY 2
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/RuntimeDistribtued"
  )

  add_hpx_unit_test("modules.runtime_distributed" ${test} ${${test}_PARAMETERS})

  # the plugin library is loaded at run time, not linked
  if(test STREQUAL "get_plugin_factory")
    add_dependencies(${test}_test get_plugin_factory_test_plugin)
  endif()

endforeach()
