# Copyright (c) 2007-2026 Hartmut Kaiser
# Copyright (c)      2014 Thomas Heller
# Copyright (c) 2011-2012 Bryce Adelstein-Lelbach
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_NETWORKING)
  return()
endif()

set(tests
    configured_parcelports
    decode_chunks_index_bounds
    decode_failed_zero_copy_chunks
    device_conduit
    fast_path_fallback
    flush_background_work
    inactive_parcelport_endpoint
    locality_fenced
    needs_preprocessing_internal
    optimistic_archive
    put_parcels
    receive_device
    resend_queued_parcels
    set_parcel_write_handler
    temporary_ids
    zero_copy_parcel
)

if(HPX_WITH_PARCELPORT_COUNTERS)
  list(APPEND tests zero_copy_counters)
  # This regression requires host chunks to arrive through the parcelport.
  set(zero_copy_counters_PARAMETERS
      LOCALITIES
      2
      THREADS_PER_LOCALITY
      2
      TIMEOUT
      60
      ARGS
      --hpx:ini=hpx.parcel.conduit_host_chunks=0
  )
endif()

# stops one of its processes, and looks into /proc
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND tests disconnect_frozen_peer)
  set(disconnect_frozen_peer_PARAMETERS LOCALITIES 3 THREADS_PER_LOCALITY 2
                                        TIMEOUT 150
  )
endif()

# parcels keep buffers for their zero-copy chunks only with thrust (the
# serialization of device memory)
if(HPX_WITH_THRUST AND (HPX_WITH_CUDA OR HPX_WITH_HIP))
  list(APPEND tests delayed_serialization)
endif()

# there are no parcelports without a second locality
set(configured_parcelports_PARAMETERS LOCALITIES 2)
set(device_conduit_PARAMETERS LOCALITIES 2)
set(fast_path_fallback_PARAMETERS LOCALITIES 2)
set(locality_fenced_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)
set(put_parcels_PARAMETERS LOCALITIES 2)
set(receive_device_PARAMETERS LOCALITIES 2)
set(resend_queued_parcels_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)
set(set_parcel_write_handler_PARAMETERS LOCALITIES 2)
set(zero_copy_parcel_PARAMETERS LOCALITIES 2)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/Parcelset"
  )

  target_include_directories(${test}_test SYSTEM PRIVATE ${CUDA_INCLUDE_DIRS})
  add_hpx_unit_test(
    "modules.parcelset" ${test} ${${test}_PARAMETERS} RUN_SERIAL
  )

endforeach()

# the same test with a parcelport that sends parcels right away
add_hpx_executable(
  resend_queued_parcels_immediate_test INTERNAL_FLAGS
  SOURCES resend_queued_parcels.cpp
  EXCLUDE_FROM_ALL
  HPX_PREFIX ${HPX_BUILD_PREFIX}
  FOLDER "Tests/Unit/Modules/Full/Parcelset"
)

target_compile_definitions(
  resend_queued_parcels_immediate_test PRIVATE HPX_RESEND_TEST_IMMEDIATE
)

add_hpx_unit_test(
  "modules.parcelset" resend_queued_parcels_immediate
  ${resend_queued_parcels_PARAMETERS} RUN_SERIAL
)

# The test defines HPX_PARCELPORT_IMPL_EXPORT for its own parcelport. This has
# no effect on headers that were compiled before, as part of the HPX module or
# as precompiled headers.
set_target_properties(
  flush_background_work_test resend_queued_parcels_test
  resend_queued_parcels_immediate_test PROPERTIES DISABLE_PRECOMPILE_HEADERS ON
)

if(HPX_WITH_CXX_MODULES)
  target_compile_definitions(
    flush_background_work_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
  )
  target_compile_definitions(
    resend_queued_parcels_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
  )
  target_compile_definitions(
    resend_queued_parcels_immediate_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
  )
endif()

if(HPX_WITH_PARCELPORT_COUNTERS)
  foreach(optimization array zero_copy zero_copy_receive)
    add_hpx_unit_test(
      "modules.parcelset" zero_copy_counters_no_${optimization}_optimization
      EXECUTABLE zero_copy_counters
      PSEUDO_DEPS_NAME zero_copy_counters ${zero_copy_counters_PARAMETERS}
      RUN_SERIAL
      ARGS --hpx:ini=hpx.parcel.${optimization}_optimization!=0
    )
  endforeach()
endif()

# run zero_copy_parcel with three additional configurations
add_hpx_unit_test(
  "modules.parcelset" zero_copy_parcel_no_array_optimization
  EXECUTABLE zero_copy_parcel
  PSEUDO_DEPS_NAME zero_copy_parcel ${zero_copy_parcel_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.array_optimization!=0
)

add_hpx_unit_test(
  "modules.parcelset" zero_copy_parcel_no_zero_copy_optimization
  EXECUTABLE zero_copy_parcel
  PSEUDO_DEPS_NAME zero_copy_parcel ${zero_copy_parcel_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.zero_copy_optimization!=0
)

add_hpx_unit_test(
  "modules.parcelset" zero_copy_parcel_no_zero_copy_receive_optimization
  EXECUTABLE zero_copy_parcel
  PSEUDO_DEPS_NAME zero_copy_parcel ${zero_copy_parcel_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.zero_copy_receive_optimization!=0
)

# Checks the ITT parcel markers with the recording collector of the tracing
# tests, which exists whenever both of these options are on.
if(HPX_WITH_ITTNOTIFY AND HPX_WITH_PARCEL_PROFILING)
  add_hpx_executable(
    itt_parcel_events_test INTERNAL_FLAGS
    SOURCES itt_parcel_events.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/Parcelset"
  )
  target_include_directories(
    itt_parcel_events_test
    PRIVATE ${HPX_SOURCE_DIR}/libs/core/tracing/tests/unit
  )
  add_dependencies(itt_parcel_events_test hpx_itt_test_collector)

  # A parcel is routed through AGAS and forwarded only if the localities that
  # create it, resolve its address and receive it differ, so there are three.
  # The scheduled-marker check needs the large parcels received with zero-copy,
  # so both zero-copy options are pinned on. Lock backtraces
  # (HPX_WITH_VERIFY_LOCKS_BACKTRACE) would make the test take about a minute,
  # so they are turned off with hpx.trace_depth=0. The timeout keeps a hang from
  # stalling the CI job.
  add_hpx_unit_test(
    "modules.parcelset" itt_parcel_events
    --collector=$<TARGET_FILE:hpx_itt_test_collector>
    LOCALITIES 3
    THREADS_PER_LOCALITY 2
    TIMEOUT 300
    RUN_SERIAL
    ARGS --hpx:ini=hpx.parcel.zero_copy_optimization=1
         --hpx:ini=hpx.parcel.zero_copy_receive_optimization=1
         --hpx:ini=hpx.trace_depth=0
  )
endif()

# the same test with the UCX device conduit
if(HPX_WITH_DEVICE_CONDUIT_UCX)
  add_hpx_unit_test(
    "modules.parcelset" device_conduit_ucx
    EXECUTABLE device_conduit
    PSEUDO_DEPS_NAME device_conduit ${device_conduit_PARAMETERS}
    RUN_SERIAL
    # the test counts the chunks of device memory: host chunks stay with the
    # parcelport
    ARGS --hpx:ini=hpx.parcel.device_conduit=ucx
         --hpx:ini=hpx.parcel.conduit_host_chunks=0
  )
endif()

# run fast_path_fallback with the fast path on (only parcelports that send
# immediately use it)
add_hpx_unit_test(
  "modules.parcelset" fast_path_fallback_enabled
  EXECUTABLE fast_path_fallback
  PSEUDO_DEPS_NAME fast_path_fallback ${fast_path_fallback_PARAMETERS}
  PARCELPORTS mpi lci lcw gasnet openshmem
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.fast_path!=1 --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.device_conduit!=none --fast-path
)

# with the fast path setting at its default: only parcels whose arguments need
# no preprocessing take it
add_hpx_unit_test(
  "modules.parcelset" fast_path_fallback_plain
  EXECUTABLE fast_path_fallback
  PSEUDO_DEPS_NAME fast_path_fallback ${fast_path_fallback_PARAMETERS}
  PARCELPORTS mpi lci lcw gasnet openshmem
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.fast_path!=-1 --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.device_conduit!=none --plain-fast-path
)

# with the fast path turned off: every parcel takes the preprocessing pass
add_hpx_unit_test(
  "modules.parcelset" fast_path_fallback_off
  EXECUTABLE fast_path_fallback
  PSEUDO_DEPS_NAME fast_path_fallback ${fast_path_fallback_PARAMETERS}
  PARCELPORTS mpi lci lcw gasnet openshmem
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.fast_path!=0 --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.device_conduit!=none --no-fast-path
)

# and with the UCX device conduit: parcels without data the conduit moves still
# take the fast path
if(HPX_WITH_DEVICE_CONDUIT_UCX)
  add_hpx_unit_test(
    "modules.parcelset" fast_path_fallback_ucx
    EXECUTABLE fast_path_fallback
    PSEUDO_DEPS_NAME fast_path_fallback ${fast_path_fallback_PARAMETERS}
    PARCELPORTS mpi lci lcw gasnet openshmem
    RUN_SERIAL
    ARGS --hpx:ini=hpx.parcel.fast_path!=1 --hpx:ini=hpx.parcel.mpi.sendimm!=1
         --hpx:ini=hpx.parcel.device_conduit!=ucx --fast-path
  )
endif()

# run device_conduit with the fast path on: its parcels must still move their
# device memory through the conduit
add_hpx_unit_test(
  "modules.parcelset" device_conduit_fast_path
  EXECUTABLE device_conduit
  PSEUDO_DEPS_NAME device_conduit ${device_conduit_PARAMETERS}
  PARCELPORTS mpi lci lcw gasnet openshmem
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.fast_path!=1 --hpx:ini=hpx.parcel.mpi.sendimm!=1
)
