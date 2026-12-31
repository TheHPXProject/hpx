# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests coalesced_send_error put_parcels_with_coalescing
          remove_handler_while_sending removed_handler_callbacks
)

set(coalesced_send_error_PARAMETERS LOCALITIES 2)
set(coalesced_send_error_FLAGS DEPENDENCIES parcel_coalescing)

set(put_parcels_with_coalescing_PARAMETERS LOCALITIES 2)
set(put_parcels_with_coalescing_FLAGS DEPENDENCIES iostreams_component
                                      parcel_coalescing
)

set(remove_handler_while_sending_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 4)
set(remove_handler_while_sending_FLAGS DEPENDENCIES parcel_coalescing)

set(removed_handler_callbacks_PARAMETERS LOCALITIES 2)
set(removed_handler_callbacks_FLAGS DEPENDENCIES parcel_coalescing)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Full/Plugins/MessageHandlers"
  )

  add_hpx_unit_test(
    "components.parcel_plugins.coalescing" ${test} ${${test}_PARAMETERS}
  )
endforeach()
