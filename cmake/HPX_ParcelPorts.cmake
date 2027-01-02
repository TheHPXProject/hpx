# Copyright (c) 2021-2023 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(HPX_WITH_DISTRIBUTED_RUNTIME)
  hpx_debug("creating static_parcelports.hpp: "
            ${HPX_STATIC_PARCELPORT_PLUGINS}
  )

  # handle parcelports module to create proper dependencies
  add_subdirectory(libs/full/parcelports)
endif()

set(_hpx_used_parcelport_plugins ${HPX_STATIC_PARCELPORT_PLUGINS})
set(_hpx_used_device_conduit_plugins ${HPX_STATIC_DEVICE_CONDUIT_PLUGINS})

# Checks that no parcelport and no device conduit was registered after the list
# of them was compiled into HPX
function(hpx_check_static_parcelports)
  if(NOT "${HPX_STATIC_PARCELPORT_PLUGINS}" STREQUAL
     "${_hpx_used_parcelport_plugins}"
  )

    hpx_error(
      "HPX_STATIC_PARCELPORT_PLUGINS was changed too late, HPX uses: ${_hpx_used_parcelport_plugins}, the list is now: ${HPX_STATIC_PARCELPORT_PLUGINS}"
    )
  endif()

  if(NOT "${HPX_STATIC_DEVICE_CONDUIT_PLUGINS}" STREQUAL
     "${_hpx_used_device_conduit_plugins}"
  )

    hpx_error(
      "HPX_STATIC_DEVICE_CONDUIT_PLUGINS was changed too late, HPX uses: ${_hpx_used_device_conduit_plugins}, the list is now: ${HPX_STATIC_DEVICE_CONDUIT_PLUGINS}"
    )
  endif()
endfunction()
