# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests openshmem_remote_action openshmem_several_runtimes)

set(openshmem_remote_action_PARAMETERS LOCALITIES 2 PARCELPORTS openshmem)
set(openshmem_several_runtimes_PARAMETERS LOCALITIES 2 PARCELPORTS openshmem)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/ParcelportOpenSHMEM"
  )

  add_hpx_unit_test(
    "modules.parcelport_openshmem" ${test} ${${test}_PARAMETERS}
  )
endforeach()
