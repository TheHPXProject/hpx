# Copyright (c) 2026 Fabian C.
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

cmake_minimum_required(VERSION 3.18)
project(hpx_archive_regression LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/install")

# Exercise archive paths containing commas with Clang linker forwarding.
if(APPLE
   OR (WIN32
       AND NOT MINGW
       AND NOT MSVC)
)
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY
      "${CMAKE_CURRENT_BINARY_DIR}/archives,registration"
  )
  set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/install,registration")
endif()
option(HPX_WITH_MODULES_AS_STATIC_LIBRARIES "Build modules as static libraries"
       ON
)
# Exercise absolute install library paths with Apple object modules.
if(APPLE AND NOT HPX_WITH_MODULES_AS_STATIC_LIBRARIES)
  set(CMAKE_INSTALL_LIBDIR
      "${CMAKE_CURRENT_BINARY_DIR}/install-lib,registration"
      CACHE PATH "Library installation directory"
  )
endif()
include(GNUInstallDirs)
set(HPX_WITH_STATIC_LINKING ON)
list(APPEND CMAKE_MODULE_PATH "${HPX_SOURCE_DIR}/cmake")
include(HPX_AddDefinitions)
include(HPX_AddSourceGroup)
include(HPX_AddModule)
# Use the actual module helper without building the HPX runtime.
add_library(hpx_public_flags INTERFACE)
add_library(hpx_private_flags INTERFACE)
add_library(hpx_base_libraries INTERFACE)
add_library(hpx_core STATIC empty.cpp)
add_library(hpx_full STATIC empty.cpp)
target_link_libraries(hpx_full PUBLIC hpx_core)
add_library(hpx_config_registry INTERFACE)
add_subdirectory(first)
add_subdirectory(second)
add_executable(regression main.cpp)
# Separate archives may also be ordinary dependencies of the executable. Object
# modules are already part of the aggregate archives.
if(HPX_WITH_MODULES_AS_STATIC_LIBRARIES)
  target_link_libraries(regression PRIVATE hpx_second hpx_first)
endif()
target_link_libraries(regression PRIVATE hpx_full)
add_executable(core_regression core_main.cpp)
target_link_libraries(core_regression PRIVATE hpx_core)
enable_testing()
add_test(NAME registration COMMAND regression)
add_test(NAME core_registration COMMAND core_regression)

# Exercise the exported aggregate targets as well as the build-tree targets.
install(
  TARGETS hpx_core hpx_full hpx_public_flags hpx_private_flags
          hpx_base_libraries hpx_config_registry
  EXPORT HPXInternalTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(
  EXPORT HPXInternalTargets
  NAMESPACE HPXInternal::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake
)
add_test(NAME install_archives
         COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_CURRENT_BINARY_DIR}"
                 --config "$<CONFIG>"
)
set_tests_properties(
  install_archives PROPERTIES FIXTURES_SETUP installed_archives
)

set(generator_options)
if(CMAKE_GENERATOR_PLATFORM)
  list(APPEND generator_options --build-generator-platform
       "${CMAKE_GENERATOR_PLATFORM}"
  )
endif()
if(CMAKE_GENERATOR_TOOLSET)
  list(APPEND generator_options --build-generator-toolset
       "${CMAKE_GENERATOR_TOOLSET}"
  )
endif()
set(cmake_options)
if(CMAKE_CONFIGURATION_TYPES)
  list(APPEND cmake_options "-DCMAKE_CONFIGURATION_TYPES=$<CONFIG>")
endif()
add_test(
  NAME cmake_install_registration
  COMMAND
    "${CMAKE_CTEST_COMMAND}" --build-and-test
    "${CMAKE_CURRENT_SOURCE_DIR}/consumer"
    "${CMAKE_CURRENT_BINARY_DIR}/consumer" --build-generator
    "${CMAKE_GENERATOR}" ${generator_options} --build-config "$<CONFIG>"
    --build-options
    "-DHPX_TARGETS_FILE=${CMAKE_INSTALL_FULL_LIBDIR}/cmake/HPXInternalTargets.cmake"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_CXX_COMPILER_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
    "-DCMAKE_BUILD_TYPE=$<CONFIG>" ${cmake_options} --test-command
    "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure
)
set_tests_properties(
  cmake_install_registration PROPERTIES FIXTURES_REQUIRED installed_archives
)

# The raw linker flags generated for pkg-config must retain the registration
# too, without loading the same archive twice.
find_program(PKG_CONFIG_EXECUTABLE pkg-config)
# The pkg-config test invokes a compiler with GNU-style driver arguments.
if(PKG_CONFIG_EXECUTABLE AND NOT MSVC)
  set(HPX_VERSION 1.0)
  set(HPX_COMPONENTS "")
  macro(hpx_handle_component_dependencies)

  endmacro()
  include(HPX_GeneratePackageUtils)
  # Traverse the same archive through two paths, as the real HPX package does
  # through its wrapper and initialization libraries.
  add_library(hpx_wrap INTERFACE)
  target_link_libraries(hpx_wrap INTERFACE hpx_full)
  add_library(hpx_pkgconfig_test INTERFACE)
  target_link_libraries(hpx_pkgconfig_test INTERFACE hpx_full hpx_wrap)
  hpx_generate_pkgconfig_from_target(hpx_pkgconfig_test hpx_application TRUE)
  hpx_generate_pkgconfig_from_target(hpx_pkgconfig_test hpx_application FALSE)
  set(pc_file "hpx_application_$<LOWER_CASE:$<CONFIG>>.pc")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${pc_file}"
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
  )

  foreach(tree build install)
    if(tree STREQUAL "build")
      set(pc_dir "${CMAKE_CURRENT_BINARY_DIR}/lib/pkgconfig")
    else()
      set(pc_dir "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig")
    endif()
    add_test(
      NAME pkgconfig_${tree}_registration
      COMMAND
        "${CMAKE_COMMAND}" "-DCXX=${CMAKE_CXX_COMPILER}"
        "-DCXX_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
        "-DPKG_CONFIG_EXECUTABLE=${PKG_CONFIG_EXECUTABLE}" "-DPC_DIR=${pc_dir}"
        "-DCONFIG=$<CONFIG>" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/main.cpp"
        "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/pkgconfig_${tree}${CMAKE_EXECUTABLE_SUFFIX}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_pkgconfig.cmake"
    )
  endforeach()
  set_tests_properties(
    pkgconfig_install_registration PROPERTIES FIXTURES_REQUIRED
                                              installed_archives
  )
endif()
