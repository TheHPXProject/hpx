# Copyright (c) 2020-2021 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_NETWORKING)
  return()
endif()

set(tests abandoned_sends receiver_fast_path send_immediate_reuse tag_provider)

set(abandoned_sends_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 1 PARCELPORTS
                               mpi
)

set(receiver_fast_path_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 4
                                  PARCELPORTS mpi
)
set(receiver_fast_path_ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1)

set(send_immediate_reuse_PARAMETERS LOCALITIES 3 THREADS_PER_LOCALITY 2
                                    PARCELPORTS mpi
)
# the reuse is part of sending immediately
set(send_immediate_reuse_ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1)

set(tag_provider_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 1 PARCELPORTS mpi)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    DEPENDENCIES Mpi::mpi
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/ParcelportMPI"
  )

  add_hpx_unit_test(
    "modules.parcelport_mpi" ${test} ${${test}_PARAMETERS} RUN_SERIAL
    ARGS ${${test}_ARGS}
  )
endforeach()

# exercise receiver_fast_path with max_header_receives=1 and ack_handshake=1
add_hpx_unit_test(
  "modules.parcelport_mpi" receiver_fast_path_single_slot
  EXECUTABLE receiver_fast_path
  PSEUDO_DEPS_NAME receiver_fast_path ${receiver_fast_path_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.mpi.max_header_receives!=1
       --hpx:ini=hpx.parcel.mpi.ack_handshake!=1
)

# and with the acknowledgment handshakes
add_hpx_unit_test(
  "modules.parcelport_mpi" send_immediate_reuse_ack_handshake
  EXECUTABLE send_immediate_reuse
  PSEUDO_DEPS_NAME send_immediate_reuse ${send_immediate_reuse_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.mpi.ack_handshake!=1
)

# and with zero-copy thresholds that are smaller than the fixed part of the
# header: 64 bytes if the header holds the ids of the parcels
# (HPX_WITH_PARCEL_PROFILING), 16 bytes always
foreach(bytes 64 16)
  add_hpx_unit_test(
    "modules.parcelport_mpi" send_immediate_reuse_threshold_${bytes}
    EXECUTABLE send_immediate_reuse
    PSEUDO_DEPS_NAME send_immediate_reuse ${send_immediate_reuse_PARAMETERS}
    RUN_SERIAL
    ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1
         --hpx:ini=hpx.parcel.mpi.zero_copy_serialization_threshold!=${bytes}
  )
endforeach()

# the layout and the size of the header message, without sending it
add_hpx_executable(
  message_header_test INTERNAL_FLAGS
  SOURCES message_header.cpp
  EXCLUDE_FROM_ALL
  HPX_PREFIX ${HPX_BUILD_PREFIX}
  FOLDER "Tests/Unit/Modules/Full/ParcelportMPI"
)
add_hpx_unit_test("modules.parcelport_mpi" message_header)
