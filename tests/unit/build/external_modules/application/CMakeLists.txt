# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Uses an HPX that was built with the modules in the directory repository

cmake_minimum_required(VERSION 3.18)
project(external_modules_application CXX)

find_package(HPX REQUIRED)

if(NOT HPX_EXTERNAL_TEST_SETUP)
  message(FATAL_ERROR "find_package(HPX) didn't include HPX_SetupExternalTest")
endif()

if(HPX_WITH_CXX_MODULES)
  set(CMAKE_CXX_SCAN_FOR_MODULES ON)
  # CMake uses imported C++ modules only from targets that are linked directly
  set(hpx_cxx_module_targets HPXInternal::hpx_core_module)
  if(TARGET HPXInternal::hpx_full_module)
    list(APPEND hpx_cxx_module_targets HPXInternal::hpx_full_module)
  endif()
endif()

add_executable(external_modules_application main.cpp)
target_link_libraries(
  external_modules_application PRIVATE HPX::hpx HPX::wrap_main
                                       ${hpx_cxx_module_targets}
)

enable_testing()
add_test(NAME external_modules_application COMMAND external_modules_application)
