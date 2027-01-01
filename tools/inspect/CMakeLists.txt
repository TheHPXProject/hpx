# Copyright (c) 2015-2027 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# This tool depends on Boost.Regex only, not on HPX. It can be built on its own:
#
# cmake -S tools/inspect -B <build directory>
#
if(NOT COMMAND add_hpx_executable)
  cmake_minimum_required(VERSION 3.18)
  project(hpx_inspect CXX)

  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
  endif()

  find_package(Boost 1.71 REQUIRED CONFIG COMPONENTS regex)

  file(GLOB inspect_sources CONFIGURE_DEPENDS
       "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
  )
  add_executable(inspect ${inspect_sources})
  target_compile_features(inspect PRIVATE cxx_std_20)
  target_link_libraries(inspect PRIVATE Boost::regex)
  if(MSVC)
    target_compile_definitions(inspect PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
  return()
endif()

include(HPX_SetupBoostRegex)

# add inspect executable
add_hpx_executable(
  inspect INTERNAL_FLAGS AUTOGLOB NOLIBS FOLDER "Tools/Inspect"
)

target_link_libraries(inspect PRIVATE Boost::regex)
if(MSVC)
  target_compile_definitions(inspect PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# add dependencies to pseudo-target
add_hpx_pseudo_dependencies(tools.inspect inspect)
