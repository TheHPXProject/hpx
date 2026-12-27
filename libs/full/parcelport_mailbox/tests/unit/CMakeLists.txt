# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests mailbox_connections membership message_page several_runtimes)

# the parcelports that use this module
set(several_runtimes_PARAMETERS LOCALITIES 2 PARCELPORTS gasnet openshmem)

if(HPX_WITH_PARCELPORT_COUNTERS)
  set(tests ${tests} data_counters)
  set(data_counters_PARAMETERS LOCALITIES 2 PARCELPORTS gasnet openshmem)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Unit/Modules/Full/ParcelportMailbox"
  )

  add_hpx_unit_test("modules.parcelport_mailbox" ${test} ${${test}_PARAMETERS})
endforeach()
