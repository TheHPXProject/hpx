# Copyright (c) 2022 Srinivas Yadav
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "SVE") AND NOT TARGET SVE::sve)

  # compatibility with older CMake versions
  if(SVE_ROOT AND NOT Sve_ROOT)
    set(Sve_ROOT
        ${SVE_ROOT}
        CACHE PATH "SVE base directory"
    )
    unset(SVE_ROOT CACHE)
  endif()

  if(HPX_WITH_FETCH_SVE)
    if(FETCHCONTENT_SOURCE_DIR_SVE)
      hpx_info(
        "HPX_WITH_FETCH_SVE=${HPX_WITH_FETCH_SVE}, SVE will be used through CMake's FetchContent and installed alongside HPX (FETCHCONTENT_SOURCE_DIR_SVE=${FETCHCONTENT_SOURCE_DIR_SVE})"
      )
    else()
      hpx_info(
        "HPX_WITH_FETCH_SVE=${HPX_WITH_FETCH_SVE}, SVE will be fetched using CMake's FetchContent and installed alongside HPX (HPX_WITH_Sve_TAG=${HPX_WITH_Sve_TAG})"
      )
    endif()

    set(_sve_length "${HPX_WITH_SVE_LENGTH}")
    if("${_sve_length}" STREQUAL "" AND "${HPX_WITH_DATAPAR_ARCH}" MATCHES
                                        "^SVE([0-9]+)$"
    )
      set(_sve_length ${CMAKE_MATCH_1})
    endif()
    if("${_sve_length}" STREQUAL "")
      hpx_error(
        "When using HPX_WITH_FETCH_SVE, set HPX_WITH_SVE_LENGTH (or HPX_WITH_DATAPAR_ARCH=SVE<bits>) to appropriate length based on the architecture."
      )
    endif()

    # the variable the SVE library reads
    set(SVE_LENGTH "${_sve_length}")

    include(FetchContent)
    fetchcontent_declare(
      sve
      GIT_REPOSITORY https://github.com/TheHPXProject/sve.git
      GIT_TAG ${HPX_WITH_SVE_TAG}
    )

    fetchcontent_makeavailable(sve)

    set(Sve_ROOT ${sve_SOURCE_DIR})

    install(
      TARGETS sve
      EXPORT HPXSVETarget
      COMPONENT core
    )

    install(
      DIRECTORY ${Sve_ROOT}/include/
      DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
      COMPONENT core
      FILES_MATCHING
      PATTERN "*.hpp"
      PATTERN "*.ipp"
    )

    export(
      TARGETS sve
      NAMESPACE SVE::
      FILE "${CMAKE_CURRENT_BINARY_DIR}/lib/cmake/${HPX_PACKAGE_NAME}/HPXSVETarget.cmake"
    )

    install(
      EXPORT HPXSVETarget
      NAMESPACE SVE::
      FILE HPXSVETarget.cmake
      DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}
      COMPONENT cmake
    )

  else()
    if(Sve_ROOT)
      find_package(SVE REQUIRED PATHS ${Sve_ROOT})
    else()
      hpx_error("Sve_ROOT not set")
    endif()
  endif()

  # the datapar algorithms use swap_adjacent and blend_adjacent, which SVE has
  # since ef0711c75c; with an older SVE only the code using them would fail to
  # compile. Look at the headers of the SVE target that was selected, a separate
  # search could find another installation.
  if(TARGET SVE::sve)
    set(_hpx_sve_target SVE::sve)
  else()
    set(_hpx_sve_target sve)
  endif()
  get_target_property(
    _hpx_sve_include_dirs ${_hpx_sve_target} INTERFACE_INCLUDE_DIRECTORIES
  )
  if(NOT _hpx_sve_include_dirs)
    set(_hpx_sve_include_dirs)
  endif()
  # keep the build interface directories of a fetched target
  list(FILTER _hpx_sve_include_dirs EXCLUDE REGEX "^\\$<INSTALL_INTERFACE:")
  list(TRANSFORM _hpx_sve_include_dirs REPLACE "^\\$<BUILD_INTERFACE:(.*)>$"
                                               "\\1"
  )
  # a failed check stops before the unset below, don't reuse its result
  unset(_hpx_sve_header CACHE)
  find_file(
    _hpx_sve_header sve/sve.hpp
    HINTS ${_hpx_sve_include_dirs}
    NO_DEFAULT_PATH
  )
  unset(_hpx_sve_include_dirs)
  unset(_hpx_sve_target)
  if(_hpx_sve_header)
    file(STRINGS "${_hpx_sve_header}" _hpx_sve_blend_adjacent
         REGEX "blend_adjacent"
    )
    if(NOT _hpx_sve_blend_adjacent)
      hpx_error(
        "The SVE library at ${_hpx_sve_header} doesn't provide swap_adjacent and blend_adjacent, update it to TheHPXProject/sve ef0711c75c or newer (or set HPX_WITH_FETCH_SVE=ON)"
      )
    endif()
    unset(_hpx_sve_blend_adjacent)
    # exclusive_scan passes its operation on since b902f5c (before, it always
    # added the lanes); there is no new name to look for, so look for the call
    file(STRINGS "${_hpx_sve_header}" _hpx_sve_exclusive_scan_op
         REGEX "svinsr[(]x[.]vec, init[)][)], op[)]"
    )
    if(NOT _hpx_sve_exclusive_scan_op)
      hpx_error(
        "The SVE library at ${_hpx_sve_header} has an exclusive_scan that ignores its operation, update it to TheHPXProject/sve b902f5c or newer (or set HPX_WITH_FETCH_SVE=ON)"
      )
    endif()
    unset(_hpx_sve_exclusive_scan_op)
    # the scans with the identity of the operation and broadcast_lane, used by
    # the scan kernels, came with v0.1.2
    file(STRINGS "${_hpx_sve_header}" _hpx_sve_broadcast_lane
         REGEX "broadcast_lane"
    )
    if(NOT _hpx_sve_broadcast_lane)
      hpx_error(
        "The SVE library at ${_hpx_sve_header} doesn't provide broadcast_lane and the scans with an identity, update it to TheHPXProject/sve v0.1.2 or newer (or set HPX_WITH_FETCH_SVE=ON)"
      )
    endif()
    unset(_hpx_sve_broadcast_lane)
  else()
    hpx_warn(
      "sve/sve.hpp not found in the include directories of the SVE target, the SVE library can't be checked for swap_adjacent, blend_adjacent, the exclusive_scan fix and broadcast_lane (TheHPXProject/sve v0.1.2 or newer)"
    )
  endif()
  unset(_hpx_sve_header CACHE)
endif()
