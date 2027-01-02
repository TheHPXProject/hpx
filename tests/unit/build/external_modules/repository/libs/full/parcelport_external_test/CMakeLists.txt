# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT (HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_EXTERNAL_TEST))
  return()
endif()

set(parcelport_external_test_headers
    hpx/parcelport_external_test/parcelport.hpp
)

include(HPX_AddModule)
add_hpx_module(
  full parcelport_external_test
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  SOURCES parcelport_external_test.cpp
  HEADERS ${parcelport_external_test_headers}
  DEPENDENCIES hpx_core
  MODULE_DEPENDENCIES hpx_command_line_handling hpx_parcelset hpx_parcelset_base
                      hpx_plugin_factories
  CMAKE_SUBDIRS tests
)

set(HPX_STATIC_PARCELPORT_PLUGINS
    ${HPX_STATIC_PARCELPORT_PLUGINS} parcelport_external_test
    CACHE INTERNAL "" FORCE
)
