# Copyright (c) 2020-2026 The STE||AR-Group
#               2011 Bryce Adelstein-Lelbach
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests runtime_type parcel_pool shutdown_suspended_thread
          start_stop_callbacks
)

if(HPX_WITH_DISTRIBUTED_RUNTIME)
  set(tests ${tests} handled_exception unhandled_exception)

  # An exception from hpx_main while a normal shutdown waits for a suspended
  # thread on a single locality: the application has to end with an error.
  # Without the fix the test hangs: the timeout ends it well before CI's
  # default.
  set(tests ${tests} hpx_main_exception_during_local_shutdown)

  set(hpx_main_exception_during_local_shutdown_PARAMETERS FAILURE_EXPECTED
                                                          TIMEOUT 120
  )
endif()

if(HPX_WITH_DISTRIBUTED_RUNTIME AND HPX_WITH_NETWORKING)
  set(tests ${tests} remote_test_failure)

  # All localities have to return an error for this test to succeed. Only with
  # the TCP parcelport hpxrun.py sees the exit codes of all of them, the others
  # start the localities with a single launcher (mpiexec, etc.).
  set(remote_test_failure_PARAMETERS
      LOCALITIES
      2
      FAILURE_EXPECTED
      NO_PARCELPORT_MPI
      NO_PARCELPORT_LCI
      NO_PARCELPORT_LCW
      NO_PARCELPORT_GASNET
      NO_PARCELPORT_OPENSHMEM
  )

  # An exception from hpx_main on one locality must end all of them, also one
  # waiting in a barrier (#8967). As for remote_test_failure, all localities
  # have to return an error. Without the fix the test hangs: the timeout ends it
  # well before CI's default.
  set(tests ${tests} hpx_main_exception_in_barrier)

  set(hpx_main_exception_in_barrier_PARAMETERS
      LOCALITIES
      2
      FAILURE_EXPECTED
      TIMEOUT
      120
      NO_PARCELPORT_MPI
      NO_PARCELPORT_LCI
      NO_PARCELPORT_LCW
      NO_PARCELPORT_GASNET
      NO_PARCELPORT_OPENSHMEM
  )

  # The same while a normal shutdown is in progress already: one locality has
  # asked for it, another waits in a barrier when the root locality throws from
  # hpx_main (see the test).
  set(tests ${tests} hpx_main_exception_during_shutdown)

  set(hpx_main_exception_during_shutdown_PARAMETERS
      LOCALITIES
      3
      FAILURE_EXPECTED
      TIMEOUT
      120
      NO_PARCELPORT_MPI
      NO_PARCELPORT_LCI
      NO_PARCELPORT_LCW
      NO_PARCELPORT_GASNET
      NO_PARCELPORT_OPENSHMEM
  )
endif()

if(HPX_WITH_SUPERVISION)
  if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
    set(tests
        ${tests}
        force_disconnect
        force_disconnect_late_locality
        force_disconnect_self_disconnecting
        force_disconnect_timeout
        unhandled_send_error
        force_disconnect_unreachable_peers
        termination_detection_gap
        termination_detection_lost_locality
        termination_detection_ring_change
    )

    # add executable needed for the force_disconnect tests
    add_hpx_executable(
      force_disconnect_worker INTERNAL_FLAGS
      SOURCES force_disconnect_worker.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Unit/Modules/Full/InitRuntime"
    )

    # cmake-format: off
    # (TIMEOUT: longer than the test's own watchdog, which aborts a step
    # that makes no progress for 300 s and the whole test after 400 s, and
    # than CI's default of 180 s)
    set(force_disconnect_PARAMETERS
        RUN_SERIAL
        TIMEOUT 420
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(force_disconnect_FLAGS
        DEPENDENCIES process_component supervision_dispatch_component
    )

    set(force_disconnect_late_locality_PARAMETERS
        RUN_SERIAL
        TIMEOUT 300
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(force_disconnect_late_locality_FLAGS
        DEPENDENCIES process_component
    )

    set(force_disconnect_self_disconnecting_PARAMETERS
        RUN_SERIAL
        TIMEOUT 300
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(force_disconnect_self_disconnecting_FLAGS
        DEPENDENCIES process_component
    )

    set(force_disconnect_timeout_PARAMETERS
        RUN_SERIAL
        TIMEOUT 180
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(force_disconnect_timeout_FLAGS DEPENDENCIES process_component)

    set(unhandled_send_error_PARAMETERS
        RUN_SERIAL
        TIMEOUT 120
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )

    set(unhandled_send_error_FLAGS
        DEPENDENCIES process_component
    )

    # disconnecting a locality while others are dead or don't answer
    set(force_disconnect_unreachable_peers_PARAMETERS
        RUN_SERIAL
        TIMEOUT 180
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(force_disconnect_unreachable_peers_FLAGS DEPENDENCIES process_component)

    # termination detection with a gap in the locality ids
    set(termination_detection_gap_PARAMETERS
        RUN_SERIAL
        TIMEOUT 180
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(termination_detection_gap_FLAGS DEPENDENCIES process_component)

    # termination detection with localities that are lost once it runs
    set(termination_detection_lost_locality_PARAMETERS
        RUN_SERIAL
        TIMEOUT 180
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(termination_detection_lost_locality_FLAGS DEPENDENCIES
                                                  process_component
    )

    # termination detection with a locality going away between its rounds
    set(termination_detection_ring_change_PARAMETERS
        RUN_SERIAL
        TIMEOUT 180
        --launch=$<TARGET_FILE:force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(termination_detection_ring_change_FLAGS DEPENDENCIES process_component)
    # cmake-format: on
  endif()
endif()

set(unhandled_exception_PARAMETERS FAILURE_EXPECTED)

foreach(test ${tests})
  set(sources ${test}.cpp)

  set(${test}_PARAMETERS ${${test}_PARAMETERS} THREADS_PER_LOCALITY 4)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/InitRuntime")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_unit_test("modules.init_runtime" ${test} ${${test}_PARAMETERS})
endforeach()

if(HPX_WITH_DISTRIBUTED_RUNTIME AND HPX_WITH_NETWORKING)
  # the same with the root locality throwing from hpx_main (see the test)
  set(hpx_main_exception_in_barrier_root_PARAMETERS
      ${hpx_main_exception_in_barrier_PARAMETERS} --throwing-locality=0
  )

  add_hpx_unit_test(
    "modules.init_runtime" hpx_main_exception_in_barrier_root
    ${hpx_main_exception_in_barrier_root_PARAMETERS}
    EXECUTABLE hpx_main_exception_in_barrier
    PSEUDO_DEPS_NAME hpx_main_exception_in_barrier
  )
endif()

# hpxrun.py sees the exit code of each locality only if it starts them itself.
# CI may choose a launcher (HPXRUN_RUNWRAPPER=srun, etc.) that reports a single
# exit code, which would let remote_test_failure and the hpx_main_exception_*
# tests pass even without the fix. With HPXRUN_NODES, the localities would be
# started over ssh, whose failures the tests would take for the expected ones.
foreach(_test
        remote_test_failure hpx_main_exception_in_barrier
        hpx_main_exception_in_barrier_root hpx_main_exception_during_shutdown
)
  set(_test_name tests.unit.modules.init_runtime.distributed.tcp.${_test})
  if(TEST ${_test_name})
    set_tests_properties(
      ${_test_name} PROPERTIES ENVIRONMENT
                               "HPXRUN_RUNWRAPPER=none;HPXRUN_NODES="
    )
  endif()
endforeach()

if(HPX_WITH_SUPERVISION
   AND HPX_WITH_NETWORKING
   AND HPX_WITH_PARCELPORT_TCP
)
  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      force_disconnect_worker PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      force_disconnect_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      force_disconnect_late_locality_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      force_disconnect_self_disconnecting_test
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      force_disconnect_timeout_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      unhandled_send_error_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      force_disconnect_unreachable_peers_test
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      termination_detection_gap_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      termination_detection_lost_locality_test
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
    target_compile_definitions(
      termination_detection_ring_change_test
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.force_disconnect force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.force_disconnect_late_locality
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.force_disconnect_self_disconnecting
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.force_disconnect_timeout
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.unhandled_send_error
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.force_disconnect_unreachable_peers
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.termination_detection_gap
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.termination_detection_lost_locality
    force_disconnect_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.init_runtime.termination_detection_ring_change
    force_disconnect_worker
  )

  # The termination detection tests launch the worker themselves: building one
  # of them on its own has to build the worker as well, which the pseudo-target
  # above doesn't do
  if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
    add_dependencies(termination_detection_gap_test force_disconnect_worker)
    add_dependencies(
      termination_detection_lost_locality_test force_disconnect_worker
    )
    add_dependencies(
      termination_detection_ring_change_test force_disconnect_worker
    )
  endif()
endif()
