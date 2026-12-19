# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Does what the CMakeLists.txt of HPX does with HPX_WITH_EXTERNAL_MODULES

cmake_minimum_required(VERSION 3.18)
project(HPX NONE)

# project() has set it to this directory
set(HPX_SOURCE_DIR "${HPX_REPOSITORY}")
# the version of HPX, as in its CMakeLists.txt
set(HPX_VERSION)
foreach(part MAJOR MINOR SUBMINOR)
  file(STRINGS "${HPX_SOURCE_DIR}/CMakeLists.txt" line
       REGEX "^set\\(HPX_VERSION_${part} [0-9]+\\)"
  )

  string(REGEX MATCH "[0-9]+" number "${line}")
  list(APPEND HPX_VERSION "${number}")
endforeach()

string(REPLACE ";" "." HPX_VERSION "${HPX_VERSION}")
set(HPX_PACKAGE_NAME HPX)
set(CMAKE_INSTALL_LIBDIR lib)
list(APPEND CMAKE_MODULE_PATH "${HPX_SOURCE_DIR}/cmake")

# this directory may have been configured before
unset(HPX_STATIC_PARCELPORT_PLUGINS CACHE)
unset(HPX_STATIC_DEVICE_CONDUIT_PLUGINS CACHE)

include(HPX_ExternalModules)
foreach(entry ${HPX_WITH_EXTERNAL_MODULES})
  hpx_get_external_modules_dir("${entry}" dir)
  include("${dir}/hpx_external_modules.cmake")
  hpx_check_external_modules("${dir}")
endforeach()

set(HPX_WITH_DISTRIBUTED_RUNTIME ON)
if("${TEST_NAME}" STREQUAL "local_runtime")
  set(HPX_WITH_DISTRIBUTED_RUNTIME OFF)
endif()

set(core_modules)
hpx_add_external_module_directories(core core_modules)
set(full_modules)
hpx_add_external_module_directories(full full_modules)

# without the module parcelports, it needs all of HPX
set(HPX_WITH_DISTRIBUTED_RUNTIME OFF)
include(HPX_ParcelPorts)
if("${TEST_NAME}" STREQUAL "parcelport_too_late")
  set(HPX_STATIC_PARCELPORT_PLUGINS
      parcelport_too_late
      CACHE INTERNAL ""
  )
endif()

hpx_check_static_parcelports()

message(STATUS "configured successfully")
