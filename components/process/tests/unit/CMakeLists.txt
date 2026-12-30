# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests)

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)

  set(tests ${tests} launch_connecting_locality launched_locality
            redirect_forwarding redirect_std_streams startup_timeout
  )
  set(folder_name "Tests/Unit/Components/Process")

  # add executable needed for the launch_connecting_locality test
  add_hpx_executable(
    worker_connecting_locality INTERNAL_FLAGS
    SOURCES worker_connecting_locality.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  set(launch_connecting_locality_FLAGS DEPENDENCIES process_component)

  # add executable needed for the launched_locality test: it connects, reports
  # its id when asked to, and disconnects once the test is done with it
  add_hpx_executable(
    worker_launched_locality INTERNAL_FLAGS
    SOURCES worker_launched_locality.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  set(launched_locality_FLAGS DEPENDENCIES process_component)
  set(launched_locality_PARAMETERS
      RUN_SERIAL TIMEOUT 300 --launch=$<TARGET_FILE:worker_launched_locality>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  # add executable needed for the startup_timeout test
  add_hpx_executable(
    worker_startup_timeout INTERNAL_FLAGS
    SOURCES worker_startup_timeout.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  set(startup_timeout_FLAGS DEPENDENCIES process_component)
  set(startup_timeout_PARAMETERS
      RUN_SERIAL TIMEOUT 300 --launch=$<TARGET_FILE:worker_startup_timeout>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  # the child runs on the other locality, its streams are those of locality 0;
  # the tests bound their own waits (60 s each), the timeout ends a test whose
  # cleanup or shutdown stalls
  set(redirect_std_streams_FLAGS DEPENDENCIES process_component)
  set(redirect_std_streams_PARAMETERS LOCALITIES 2 TIMEOUT 300)
  set(redirect_forwarding_FLAGS DEPENDENCIES process_component)
  set(redirect_forwarding_PARAMETERS LOCALITIES 2 TIMEOUT 300)

  set(launch_connecting_locality_PARAMETERS
      RUN_SERIAL --launch=$<TARGET_FILE:worker_connecting_locality>
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  # hpx::force_disconnect fails if HPX doesn't support it
  if(HPX_WITH_FORCE_DISCONNECT OR HPX_WITH_SUPERVISION)
    set(tests ${tests} redirect_force_disconnect)

    # add executable needed for the redirect_force_disconnect test
    add_hpx_executable(
      redirect_force_disconnect_worker INTERNAL_FLAGS
      SOURCES redirect_force_disconnect_worker.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER ${folder_name}
    )

    set(redirect_force_disconnect_FLAGS DEPENDENCIES process_component)
    set(redirect_force_disconnect_PARAMETERS
        RUN_SERIAL
        TIMEOUT
        300
        --launch=$<TARGET_FILE:redirect_force_disconnect_worker>
        # Force use of the TCP parcelport
        --hpx:ini=hpx.parcel.tcp.priority=1000
        --hpx:ini=hpx.parcel.bootstrap=tcp
    )
  endif()

  foreach(test ${tests})
    set(sources ${test}.cpp)
    source_group("Source Files" FILES ${sources})
    set(folder_name "Tests/Unit/Components/Process")

    add_hpx_executable(
      ${test}_test INTERNAL_FLAGS
      SOURCES ${sources} ${${test}_FLAGS}
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER ${folder_name}
    )
    add_hpx_unit_test("components.process" ${test} ${${test}_PARAMETERS})
  endforeach()

  add_hpx_pseudo_dependencies(
    tests.unit.components.process.launch_connecting_locality
    worker_connecting_locality
  )
  add_hpx_pseudo_dependencies(
    tests.unit.components.process.launched_locality worker_launched_locality
  )
  add_hpx_pseudo_dependencies(
    tests.unit.components.process.startup_timeout worker_startup_timeout
  )
  if(HPX_WITH_FORCE_DISCONNECT OR HPX_WITH_SUPERVISION)
    add_hpx_pseudo_dependencies(
      tests.unit.components.process.redirect_force_disconnect
      redirect_force_disconnect_worker
    )
  endif()
endif()
