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
    finalize_refuses_observers
    finalize_with_pending_sweep
    init_rollback_after_stuck_finalize
    query_publish
    registry_evict_fenced
    registry_join
    registry_leave_shared_peer
    registry_mirroring
    registry_snapshot
)

# these tests need a second locality, which a build without networking can't run
if(HPX_WITH_NETWORKING)
  list(
    APPEND
    tests
    discovery_init_liveness
    discovery_policy
    failure_detection_blocked_observer
    failure_detection_hidden_heartbeat
    failure_detection_stuck_neighbor
    failure_detection_suspicion
    finalize_mirror_stuck_observer
    finalize_notifies_observers
    migrate_component_fenced_rejoin
    register_fenced_action
    registry_join_during_reinit
    registry_mirror_overtaken_terminal
    registry_name_repair
  )

  # several runtimes one after the other in the same process; MPI can't be
  # initialized again after it was finalized, which rules out the MPI, LCI, and
  # LCW parcelports (see multiple_init_distributed)
  list(APPEND tests multiple_runtimes)
  set(multiple_runtimes_PARAMETERS LOCALITIES 2 PARCELPORTS gasnet tcp)
  set(multiple_runtimes_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)
endif()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  list(APPEND tests failure_detection_lost_results registry_name_lost_locality)

  # add executable needed for the failure_detection_lost_results test
  add_hpx_executable(
    failure_detection_lost_results_worker INTERNAL_FLAGS
    SOURCES failure_detection_lost_results_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  # cmake-format: off
  set(failure_detection_lost_results_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 300
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(failure_detection_lost_results_FLAGS DEPENDENCIES process_component)
  # cmake-format: on

  # a parcelport's hint that it has lost a locality, uses the worker of the
  # failure_detection_lost_results test
  list(APPEND tests failure_detection_suspected)
  # cmake-format: off
  set(failure_detection_suspected_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 300
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(failure_detection_suspected_FLAGS DEPENDENCIES process_component)
  # cmake-format: on

  # uses the worker of the failure_detection_lost_results test
  # cmake-format: off
  set(registry_name_lost_locality_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 300
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(registry_name_lost_locality_FLAGS DEPENDENCIES process_component)
  # cmake-format: on

  # the worker launched by the discovery_auto_join and discovery_lost_locality
  # tests
  list(APPEND tests discovery_auto_join discovery_lost_locality)

  add_hpx_executable(
    discovery_worker INTERNAL_FLAGS
    SOURCES discovery_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  foreach(test discovery_auto_join discovery_lost_locality)
    # cmake-format: off
    set(${test}_PARAMETERS
        RUN_SERIAL
        THREADS_PER_LOCALITY 4
        TIMEOUT 300
        --launch=$<TARGET_FILE:discovery_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(${test}_FLAGS DEPENDENCIES process_component)
    # cmake-format: on
  endforeach()

  # A probe that never finishes does not stop the detection for other peers,
  # uses the worker of failure_detection_lost_results
  list(APPEND tests failure_detection_stuck_probe)

  # cmake-format: off
  set(failure_detection_stuck_probe_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 300
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(failure_detection_stuck_probe_FLAGS DEPENDENCIES process_component)
  # cmake-format: on

  # shutting down with a live worker and a crashed, disconnected one, uses the
  # worker of failure_detection_lost_results
  list(APPEND tests finalize_crashed_supervised_peer)

  # cmake-format: off
  set(finalize_crashed_supervised_peer_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 180
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(finalize_crashed_supervised_peer_FLAGS
      DEPENDENCIES process_component
  )
  # cmake-format: on

  # a live worker removed with hpx::force_disconnect(), uses the worker of
  # failure_detection_lost_results
  list(APPEND tests force_disconnected_supervised_peer)

  # cmake-format: off
  set(force_disconnected_supervised_peer_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 180
      --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(force_disconnected_supervised_peer_FLAGS
      DEPENDENCIES process_component
  )
  # cmake-format: on

  # launches itself as a worker locality which it kills while that locality
  # migrates an object
  list(APPEND tests migrate_component_fenced_source)

  # cmake-format: off
  set(migrate_component_fenced_source_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 2
      TIMEOUT 300
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(migrate_component_fenced_source_FLAGS DEPENDENCIES process_component)
  # cmake-format: on
endif()

set(discover_and_join_PARAMETERS LOCALITIES 2)
set(discover_and_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(discover_peers_PARAMETERS LOCALITIES 2)
set(discover_peers_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

# its discovery pass holds for about 12 s on purpose
set(discovery_init_liveness_PARAMETERS LOCALITIES 2 TIMEOUT 300)
set(discovery_init_liveness_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(discovery_policy_PARAMETERS LOCALITIES 2)
set(discovery_policy_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(failure_detection_PARAMETERS LOCALITIES 2)
set(failure_detection_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(failure_detection_join_PARAMETERS LOCALITIES 2)
set(failure_detection_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(fan_out_join_PARAMETERS LOCALITIES 2)
set(fan_out_join_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(fenced_dispatch_PARAMETERS LOCALITIES 2)

set(finalize_refuses_observers_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 4)

# a short failure-detection timeout: the heartbeat interval (a fourth of it)
# bounds how long finalize() waits for the observers of the leaving locality
set(finalize_notifies_observers_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

# a peer is suspected after two heartbeat intervals (2 s with this timeout), and
# fenced after about two timeouts (8 s), see failure_detection_suspicion.cpp
set(failure_detection_suspicion_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=4000
)

# a short failure-detection timeout: the heartbeat interval (a fourth of it)
# bounds how long finalize() waits for the observers of the leaving locality
set(finalize_mirror_stuck_observer_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

set(failure_detection_blocked_observer_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

set(failure_detection_stuck_neighbor_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

# see failure_detection_hidden_heartbeat.cpp for the times this timeout gives
set(failure_detection_hidden_heartbeat_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=4000
)

set(finalize_with_pending_sweep_PARAMETERS LOCALITIES 2)

# a short failure-detection timeout: the heartbeat interval (a fourth of it)
# bounds how long finalize() waits for the stuck observer
set(init_rollback_after_stuck_finalize_PARAMETERS
    THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

set(migrate_component_fenced_rejoin_PARAMETERS LOCALITIES 2)

set(register_fenced_action_PARAMETERS LOCALITIES 2)

# long: the peer's heartbeat is stopped, it must not be fenced during the test
set(registry_mirror_overtaken_terminal_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=60000
)

# a short failure-detection timeout: the heartbeat interval (a fourth of it)
# bounds how long the peer's finalize() waits for the stuck observer
set(registry_join_during_reinit_PARAMETERS
    LOCALITIES 2 THREADS_PER_LOCALITY 4
    --hpx:ini=hpx.supervision.failure_detection_timeout=2000
)

set(registry_mirroring_PARAMETERS LOCALITIES 2)
set(registry_mirroring_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

set(registry_name_repair_PARAMETERS LOCALITIES 2)
set(registry_name_repair_FLAGS COMPILE_FLAGS -DHPX_HAVE_RUN_MAIN_EVERYWHERE)

# The root_locality_failed test runs one executable (locality 0) for each of its
# scenarios (see root_locality_failed.cpp), with a worker it launches as a
# connecting locality.
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  add_hpx_executable(
    root_locality_failed_worker INTERNAL_FLAGS
    SOURCES root_locality_failed_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  add_hpx_executable(
    root_locality_failed_test INTERNAL_FLAGS
    SOURCES root_locality_failed.cpp
    DEPENDENCIES process_component
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    COMPONENT_DEPENDENCIES supervision_dispatch
    FOLDER "Tests/Unit/Components/Supervision"
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      root_locality_failed_worker PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      root_locality_failed_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  set(root_locality_failed_scenarios
      handler
      handler_before_init
      handler_returns
      default
      default_flushes
      leave
      finalize_supervision
      finalize_application
      crash
  )

  foreach(scenario ${root_locality_failed_scenarios})
    set(test root_locality_failed_${scenario})

    # cmake-format: off
    add_hpx_unit_test(
      "components.supervision_dispatch" ${test}
      EXECUTABLE root_locality_failed
      PSEUDO_DEPS_NAME root_locality_failed
      RUN_SERIAL
      THREADS_PER_LOCALITY 4
      TIMEOUT 300
      --launch=$<TARGET_FILE:root_locality_failed_worker>
      --scenario=${scenario}
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    # cmake-format: on

    add_hpx_pseudo_dependencies(
      tests.unit.components.supervision_dispatch.${test}
      root_locality_failed_worker
    )
  endforeach()

  # The scenario crash with its value given as a separate argument: main() has
  # to see the same scenario as hpx_main() (see find_option())
  # cmake-format: off
  add_hpx_unit_test(
    "components.supervision_dispatch" root_locality_failed_crash_separate_value
    EXECUTABLE root_locality_failed
    PSEUDO_DEPS_NAME root_locality_failed
    RUN_SERIAL
    THREADS_PER_LOCALITY 4
    TIMEOUT 300
    --launch=$<TARGET_FILE:root_locality_failed_worker>
    --scenario crash
    # Force use of the TCP parcelport
    --hpx:ini=hpx.parcel.tcp.priority=1000
    --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  # cmake-format: on

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.root_locality_failed_crash_separate_value
    root_locality_failed_worker
  )
endif()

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

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      failure_detection_lost_results_worker
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.failure_detection_lost_results
    failure_detection_lost_results_worker
  )

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.registry_name_lost_locality
    failure_detection_lost_results_worker
  )

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.failure_detection_suspected
    failure_detection_lost_results_worker
  )

  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      discovery_worker PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  foreach(test discovery_auto_join discovery_lost_locality)
    add_hpx_pseudo_dependencies(
      tests.unit.components.supervision_dispatch.${test} discovery_worker
    )
  endforeach()

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.failure_detection_stuck_probe
    failure_detection_lost_results_worker
  )

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.finalize_crashed_supervised_peer
    failure_detection_lost_results_worker
  )

  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.force_disconnected_supervised_peer
    failure_detection_lost_results_worker
  )

  # the same with two live workers, none of them crashes
  # cmake-format: off
  add_hpx_unit_test(
    "components.supervision_dispatch" finalize_supervised_peers
    EXECUTABLE finalize_crashed_supervised_peer
    PSEUDO_DEPS_NAME finalize_crashed_supervised_peer
    RUN_SERIAL
    THREADS_PER_LOCALITY 4
    TIMEOUT 180
    --launch=$<TARGET_FILE:failure_detection_lost_results_worker>
    --no-crash
    # Force use of the TCP parcelport
    --hpx:ini=hpx.parcel.tcp.priority=1000
    --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  # cmake-format: on

  # PSEUDO_DEPS_NAME makes this test's pseudo-target depend on the shared
  # executable only, the worker it launches needs its own dependency
  add_hpx_pseudo_dependencies(
    tests.unit.components.supervision_dispatch.finalize_supervised_peers
    failure_detection_lost_results_worker
  )
endif()
