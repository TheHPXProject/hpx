# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_EXTERNAL_TEST_SETUP)
  hpx_error("hpx_external_modules.cmake was not included")
endif()

set(external_test_headers hpx/external_test/answer.hpp
                          hpx/external_test/macros.hpp
)

set(external_test_sources answer.cpp)

include(HPX_AddModule)
add_hpx_module(
  core external_test
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  SOURCES ${external_test_sources}
  HEADERS ${external_test_headers}
  MACRO_HEADERS hpx/external_test/macros.hpp
  INCLUDE_DIRECTORIES $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party>
  THIRD_PARTY_HEADERS external_test_library.h
  MODULE_DEPENDENCIES hpx_config hpx_futures
  CMAKE_SUBDIRS tests
)

install(
  FILES third_party/external_test_library.h
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  COMPONENT external_test
)
