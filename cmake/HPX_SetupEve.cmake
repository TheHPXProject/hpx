# Copyright (c) 2022 Srinivas Yadav
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "EVE") AND NOT TARGET eve::eve)

  # compatibility with older CMake versions
  if(EVE_ROOT AND NOT Eve_ROOT)
    set(Eve_ROOT
        ${EVE_ROOT}
        CACHE PATH "Eve base directory"
    )
    unset(EVE_ROOT CACHE)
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

  else()
    if(Eve_ROOT)
      find_package(eve REQUIRED PATHS ${Eve_ROOT})
    else()
      hpx_error("Eve_ROOT not set")
    endif()
  endif()

  # the EVE headers (kumi) break if windows.h defines min and max as macros
  if(WIN32 AND NOT HPX_FIND_PACKAGE)
    hpx_add_config_cond_define(NOMINMAX)
  endif()
endif()
