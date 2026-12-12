# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    symbol_name_registration
    discover_and_join
    discover_peers
    dispatch_api
    failure_detection
    failure_detection_join
    fan_out_join
    fenced_dispatch
    finalize_with_pending_sweep
    query_publish
    registry_evict_fenced
    registry_join
    registry_mirroring
    registry_snapshot
)

set(discover_and_join_PARAMETERS LOCALITIES 2)
set(discover_and_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(discover_peers_PARAMETERS LOCALITIES 2)
set(discover_peers_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(failure_detection_PARAMETERS LOCALITIES 2)
set(failure_detection_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(failure_detection_join_PARAMETERS LOCALITIES 2)
set(failure_detection_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(fan_out_join_PARAMETERS LOCALITIES 2)
set(fan_out_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(fenced_dispatch_PARAMETERS LOCALITIES 2)

set(finalize_with_pending_sweep_PARAMETERS LOCALITIES 2)

set(registry_mirroring_PARAMETERS LOCALITIES 2)
set(registry_mirroring_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

foreach(test ${tests})
  set(sources ${test}.cpp)

  # add executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  add_hpx_unit_test(
    "components.supervision_dispatch" ${test} ${${test}_PARAMETERS}
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      ${test}_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endforeach()

if(NOT HPX_WITH_CXX26_REFLECTION)
  add_hpx_executable(
    register_fenced_action_test INTERNAL_FLAGS
    SOURCES register_fenced_action.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  add_hpx_unit_test(
    "components.supervision_dispatch" register_fenced_action LOCALITIES 2
  )

  add_hpx_executable(
    fenced_receiver_worker_test INTERNAL_FLAGS
    SOURCES fenced_receiver_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  add_hpx_executable(
    fenced_receiver_coordinator_test INTERNAL_FLAGS
    SOURCES fenced_receiver_coordinator.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  add_test(
    NAME tests.unit.components.supervision_dispatch.fenced_receiver
    COMMAND
      bash -c
      "$<TARGET_FILE:fenced_receiver_coordinator_test> --hpx:localities=2 --hpx:hpx=127.0.0.1:7930 --hpx:agas=127.0.0.1:7930 & coord_pid=$!; sleep 0.5; $<TARGET_FILE:fenced_receiver_worker_test> --hpx:localities=2 --hpx:worker --hpx:hpx=127.0.0.1:7931 --hpx:agas=127.0.0.1:7930; worker_rc=$?; wait $coord_pid; coord_rc=$?; test $coord_rc -eq 0 -a $worker_rc -eq 0"
  )

  add_dependencies(
    tests.unit.components.supervision_dispatch fenced_receiver_worker_test
    fenced_receiver_coordinator_test
  )
endif()
