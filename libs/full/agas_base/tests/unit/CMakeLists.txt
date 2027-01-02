# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests agas_rpc_timeout agas_rpc_timeout_ini locality_namespace_freed
          symbol_unbind_credit
)

# tests that need a second locality
if(HPX_WITH_NETWORKING)
  set(tests ${tests} symbol_namespace_on_event_split
            symbol_namespace_rpc_timeout
  )

  # a single worker thread per locality: the tests block the only worker thread
  # of locality 1 to delay its answers
  set(symbol_namespace_on_event_split_PARAMETERS LOCALITIES 2
                                                 THREADS_PER_LOCALITY 1
  )

  set(symbol_namespace_rpc_timeout_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY
                                              1
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/AgasBase")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER ${folder_name}
  )

  add_hpx_unit_test("modules.agas_base" ${test} ${${test}_PARAMETERS})
endforeach()
