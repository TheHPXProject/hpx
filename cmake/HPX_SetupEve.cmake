# Copyright (c) 2022 Srinivas Yadav
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# EVE as the default backend (see HPX_SetupDatapar) only where it supports the
# target: it knows the instruction set the compiler targets and, unless
# cross-compiling, the configuring machine has it. The instruction set is that
# of the compiler's flags, HPX_WITH_DATAPAR_ARCH only widens it. Where it
# doesn't, the backend is NONE: a fetched EVE is checked before it becomes a
# target of HPX, so that it isn't installed with HPX then.
function(hpx_check_eve_supported result)
  # EVE given as INCLUDE_DIRECTORIES and COMPILE_DEFINITIONS (-D...), or as
  # LINK_LIBRARIES (imported targets only: the check is a project of its own)
  cmake_parse_arguments(
    _hpx_eve "" "" "INCLUDE_DIRECTORIES;COMPILE_DEFINITIONS;LINK_LIBRARIES"
    ${ARGN}
  )
  set(_hpx_eve_args)
  if(_hpx_eve_LINK_LIBRARIES)
    list(APPEND _hpx_eve_args LINK_LIBRARIES ${_hpx_eve_LINK_LIBRARIES})
  endif()
  if(CMAKE_CROSSCOMPILING)
    # (the program returns 1 where EVE only emulates its packs: as a
    # compile-time check it is an error)
    try_compile(
      _hpx_eve_supported
      "${PROJECT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/config_tests"
      SOURCES "${PROJECT_SOURCE_DIR}/cmake/tests/eve_supported.cpp"
      CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${_hpx_eve_INCLUDE_DIRECTORIES}"
      COMPILE_DEFINITIONS
        -DHPX_EVE_SUPPORTED_COMPILE_ONLY
        ${_hpx_eve_COMPILE_DEFINITIONS}
        ${_hpx_eve_args}
        CXX_STANDARD
        ${HPX_CXX_STANDARD}
        CXX_STANDARD_REQUIRED
        ON
    )
  else()
    if(_hpx_eve_COMPILE_DEFINITIONS)
      list(APPEND _hpx_eve_args COMPILE_DEFINITIONS
           ${_hpx_eve_COMPILE_DEFINITIONS}
      )
    endif()
    try_run(
      _hpx_eve_run_result _hpx_eve_compile_result
      "${PROJECT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/config_tests" SOURCES
      "${PROJECT_SOURCE_DIR}/cmake/tests/eve_supported.cpp"
      CMAKE_FLAGS
        "-DINCLUDE_DIRECTORIES=${_hpx_eve_INCLUDE_DIRECTORIES}"
        ${_hpx_eve_args} CXX_STANDARD ${HPX_CXX_STANDARD} CXX_STANDARD_REQUIRED
        ON
    )
    if(_hpx_eve_compile_result AND _hpx_eve_run_result EQUAL 0)
      set(_hpx_eve_supported ON)
    else()
      set(_hpx_eve_supported OFF)
    endif()
  endif()
  if(_hpx_eve_supported)
    hpx_info("EVE supports this target, it is the datapar backend")
  else()
    hpx_info(
      "EVE doesn't support this target (it lacks the API HPX uses, knows no instruction set for it, or this machine doesn't have it), the data-parallel algorithms are built without a backend (HPX_WITH_DATAPAR_BACKEND=NONE)"
    )
    set(HPX_WITH_DATAPAR_BACKEND
        "NONE"
        CACHE STRING "${_hpx_datapar_backend_doc}" FORCE
    )
  endif()
  set(${result}
      ${_hpx_eve_supported}
      PARENT_SCOPE
  )
endfunction()

# Whether HPX defines and installs the target eve::eve (HPXEveTarget.cmake, see
# HPXConfig.cmake): only for an EVE it fetches itself, not for one a parent
# project or find_package defined already. Reset on every configure, so that a
# build directory that fetched EVE before and now takes a parent's eve::eve
# doesn't keep it (the fetch below sets it again).
if(NOT HPX_FIND_PACKAGE)
  set(HPX_WITH_EVE_TARGET_EXPORTED
      OFF
      CACHE INTERNAL ""
  )
endif()

# a parent project's eve::eve, taken where HPX would fetch EVE as the default
# backend: checked as an EVE found by find_package is (see HPX_SetupDatapar)
if(("EVE" IN_LIST HPX_DATAPAR_BACKENDS)
   AND TARGET eve::eve
   AND _hpx_datapar_eve_default
   AND HPX_WITH_FETCH_EVE
   AND NOT HPX_WITH_EVE_TARGET_EXPORTED
   AND NOT HPX_FIND_PACKAGE
)
  get_target_property(_hpx_eve_target eve::eve ALIASED_TARGET)
  if(NOT _hpx_eve_target)
    set(_hpx_eve_target eve::eve)
  endif()
  get_target_property(_hpx_eve_imported ${_hpx_eve_target} IMPORTED)
  if(_hpx_eve_imported)
    hpx_check_eve_supported(_hpx_eve_default_supported LINK_LIBRARIES eve::eve)
  else()
    # A target of the parent project can't be linked to by the check, which is a
    # project of its own: its include directories (those of its build) and
    # definitions are given instead. Where they hold other generator
    # expressions, which the check can't evaluate, EVE isn't the default backend
    # (HPX_WITH_DATAPAR_BACKEND=EVE takes the parent's EVE as given).
    get_target_property(
      _hpx_eve_includes ${_hpx_eve_target} INTERFACE_INCLUDE_DIRECTORIES
    )
    get_target_property(
      _hpx_eve_definitions ${_hpx_eve_target} INTERFACE_COMPILE_DEFINITIONS
    )
    if(NOT _hpx_eve_includes)
      set(_hpx_eve_includes)
    endif()
    if(NOT _hpx_eve_definitions)
      set(_hpx_eve_definitions)
    endif()
    string(REGEX REPLACE "\\$<BUILD_INTERFACE:([^>]*)>" "\\1" _hpx_eve_includes
                         "${_hpx_eve_includes}"
    )
    string(REGEX REPLACE "\\$<INSTALL_INTERFACE:[^>]*>" "" _hpx_eve_includes
                         "${_hpx_eve_includes}"
    )
    list(REMOVE_ITEM _hpx_eve_includes "")
    if("${_hpx_eve_includes};${_hpx_eve_definitions}" MATCHES "\\$<")
      hpx_info(
        "The parent project's eve::eve uses generator expressions the EVE check can't evaluate, the data-parallel algorithms are built without a backend (HPX_WITH_DATAPAR_BACKEND=NONE). Set HPX_WITH_DATAPAR_BACKEND=EVE to use that EVE anyway."
      )
      set(HPX_WITH_DATAPAR_BACKEND
          "NONE"
          CACHE STRING "${_hpx_datapar_backend_doc}" FORCE
      )
      set(_hpx_eve_default_supported OFF)
    else()
      list(TRANSFORM _hpx_eve_definitions PREPEND "-D")
      hpx_check_eve_supported(
        _hpx_eve_default_supported
        INCLUDE_DIRECTORIES ${_hpx_eve_includes}
        COMPILE_DEFINITIONS ${_hpx_eve_definitions}
      )
    endif()
  endif()
endif()

# (the check has replaced the default backend by NONE)
if("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "NONE")
  return()
endif()

if(("EVE" IN_LIST HPX_DATAPAR_BACKENDS) AND NOT TARGET eve::eve)

  # compatibility with older CMake versions
  if(EVE_ROOT AND NOT Eve_ROOT)
    set(Eve_ROOT
        ${EVE_ROOT}
        CACHE PATH "Eve base directory"
    )
    unset(EVE_ROOT CACHE)
  endif()
  # (find_package reads only eve_ROOT and EVE_ROOT from the environment, and
  # EVE_ROOT only from CMake 3.27 on)
  if(NOT Eve_ROOT AND DEFINED ENV{Eve_ROOT})
    set(Eve_ROOT $ENV{Eve_ROOT})
  elseif(NOT Eve_ROOT AND DEFINED ENV{EVE_ROOT})
    set(Eve_ROOT $ENV{EVE_ROOT})
  endif()

  if(HPX_WITH_FETCH_EVE)
    if(FETCHCONTENT_SOURCE_DIR_EVE)
      hpx_info(
        "HPX_WITH_FETCH_EVE=${HPX_WITH_FETCH_EVE}, EVE will be used through CMake's FetchContent and installed alongside HPX (FETCHCONTENT_SOURCE_DIR_EVE=${FETCHCONTENT_SOURCE_DIR_EVE})"
      )
    else()
      hpx_info(
        "HPX_WITH_FETCH_EVE=${HPX_WITH_FETCH_EVE}, EVE will be fetched using CMake's FetchContent and installed alongside HPX (HPX_WITH_Eve_TAG=${HPX_WITH_Eve_TAG})"
      )
    endif()

    set(EVE_USE_PCH OFF)
    set(EVE_BUILD_TEST OFF)
    set(EVE_BUILD_RANDOM OFF)
    set(EVE_BUILD_BENCHMARKS OFF)
    set(EVE_BUILD_DOCUMENTATION OFF)

    include(FetchContent)
    # We only use EVE's headers, through the `eve` INTERFACE target below.
    # SOURCE_SUBDIR points at a path that doesn't exist, so that
    # FetchContent_MakeAvailable doesn't add EVE's own CMakeLists.txt (calling
    # FetchContent_Populate directly is deprecated since CMake 3.30, CMP0169).
    # With FETCHCONTENT_TRY_FIND_PACKAGE_MODE set to ALWAYS,
    # FetchContent_MakeAvailable would take an installed EVE instead and leave
    # eve_SOURCE_DIR unset, so EVE is declared with the mode NEVER (read by
    # FetchContent_Declare); the caller's mode is restored afterwards.
    if(DEFINED FETCHCONTENT_TRY_FIND_PACKAGE_MODE)
      set(_hpx_eve_find_package_mode "${FETCHCONTENT_TRY_FIND_PACKAGE_MODE}")
    endif()
    set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
    fetchcontent_declare(
      eve
      GIT_REPOSITORY https://github.com/jfalcou/eve.git
      GIT_TAG ${HPX_WITH_Eve_TAG}
      SOURCE_SUBDIR _hpx_skip_eve_cmakelists
    )
    if(DEFINED _hpx_eve_find_package_mode)
      set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE "${_hpx_eve_find_package_mode}")
      unset(_hpx_eve_find_package_mode)
    else()
      unset(FETCHCONTENT_TRY_FIND_PACKAGE_MODE)
    endif()

    fetchcontent_makeavailable(eve)
    set(Eve_ROOT ${eve_SOURCE_DIR})

    if(_hpx_datapar_eve_default)
      # (the target of this project defined below can't be linked to by a check)
      hpx_check_eve_supported(
        _hpx_eve_default_supported INCLUDE_DIRECTORIES "${Eve_ROOT}/include"
      )
      if(NOT _hpx_eve_default_supported)
        return()
      endif()
    endif()

    add_library(eve INTERFACE)
    target_include_directories(
      eve SYSTEM INTERFACE $<BUILD_INTERFACE:${Eve_ROOT}/include/>
                           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )

    install(
      TARGETS eve
      EXPORT HPXEveTarget
      COMPONENT core
    )

    install(
      DIRECTORY ${Eve_ROOT}/include/
      DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
      COMPONENT core
      FILES_MATCHING
      PATTERN "*.hpp"
      PATTERN "*.ipp"
    )

    export(
      TARGETS eve
      NAMESPACE eve::
      FILE "${CMAKE_CURRENT_BINARY_DIR}/lib/cmake/${HPX_PACKAGE_NAME}/HPXEveTarget.cmake"
    )

    install(
      EXPORT HPXEveTarget
      NAMESPACE eve::
      FILE HPXEveTarget.cmake
      DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}
      COMPONENT cmake
    )

    add_library(eve::eve ALIAS eve)
    set(HPX_WITH_EVE_TARGET_EXPORTED
        ON
        CACHE INTERNAL ""
    )

  else()
    # Eve_ROOT as a CMake or environment variable, or the prefix paths
    find_package(eve CONFIG QUIET PATHS ${Eve_ROOT})
    if(NOT eve_FOUND)
      hpx_error(
        "Could not find EVE. Set Eve_ROOT as a CMake or environment variable to "
        "point to the EVE root install directory. Alternatively, set "
        "HPX_WITH_FETCH_EVE=ON to fetch EVE using CMake's FetchContent."
      )
    endif()
    # where it was found, for the code using HPX (see HPXConfig.cmake)
    if(NOT Eve_ROOT AND NOT HPX_FIND_PACKAGE)
      set(Eve_ROOT
          ${eve_DIR}
          CACHE PATH "Eve base directory"
      )
    endif()
  endif()
endif()

# the EVE headers (kumi) break if windows.h defines min and max as macros (also
# where eve::eve was defined before, by the default backend's find_package, see
# HPX_SetupDatapar)
if("EVE" IN_LIST HPX_DATAPAR_BACKENDS
   AND WIN32
   AND NOT HPX_FIND_PACKAGE
)
  hpx_add_config_cond_define(NOMINMAX)
endif()
