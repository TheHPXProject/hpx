# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests migrate_component_to_storage)

set(migrate_component_to_storage_FLAGS DEPENDENCIES component_storage_component)

# With a single locality, a migrated component is called through the parcel
# layer, which only runs if localities are expected to connect. The option
# exists only with networking.
set(migrate_component_to_storage_PARAMETERS)
if(HPX_WITH_NETWORKING)
  list(APPEND migrate_component_to_storage_PARAMETERS ARGS
       --hpx:expect-connecting-localities
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Components/IO")

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_unit_test(
    "components.component_storage" ${test} ${${test}_PARAMETERS} RUN_SERIAL
  )

endforeach()
