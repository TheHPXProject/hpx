# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT (HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_SHM))
  return()
endif()

set(parcelport_shm_headers
    hpx/parcelport_shm/locality.hpp hpx/parcelport_shm/mailbox_transport.hpp
    hpx/parcelport_shm/node_segments.hpp
)

set(parcelport_shm_sources locality.cpp node_segments.cpp parcelport_shm.cpp)

# shm_open and shm_unlink are in librt before glibc 2.34
find_library(HPX_PARCELPORT_SHM_RT_LIBRARY rt)
mark_as_advanced(HPX_PARCELPORT_SHM_RT_LIBRARY)
if(HPX_PARCELPORT_SHM_RT_LIBRARY)
  set(parcelport_shm_dependencies ${HPX_PARCELPORT_SHM_RT_LIBRARY})
endif()

include(HPX_AddModule)
add_hpx_module(
  full parcelport_shm
  GLOBAL_HEADER_GEN ON
  SOURCES ${parcelport_shm_sources}
  HEADERS ${parcelport_shm_headers}
  DEPENDENCIES hpx_core ${parcelport_shm_dependencies}
  MODULE_DEPENDENCIES
    hpx_actions hpx_command_line_handling hpx_parcelset hpx_parcelset_base
    hpx_parcelport_mailbox hpx_plugin_factories
  CMAKE_SUBDIRS tests
)

set(HPX_STATIC_PARCELPORT_PLUGINS
    ${HPX_STATIC_PARCELPORT_PLUGINS} parcelport_shm
    CACHE INTERNAL "" FORCE
)
