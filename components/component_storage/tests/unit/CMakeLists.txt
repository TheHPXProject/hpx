# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    lost_store_answer
    migrate_component_to_storage
    migrate_from_storage_any
    migrate_storage
    restore_storage
    restore_storage_new_process
    save_storage
    storage_client
    stored_info
    stored_policy
)

set(migrate_component_to_storage_FLAGS DEPENDENCIES component_storage_component)
set(migrate_from_storage_any_FLAGS DEPENDENCIES component_storage_component)
set(migrate_storage_FLAGS DEPENDENCIES component_storage_component)
set(restore_storage_FLAGS DEPENDENCIES component_storage_component)

# Launches a second application that restores the checkpoint (see below)
set(restore_storage_new_process_FLAGS DEPENDENCIES component_storage_component
                                      process_component
)
set(restore_storage_new_process_PARAMETERS
    --restorer=$<TARGET_FILE:restore_storage_new_process_restorer>
)

set(save_storage_FLAGS DEPENDENCIES component_storage_component)
set(storage_client_FLAGS DEPENDENCIES component_storage_component)
set(stored_info_FLAGS DEPENDENCIES component_storage_component)
set(stored_policy_FLAGS DEPENDENCIES component_storage_component)
set(lost_store_answer_FLAGS DEPENDENCIES component_storage_component)

# The storage and the objects' activation locality are on the second locality
set(stored_policy_PARAMETERS LOCALITIES 2)
set(lost_store_answer_PARAMETERS LOCALITIES 2)

# The components it saves are on both localities
set(save_storage_PARAMETERS LOCALITIES 2)

# Re-creates the objects on both localities
set(migrate_from_storage_any_PARAMETERS LOCALITIES 2)

# The storage migrates between both localities
set(migrate_storage_PARAMETERS LOCALITIES 2)

# The components it restores refer to those on both localities, and to both
# localities
set(restore_storage_PARAMETERS LOCALITIES 2)

# Creates storages on both localities
set(storage_client_PARAMETERS LOCALITIES 2)

# Uses a storage on each locality
set(stored_info_PARAMETERS LOCALITIES 2)

# With a single locality, a migrated component is called through the parcel
# layer, which only runs if localities are expected to connect. The option
# exists only with networking.
set(migrate_component_to_storage_PARAMETERS)
if(HPX_WITH_NETWORKING)
  list(APPEND migrate_component_to_storage_PARAMETERS ARGS
       --hpx:expect-connecting-localities
  )
endif()

# Needs a second locality, which exists with networking only
if(HPX_WITH_NETWORKING)
  set(tests ${tests} stored_component_cached_address)

  set(stored_component_cached_address_FLAGS DEPENDENCIES
                                            component_storage_component
  )
  set(stored_component_cached_address_PARAMETERS LOCALITIES 2)
endif()

# This test launches itself as a worker locality which it kills and
# force-disconnects while an object is re-created there from a storage.
if(HPX_WITH_SUPERVISION
   AND HPX_WITH_NETWORKING
   AND HPX_WITH_PARCELPORT_TCP
)
  set(tests ${tests} migrate_from_storage_lost_target)

  set(migrate_from_storage_lost_target_FLAGS
      DEPENDENCIES component_storage_component process_component
  )
  set(migrate_from_storage_lost_target_PARAMETERS
      THREADS_PER_LOCALITY 2 TIMEOUT 300
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
  )
endif()

# A reference to a named locality is restored by its name in a second run of
# this test, which connects its own workers (see the test)
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} restore_storage_named_locality)

  set(restore_storage_named_locality_FLAGS
      DEPENDENCIES component_storage_component process_component
  )
  set(restore_storage_named_locality_PARAMETERS
      THREADS_PER_LOCALITY 2 TIMEOUT 300
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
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

# The application that restore_storage_new_process launches: the same source,
# with one more component type, so that the saved types have other numbers
add_hpx_executable(
  restore_storage_new_process_restorer INTERNAL_FLAGS
  SOURCES restore_storage_new_process.cpp ${restore_storage_new_process_FLAGS}
  EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
  HPX_PREFIX ${HPX_BUILD_PREFIX}
  FOLDER "Tests/Unit/Components/IO"
)

target_compile_definitions(
  restore_storage_new_process_restorer PRIVATE HPX_TEST_RESTORER
)

# Building the test on its own builds the restorer as well
add_dependencies(
  restore_storage_new_process_test restore_storage_new_process_restorer
)
