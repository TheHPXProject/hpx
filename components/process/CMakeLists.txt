# Copyright (c) 2007-2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_DISTRIBUTED_RUNTIME)
  return()
endif()

set(HPX_COMPONENTS
    ${HPX_COMPONENTS} process
    CACHE INTERNAL "list of HPX components"
)

# the component: a child process started on any locality, and the initializer
# that waits for a launched locality to connect (the launching itself is in the
# core module hpx_process)
set(process_headers
    hpx/components/process/child.hpp
    hpx/components/process/export_definitions.hpp
    hpx/components/process/process.hpp
    hpx/components/process/redirect_streams.hpp
    hpx/components/process/server/child.hpp
    hpx/components/process/wait_on_latch.hpp
    hpx/include/process.hpp
)

set(process_sources server/child_component.cpp launch_connecting_locality.cpp
                    process.cpp redirect_streams.cpp
)

add_hpx_component(
  process INTERNAL_FLAGS
  FOLDER "Core/Components/Process"
  INSTALL_HEADERS PREPEND_HEADER_ROOT
  INSTALL_COMPONENT runtime
  HEADER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/include"
  HEADERS ${process_headers}
  PREPEND_SOURCE_ROOT ${HPX_WITH_UNITY_BUILD_OPTION}
  ${HPX_WITH_CXX_MODULES_OPTION}
  SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src"
  SOURCES ${process_sources}
)

target_compile_definitions(process_component PRIVATE HPX_PROCESS_EXPORTS)

add_hpx_pseudo_dependencies(components.process process_component)

# MSVC V1951 exposes ICE compiling this in C++20 module mode
if(HPX_WITH_CXX_MODULES
   AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
   AND (MSVC_VERSION EQUAL 1951)
)
  target_compile_definitions(
    process_component PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
  )
endif()

add_subdirectory(tests)
add_subdirectory(examples)
