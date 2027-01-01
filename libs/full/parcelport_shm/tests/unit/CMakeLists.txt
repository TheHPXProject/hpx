# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests slot_directory shm_no_room shm_simultaneous_starts)

# the localities of shm_no_room are started with shm enabled (hpxrun.py -p shm)
# and go on over TCP, those of shm_simultaneous_starts are started by the test
# itself
set(shm_no_room_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2 PARCELPORTS shm)
set(shm_simultaneous_starts_PARAMETERS TIMEOUT 900)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/ParcelportShm"
  )

  add_hpx_unit_test("modules.parcelport_shm" ${test} ${${test}_PARAMETERS})
endforeach()

# A locality that leaves while large messages to it are on their way: the test
# is locality 0, and launches the worker as localities that connect to it
add_hpx_executable(
  shm_leaving_peer_test INTERNAL_FLAGS
  SOURCES shm_leaving_peer.cpp shm_leaving_peer.hpp
  DEPENDENCIES process_component
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Modules/Full/ParcelportShm"
)

add_hpx_executable(
  shm_leaving_peer_worker INTERNAL_FLAGS
  SOURCES shm_leaving_peer_worker.cpp shm_leaving_peer.hpp
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Modules/Full/ParcelportShm"
)

add_hpx_unit_test(
  "modules.parcelport_shm" shm_leaving_peer
  LOCALITIES 1
  THREADS_PER_LOCALITY 2
  PARCELPORTS tcp
  RUN_SERIAL
  TIMEOUT 300
  ARGS --launch=$<TARGET_FILE:shm_leaving_peer_worker>
)

add_hpx_pseudo_dependencies(
  tests.unit.modules.parcelport_shm.shm_leaving_peer shm_leaving_peer_worker
)
