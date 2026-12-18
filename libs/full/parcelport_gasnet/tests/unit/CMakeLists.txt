# Copyright (c) 2020-2021 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests gasnet_remote_action)

set(gasnet_remote_action_PARAMETERS LOCALITIES 2 PARCELPORTS gasnet)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/ParcelportGASNet"
  )

  add_hpx_unit_test("modules.parcelport_gasnet" ${test} ${${test}_PARAMETERS})
endforeach()

# all parcels are queued, the connections are reused
add_hpx_unit_test(
  "modules.parcelport_gasnet" gasnet_remote_action_queued
  EXECUTABLE gasnet_remote_action
  PSEUDO_DEPS_NAME gasnet_remote_action ${gasnet_remote_action_PARAMETERS}
  ARGS --hpx:ini=hpx.parcel.gasnet.sendimm=0
)
