# Copyright (c) 2020-2021 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_NETWORKING)
  return()
endif()

set(tests send_immediate_reuse tag_provider)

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

# and with the acknowledgment handshakes
add_hpx_unit_test(
  "modules.parcelport_mpi" send_immediate_reuse_ack_handshake
  EXECUTABLE send_immediate_reuse
  PSEUDO_DEPS_NAME send_immediate_reuse ${send_immediate_reuse_PARAMETERS}
  RUN_SERIAL
  ARGS --hpx:ini=hpx.parcel.mpi.sendimm!=1
       --hpx:ini=hpx.parcel.mpi.ack_handshake!=1
)
