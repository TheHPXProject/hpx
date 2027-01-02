# Copyright (c) 2020-2021 The STE||AR-Group
# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests cancel_symbol_namespace_event gva_cache)

set(cancel_symbol_namespace_event_PARAMETERS LOCALITIES 2)

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  # Destroying an id whose locality has left, while holding a lock
  set(tests ${tests} decref_departed_locality)

  add_hpx_executable(
    decref_departed_locality_worker INTERNAL_FLAGS
    SOURCES decref_departed_locality_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/AGAS"
  )

  # cmake-format: off
  set(decref_departed_locality_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 1
      TIMEOUT 300
      --launch=$<TARGET_FILE:decref_departed_locality_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(decref_departed_locality_FLAGS
      DEPENDENCIES process_component
  )
  # cmake-format: on

  # Explicit names of localities: launches itself as connecting localities
  set(tests ${tests} locality_name)

  # cmake-format: off
  set(locality_name_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 2
      TIMEOUT 300
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(locality_name_FLAGS
      DEPENDENCIES process_component
  )
  # cmake-format: on

  # A locality id is not given out again once its locality has left
  set(tests ${tests} locality_id_reuse)

  add_hpx_executable(
    locality_id_reuse_worker INTERNAL_FLAGS
    SOURCES locality_id_reuse_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/AGAS"
  )

  # cmake-format: off
  set(locality_id_reuse_PARAMETERS
      RUN_SERIAL
      THREADS_PER_LOCALITY 1
      TIMEOUT 300
      --launch=$<TARGET_FILE:locality_id_reuse_worker>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )
  set(locality_id_reuse_FLAGS
      DEPENDENCIES process_component
  )
  # cmake-format: on

  # Finding names while a locality that held some of them is being lost (the
  # test disconnects that locality)
  if(HPX_WITH_FORCE_DISCONNECT OR HPX_WITH_SUPERVISION)
    set(tests ${tests} find_symbols_lost_locality)

    add_hpx_executable(
      find_symbols_lost_locality_worker INTERNAL_FLAGS
      SOURCES find_symbols_lost_locality_worker.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Unit/Modules/Full/AGAS"
    )

    # cmake-format: off
    set(find_symbols_lost_locality_PARAMETERS
        RUN_SERIAL
        THREADS_PER_LOCALITY 1
        TIMEOUT 300
        --launch=$<TARGET_FILE:find_symbols_lost_locality_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
    set(find_symbols_lost_locality_FLAGS
        DEPENDENCIES process_component
    )
    # cmake-format: on
  endif()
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
    FOLDER "Tests/Regressions/Modules/Full/AGAS"
  )

  add_hpx_unit_test("modules.agas" ${test} ${${test}_PARAMETERS})
endforeach()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  add_hpx_pseudo_dependencies(
    tests.unit.modules.agas.decref_departed_locality
    decref_departed_locality_worker
  )

  add_hpx_pseudo_dependencies(
    tests.unit.modules.agas.locality_id_reuse locality_id_reuse_worker
  )

  if(HPX_WITH_FORCE_DISCONNECT OR HPX_WITH_SUPERVISION)
    add_hpx_pseudo_dependencies(
      tests.unit.modules.agas.find_symbols_lost_locality
      find_symbols_lost_locality_worker
    )
  endif()
endif()
