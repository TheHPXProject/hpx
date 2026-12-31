# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    async_connect
    async_connect_runtime
    close_on_exec
    flush_timeout
    locality_addresses
    refused_connect
    zero_copy_null_chunk
)
set(async_connect_PARAMETERS TIMEOUT 30)
set(async_connect_runtime_PARAMETERS
    LOCALITIES
    2
    PARCELPORTS
    tcp
    THREADS_PER_LOCALITY
    1
    TIMEOUT
    30
)

# two localities that are connected with each other through TCP only
set(close_on_exec_PARAMETERS LOCALITIES 2 PARCELPORTS tcp TIMEOUT 120)
set(flush_timeout_PARAMETERS TIMEOUT 30)
set(zero_copy_null_chunk_PARAMETERS TIMEOUT 30)

# two localities, so that the TCP parcelport runs, and with that parcelport
# only: the test takes it as the bootstrap parcelport
set(refused_connect_PARAMETERS LOCALITIES 2 PARCELPORTS tcp TIMEOUT 120)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/ParcelportTcp")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER ${folder_name}
  )

  add_hpx_unit_test("modules.parcelport_tcp" ${test} ${${test}_PARAMETERS})
endforeach()

# A locality with several addresses launches another one that connects to it
# (launch_connecting_locality needs the process component). Both use port 7910
# of locality 0, so the tests are run alone.
if(HPX_WITH_DISTRIBUTED_RUNTIME)
  set(folder_name "Tests/Unit/Modules/Full/ParcelportTcp")

  add_hpx_executable(
    multiple_addresses_worker INTERNAL_FLAGS
    SOURCES multiple_addresses_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_executable(
    multiple_addresses_test INTERNAL_FLAGS
    SOURCES multiple_addresses.cpp
    DEPENDENCIES process_component
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  # the first address can't be reached (TEST-NET-1), the second one can
  add_hpx_unit_test(
    "modules.parcelport_tcp" multiple_addresses_unreachable_first
    EXECUTABLE multiple_addresses
    PSEUDO_DEPS_NAME multiple_addresses
    RUN_SERIAL
    TIMEOUT 300
    ARGS --addresses=192.0.2.1,127.0.0.1
         --launch=$<TARGET_FILE:multiple_addresses_worker>
         # Force use of the TCP parcelport
         --hpx:ini=hpx.parcel.tcp.priority=1000
         --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  # both addresses can be reached: the loopback address and the one of the name
  # of this host
  add_hpx_unit_test(
    "modules.parcelport_tcp" multiple_addresses_two_networks
    EXECUTABLE multiple_addresses
    PSEUDO_DEPS_NAME multiple_addresses
    RUN_SERIAL
    TIMEOUT 300
    ARGS --addresses=127.0.0.1,public
         --launch=$<TARGET_FILE:multiple_addresses_worker>
         # Force use of the TCP parcelport
         --hpx:ini=hpx.parcel.tcp.priority=1000
         --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  add_hpx_pseudo_dependencies(
    tests.unit.modules.parcelport_tcp.multiple_addresses_unreachable_first
    multiple_addresses_worker
  )
  add_hpx_pseudo_dependencies(
    tests.unit.modules.parcelport_tcp.multiple_addresses_two_networks
    multiple_addresses_worker
  )
endif()
