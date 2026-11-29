# Copyright (c) 2020-2021 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests zero_copy_null_chunk)
set(zero_copy_null_chunk_PARAMETERS TIMEOUT 30)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/ParcelportTcp")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER ${folder_name}
    DEPENDENCIES hpx_parcelport_tcp
  )

  add_hpx_unit_test("modules.parcelport_tcp" ${test} ${${test}_PARAMETERS})
endforeach()
