# Copyright (c) 2022-2026 Srinivas Yadav
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# ##############################################################################
# HPX datapar configuration
# ##############################################################################
# (before hpx_option, which would only say that VC isn't one of the values)
if("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "VC")
  hpx_error(
    "The Vc backend was removed, use EVE or STD_EXPERIMENTAL_SIMD instead (HPX_WITH_DATAPAR_BACKEND)"
  )
endif()

# The backends built in addition to the default one (HPX_WITH_DATAPAR_BACKEND),
# for the policies that name them
hpx_option(
  HPX_WITH_DATAPAR_BACKENDS
  STRING
  "Vectorization libraries to build the data-parallel algorithms for in addition to HPX_WITH_DATAPAR_BACKEND, a list of EVE, STD_SIMD, STD_EXPERIMENTAL_SIMD, SVE, RVV, EMULATE; only one of the last four can be used in a build, HPX_WITH_DATAPAR_BACKEND included (default: \"\")"
  ""
  ADVANCED
)

# Set HPX_DATAPAR_BACKENDS to the backends of this build, the default one first,
# and check that they can be used together. Without a default backend there are
# none.
macro(hpx_set_datapar_backends)
  set(HPX_DATAPAR_BACKENDS)
  if(HPX_WITH_DATAPAR_BACKEND AND NOT "${HPX_WITH_DATAPAR_BACKEND}" STREQUAL
                                  "NONE"
  )
    set(HPX_DATAPAR_BACKENDS ${HPX_WITH_DATAPAR_BACKEND}
                             ${HPX_WITH_DATAPAR_BACKENDS}
    )
    list(REMOVE_DUPLICATES HPX_DATAPAR_BACKENDS)
  elseif(HPX_WITH_DATAPAR_BACKENDS AND (NOT DEFINED HPX_WITH_DATAPAR
                                        OR HPX_WITH_DATAPAR)
  )
    hpx_error(
      "HPX_WITH_DATAPAR_BACKENDS=${HPX_WITH_DATAPAR_BACKENDS} needs a default backend, set HPX_WITH_DATAPAR_BACKEND to one of them"
    )
  endif()

  foreach(_hpx_datapar_backend ${HPX_WITH_DATAPAR_BACKENDS})
    if(NOT _hpx_datapar_backend MATCHES
       "^(EVE|STD_SIMD|STD_EXPERIMENTAL_SIMD|SVE|RVV|EMULATE)$"
    )
      hpx_error(
        "HPX_WITH_DATAPAR_BACKENDS: ${_hpx_datapar_backend} isn't one of EVE, STD_SIMD, STD_EXPERIMENTAL_SIMD, SVE, RVV, EMULATE"
      )
    endif()
  endforeach()

  # these have the same interface (std::experimental::simd), and share the
  # traits that use it
  set(_hpx_datapar_ts_backends ${HPX_DATAPAR_BACKENDS})
  list(FILTER _hpx_datapar_ts_backends INCLUDE REGEX
       "^(STD_EXPERIMENTAL_SIMD|SVE|RVV|EMULATE)$"
  )
  list(LENGTH _hpx_datapar_ts_backends _hpx_datapar_ts_backends_count)
  if(_hpx_datapar_ts_backends_count GREATER 1)
    string(REPLACE ";" ", " _hpx_datapar_ts_backends
                   "${_hpx_datapar_ts_backends}"
    )
    hpx_error(
      "The datapar backends ${_hpx_datapar_ts_backends} can't be used in one build (HPX_WITH_DATAPAR_BACKEND and HPX_WITH_DATAPAR_BACKENDS): choose one of STD_EXPERIMENTAL_SIMD, SVE, RVV and EMULATE"
    )
  endif()
endmacro()

# The default backend is the first of these that is supported:
#
# * STD_SIMD (C++26 std::simd), where the standard library has it (the C++
#   standard is checked as well: HPX_WITH_CXX26_SIMD stays in the cache when it
#   is lowered)
# * RVV, on RISC-V only, if the library is at hand (found or fetched) and the
#   vector length is given or, unless cross-compiling, detected (see
#   hpx_check_rvv_default in HPX_SetupRVV)
# * STD_EXPERIMENTAL_SIMD, where the standard library has it, its native packs
#   have more than one lane (with libstdc++ they don't on RISC-V), and it works
#   with the instruction set (with Clang, AVX-512 needs a libstdc++ that
#   supports it)
# * EVE, if it is at hand: found by find_package (Eve_ROOT as a CMake or
#   environment variable, or the prefix paths) or fetched
#   (HPX_WITH_FETCH_EVE=ON), and EVE supports the target (see
#   hpx_check_eve_supported in HPX_SetupEve: an EVE found here is checked here,
#   a fetched one once it is fetched)
# * NONE
#
# RVV, STD_EXPERIMENTAL_SIMD and EVE are chosen only if nothing else was given
# (neither a backend nor HPX_WITH_DATAPAR=OFF).
set(_hpx_datapar_backend_doc
    "Define which vectorization library should be used. Options are: EVE, STD_SIMD (C++26 std::simd), STD_EXPERIMENTAL_SIMD, SVE, RVV, EMULATE, NONE (default: the first one supported of STD_SIMD (with C++26 only), RVV (on RISC-V, if it is found or fetched and the vector length is known), STD_EXPERIMENTAL_SIMD, EVE (if it is found or fetched), NONE)"
)
set(_hpx_datapar_eve_default OFF)
set(_hpx_datapar_rvv_default OFF)
set(_datapar_arch_default "")
set(_hpx_datapar_choose_default OFF)
set(_hpx_datapar_experimental_simd_packs OFF)
if(NOT DEFINED HPX_WITH_DATAPAR_BACKEND AND (NOT DEFINED HPX_WITH_DATAPAR
                                             OR HPX_WITH_DATAPAR)
)
  set(_hpx_datapar_choose_default ON)
  # (TargetArch doesn't detect the target when cross-compiling)
  if("${__target_arch}" STREQUAL "riscv64" OR "${CMAKE_SYSTEM_PROCESSOR}"
                                              MATCHES "^riscv64"
  )
    include(HPX_SetupRVV)
    hpx_check_rvv_default(_hpx_datapar_rvv_default _datapar_arch_default)
  endif()
  if(HPX_WITH_CXX20_EXPERIMENTAL_SIMD)
    # checked with the instruction set HPX will be compiled for: the feature
    # test before didn't know it, and not every libstdc++ supports AVX-512 with
    # Clang
    set(_hpx_datapar_arch_flags "")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      if("${HPX_WITH_DATAPAR_ARCH}" STREQUAL "AVX512")
        set(_hpx_datapar_arch_flags
            "-mavx512f -mavx512cd -mavx512vl -mavx512bw -mavx512dq -mfma"
        )
      elseif("${HPX_WITH_DATAPAR_ARCH}" MATCHES "^(AUTO|native)$")
        set(_hpx_datapar_arch_flags "-march=native")
      endif()
    endif()
    hpx_check_for_cxx20_experimental_simd_packs(
      _hpx_datapar_experimental_simd_packs "${_hpx_datapar_arch_flags}"
    )
  endif()
endif()
if(HPX_WITH_CXX26_SIMD AND HPX_WITH_CXX_STANDARD GREATER_EQUAL 26)
  set(DATAPAR_BACKEND "STD_SIMD")
elseif(_hpx_datapar_rvv_default)
  set(DATAPAR_BACKEND "RVV")
elseif(
  _hpx_datapar_choose_default
  AND HPX_WITH_CXX20_EXPERIMENTAL_SIMD
  AND _hpx_datapar_experimental_simd_packs
)
  set(DATAPAR_BACKEND "STD_EXPERIMENTAL_SIMD")
  if(HPX_WITH_FETCH_EVE AND NOT "EVE" IN_LIST HPX_WITH_DATAPAR_BACKENDS)
    hpx_info(
      "No datapar backend was given, HPX_WITH_FETCH_EVE=ON is ignored as std::experimental::simd is supported. Set HPX_WITH_DATAPAR_BACKEND=EVE to use EVE."
    )
  endif()
else()
  set(DATAPAR_BACKEND "NONE")
  if(_hpx_datapar_choose_default)
    if(EVE_ROOT AND NOT Eve_ROOT)
      set(Eve_ROOT ${EVE_ROOT})
    endif()
    # (find_package reads only eve_ROOT and EVE_ROOT from the environment, and
    # EVE_ROOT only from CMake 3.27 on)
    if(NOT Eve_ROOT AND DEFINED ENV{Eve_ROOT})
      set(Eve_ROOT $ENV{Eve_ROOT})
    elseif(NOT Eve_ROOT AND DEFINED ENV{EVE_ROOT})
      set(Eve_ROOT $ENV{EVE_ROOT})
    endif()
    if(HPX_WITH_FETCH_EVE)
      set(_hpx_datapar_eve_default ON)
    else()
      find_package(eve CONFIG QUIET PATHS ${Eve_ROOT})
      if(eve_FOUND)
        # (HPX_SetupEve finds the target eve::eve already defined: the check of
        # a fetched EVE is there, before EVE is installed with HPX)
        include(HPX_SetupEve)
        hpx_check_eve_supported(
          _hpx_datapar_eve_default LINK_LIBRARIES eve::eve
        )
        # where it was found, for the code using HPX (see HPXConfig.cmake)
        if(_hpx_datapar_eve_default AND NOT Eve_ROOT)
          set(Eve_ROOT
              ${eve_DIR}
              CACHE PATH "Eve base directory"
          )
        endif()
      else()
        hpx_info(
          "No datapar backend was given, std::experimental::simd isn't supported, and EVE wasn't found: the data-parallel algorithms are built without one (HPX_WITH_DATAPAR_BACKEND=NONE). Set Eve_ROOT as a CMake or environment variable to point to an installed EVE, or HPX_WITH_FETCH_EVE=ON to fetch EVE, to use EVE. Set HPX_WITH_DATAPAR_BACKEND (NONE included) to choose a backend without this message."
        )
      endif()
    endif()
    if(_hpx_datapar_eve_default)
      set(DATAPAR_BACKEND "EVE")
    endif()
  endif()
endif()
hpx_option(
  HPX_WITH_DATAPAR_BACKEND STRING "${_hpx_datapar_backend_doc}"
  ${DATAPAR_BACKEND}
  STRINGS "EVE;STD_SIMD;STD_EXPERIMENTAL_SIMD;SVE;RVV;EMULATE;NONE"
)
include(HPX_AddDefinitions)
hpx_set_datapar_backends()

# ##############################################################################
# HPX Eve configuration
# ##############################################################################
if("EVE" IN_LIST HPX_DATAPAR_BACKENDS)
  hpx_option(
    HPX_WITH_FETCH_EVE
    BOOL
    "Use FetchContent to fetch Eve. By default an installed Eve will be used. (default: OFF)"
    OFF
    CATEGORY "Build Targets"
    ADVANCED
  )
  hpx_option(
    HPX_WITH_Eve_TAG
    STRING
    "Eve repository tag, branch or commit (default: a commit known to work, EVE has no release with the NTTP widths HPX uses)"
    "900dab3c6a8601b7af2c5ef35275d7c6dcec45fb"
    CATEGORY "Build Targets"
    ADVANCED
  )

  include(HPX_SetupEve)

  # (as the default backend, EVE is checked there and may have been replaced by
  # NONE)
  hpx_set_datapar_backends()
endif()

if("EVE" IN_LIST HPX_DATAPAR_BACKENDS)
  if(HPX_WITH_FETCH_EVE AND NOT FETCHCONTENT_SOURCE_DIR_EVE)
    # for the version registry (EVE_VERSION isn't maintained); a local source
    # (FETCHCONTENT_SOURCE_DIR_EVE) isn't the tag, its version isn't known
    hpx_add_config_define(HPX_DATAPAR_EVE_TAG "\"${HPX_WITH_Eve_TAG}\"")
  endif()
endif()

# ##############################################################################
# HPX STD_EXPERIMENTAL_SIMD configuration
# ##############################################################################
if("STD_EXPERIMENTAL_SIMD" IN_LIST HPX_DATAPAR_BACKENDS)
  if(NOT HPX_WITH_CXX20_EXPERIMENTAL_SIMD)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=STD_EXPERIMENTAL_SIMD needs a standard library with a complete <experimental/simd>: libstdc++ 11 or later, with GCC 11, Clang 12 or later"
    )
  endif()
endif()

# ##############################################################################
# HPX STD_SIMD configuration (C++26 std::simd)
# ##############################################################################
if("STD_SIMD" IN_LIST HPX_DATAPAR_BACKENDS)
  if(NOT HPX_WITH_CXX26_SIMD OR HPX_WITH_CXX_STANDARD LESS 26)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=STD_SIMD needs C++26 std::simd (<simd>): set HPX_WITH_CXX_STANDARD to 26 and use a standard library that has it (libstdc++ 16 or later on x86)"
    )
  endif()
endif()

# ##############################################################################
# # HPX SVE configuration #
# ##############################################################################
if("SVE" IN_LIST HPX_DATAPAR_BACKENDS)
  hpx_option(
    HPX_WITH_FETCH_SVE
    BOOL
    "Use FetchContent to fetch SVE. By default an installed SVE will be used. (default: OFF)"
    OFF
    CATEGORY "Build Targets"
    ADVANCED
  )
  hpx_option(
    HPX_WITH_SVE_TAG STRING "SVE repository tag or branch" "v0.1.2"
    CATEGORY "Build Targets"
    ADVANCED
  )
  hpx_option(
    HPX_WITH_SVE_LENGTH STRING "SVE length to be used." ""
    CATEGORY "Build Targets"
    ADVANCED
  )

  include(HPX_SetupSVE)
endif()

# ##############################################################################
# HPX RVV configuration (the RISC-V vector extension)
# ##############################################################################
if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
  hpx_option(
    HPX_WITH_FETCH_RVV
    BOOL
    "Use FetchContent to fetch RVV. By default an installed RVV will be used. (default: OFF)"
    OFF
    CATEGORY "Build Targets"
    ADVANCED
  )
  hpx_option(
    HPX_WITH_RVV_TAG STRING "RVV repository tag or branch" "v0.2.0"
    CATEGORY "Build Targets"
    ADVANCED
  )

  # (the flags of the compiler are checked with the instruction set, see below)
  include(HPX_SetupRVV)
endif()

# ##############################################################################
# The backends of this build
# ##############################################################################
if(HPX_DATAPAR_BACKENDS)
  # (a backend may be the default one, so HPX_WITH_DATAPAR=OFF turns it off)
  hpx_option(
    HPX_WITH_DATAPAR BOOL
    "Enable data parallel algorithm support (default: ON)" ON ADVANCED
  )
endif()

if(HPX_DATAPAR_BACKENDS AND HPX_WITH_DATAPAR)
  hpx_add_config_define(HPX_HAVE_DATAPAR)

  # HPX_HAVE_DATAPAR_<backend> for each backend of this build, and
  # HPX_HAVE_DATAPAR_DEFAULT_<backend> for the default one
  set(_hpx_datapar_backend_names ${HPX_DATAPAR_BACKENDS})
  list(TRANSFORM _hpx_datapar_backend_names REPLACE "^EMULATE$" "EMULATION")
  foreach(_hpx_datapar_backend ${_hpx_datapar_backend_names})
    hpx_add_config_define(HPX_HAVE_DATAPAR_${_hpx_datapar_backend})
  endforeach()
  list(GET _hpx_datapar_backend_names 0 _hpx_datapar_backend)
  hpx_add_config_define(HPX_HAVE_DATAPAR_DEFAULT_${_hpx_datapar_backend})

  # one of the backends has the interface of std::experimental::simd
  if(_hpx_datapar_ts_backends)
    hpx_add_config_define(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)
  endif()

  set(_hpx_datapar_additional_backends ${HPX_DATAPAR_BACKENDS})
  list(REMOVE_AT _hpx_datapar_additional_backends 0)
  if(_hpx_datapar_additional_backends)
    string(REPLACE ";" ", " _hpx_datapar_additional_backends
                   "${_hpx_datapar_additional_backends}"
    )
    hpx_info(
      "Using datapar backend: ${HPX_WITH_DATAPAR_BACKEND} (in addition: ${_hpx_datapar_additional_backends})"
    )
  else()
    hpx_info("Using datapar backend: ${HPX_WITH_DATAPAR_BACKEND}")
  endif()
endif()

# ##############################################################################
# Instruction set (and with it the native vector width)
# ##############################################################################
# The instruction set decides the width of the native packs of every backend
# (and what the compiler vectorizes by itself). The width is part of the ABI of
# the datapar code, so HPX and the code using it must be compiled for the same
# instruction set: the flags are public and reach the targets linking to HPX.
# The values offered depend on the target: x86, AArch64 and RISC-V each have
# their own.
#
# Only the backends with packs of the hardware's width need it: the native packs
# of the emulation have a fixed width, and without a backend there are no packs.
set(_hpx_datapar_arch_backends ${HPX_DATAPAR_BACKENDS})
list(FILTER _hpx_datapar_arch_backends INCLUDE REGEX
     "^(EVE|STD_EXPERIMENTAL_SIMD|SVE|RVV)$"
)
if(NOT _hpx_datapar_arch_backends)
  if(HPX_WITH_DATAPAR_ARCH)
    hpx_info(
      "HPX_WITH_DATAPAR_ARCH=${HPX_WITH_DATAPAR_ARCH} is ignored with HPX_WITH_DATAPAR_BACKEND=${HPX_WITH_DATAPAR_BACKEND}"
    )
  endif()
  return()
endif()

set(_datapar_target_arch "${__target_arch}")
if(CMAKE_CROSSCOMPILING AND (NOT _datapar_target_arch OR _datapar_target_arch
                                                         STREQUAL "unknown")
)
  # TargetArch doesn't detect the target when cross-compiling, the toolchain
  # names it
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _datapar_processor)
  if(_datapar_processor MATCHES "^(x86_64|amd64|x64)$")
    set(_datapar_target_arch x86_64)
  elseif(_datapar_processor MATCHES "^(i[3-6]86|x86)$")
    set(_datapar_target_arch i386)
  elseif(_datapar_processor MATCHES "^(aarch64|arm64)")
    set(_datapar_target_arch arm64)
  elseif(_datapar_processor MATCHES "^arm")
    set(_datapar_target_arch arm)
  elseif(_datapar_processor MATCHES "^riscv64")
    set(_datapar_target_arch riscv64)
  endif()
endif()

set(_datapar_arch_x86 OFF)
set(_datapar_arch_aarch64 OFF)
set(_datapar_arch_riscv64 OFF)
if("${_datapar_target_arch}" MATCHES "^(x86_64|i386)$")
  set(_datapar_arch_x86 ON)
  set(_datapar_arch_values SSE2 SSE4.2 AVX AVX2 AVX512 AUTO)
  set(_datapar_arch_description
      "SSE2, SSE4.2, AVX, AVX2, AVX512, AUTO (the widest of these that the CPU and the operating system of the configuring machine support)"
  )
elseif("${_datapar_target_arch}" MATCHES "^(arm|arm64)$" AND CMAKE_SIZEOF_VOID_P
                                                             EQUAL 8
)
  set(_datapar_arch_aarch64 ON)
  if(MSVC)
    # MSVC doesn't compile for SVE
    set(_datapar_arch_values NEON AUTO)
    set(_datapar_arch_description
        "NEON, AUTO (the same, as MSVC doesn't support SVE)"
    )
  else()
    set(_datapar_arch_values
        NEON
        SVE128
        SVE256
        SVE512
        SVE1024
        SVE2048
        AUTO
    )
    set(_datapar_arch_description
        "NEON, SVE128, SVE256, SVE512, SVE1024, SVE2048 (SVE with a fixed vector length in bits), AUTO (SVE with the vector length of the configuring machine if it has SVE, NEON otherwise)"
    )
  endif()
elseif("${_datapar_target_arch}" STREQUAL "riscv64")
  set(_datapar_arch_riscv64 ON)
  set(_datapar_arch_values RVV128 RVV256 RVV512 RVV1024 RVV0_7_1 AUTO)
  set(_datapar_arch_description
      "RVV128, RVV256, RVV512, RVV1024 (the vector extension with a fixed vector length in bits), RVV0_7_1 (its version 0.7.1 with 128 bits, with the RVV backend only), AUTO (the vector extension with the vector length of the configuring machine)"
  )
else()
  set(_datapar_arch_values)
  set(_datapar_arch_description "")
endif()
if(NOT MSVC)
  list(APPEND _datapar_arch_values native)
  if(_datapar_arch_description)
    string(APPEND _datapar_arch_description ", ")
  endif()
  string(APPEND _datapar_arch_description "native (-march=native)")
endif()
if(NOT _datapar_arch_description)
  set(_datapar_arch_description "none for this target")
endif()
string(REPLACE ";" ", " _datapar_arch_values_string "${_datapar_arch_values}")

# (for RVV as the default backend it is known already)
if("RVV" IN_LIST HPX_DATAPAR_BACKENDS AND NOT _hpx_datapar_rvv_default)
  hpx_detect_rvv_arch(_datapar_arch_default)
endif()

hpx_option(
  HPX_WITH_DATAPAR_ARCH
  STRING
  "Instruction set to compile HPX and its dependents for, which sets the native vector width: ${_datapar_arch_description}; empty uses the compiler's default (default: \"\", with RVV the vector length of the configuring machine if it is known)"
  "${_datapar_arch_default}"
  STRINGS ";${_datapar_arch_values}"
  CATEGORY "Build Targets"
  ADVANCED
)

if(HPX_WITH_DATAPAR_ARCH)
  set(_datapar_arch "${HPX_WITH_DATAPAR_ARCH}")
  set(_datapar_arch_flags)
  set(_datapar_arch_eve_assume)

  if(NOT _datapar_arch IN_LIST _datapar_arch_values)
    if(_datapar_arch_values)
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=${_datapar_arch} isn't one of the values for this target (${_datapar_target_arch}): ${_datapar_arch_values_string}"
      )
    else()
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH has no values for this target (${_datapar_target_arch}), leave it empty"
      )
    endif()
  endif()

  if(_datapar_arch STREQUAL "AUTO")
    # AUTO detects the instruction set of the machine running CMake, which isn't
    # necessarily the one running the binaries
    if(CMAKE_CROSSCOMPILING)
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=AUTO can't detect the instruction set of the target when cross-compiling, choose one explicitly"
      )
    endif()
    if(HPX_WITH_BUILD_BINARY_PACKAGE)
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=AUTO would compile a binary package for the instruction set of the build machine, choose one explicitly (or leave it empty)"
      )
    endif()

    if(NOT HPX_INTERNAL_DATAPAR_ARCH_DETECT)
      try_run(
        _datapar_arch_run_result _datapar_arch_compile_result
        "${PROJECT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/config_tests" SOURCES
        "${PROJECT_SOURCE_DIR}/cmake/tests/datapar_arch.cpp"
        CMAKE_FLAGS CXX_STANDARD ${HPX_CXX_STANDARD} CXX_STANDARD_REQUIRED ON
        COMPILE_OUTPUT_VARIABLE _datapar_arch_compile_output
        RUN_OUTPUT_VARIABLE _datapar_arch_detected
      )
      if(NOT _datapar_arch_compile_result OR NOT _datapar_arch_run_result EQUAL
                                             0
      )
        hpx_error(
          "HPX_WITH_DATAPAR_ARCH=AUTO: the detection of the instruction set failed, choose one explicitly\n${_datapar_arch_compile_output}"
        )
      endif()
      string(STRIP "${_datapar_arch_detected}" _datapar_arch_detected)
      set(HPX_INTERNAL_DATAPAR_ARCH_DETECT
          "${_datapar_arch_detected}"
          CACHE INTERNAL ""
      )
    endif()
    set(_datapar_arch "${HPX_INTERNAL_DATAPAR_ARCH_DETECT}")
    if(_datapar_arch STREQUAL "RVV0_7_1")
      # not chosen without being asked for, see hpx_check_rvv_supported
      set(_datapar_rvv_0_7_1
          "HPX_WITH_DATAPAR_ARCH=AUTO: this machine has the version 0.7.1 of the RISC-V vector extension, which is experimental as known CPUs with it sometimes give wrong results"
      )
      if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
        hpx_error(
          "${_datapar_rvv_0_7_1}. Set HPX_WITH_DATAPAR_ARCH=RVV0_7_1 to use it anyway, or leave HPX_WITH_DATAPAR_BACKEND and HPX_WITH_DATAPAR_ARCH empty to do without"
        )
      endif()
      hpx_warn(
        "${_datapar_rvv_0_7_1}: it isn't used. Set HPX_WITH_DATAPAR_BACKEND=RVV and HPX_WITH_DATAPAR_ARCH=RVV0_7_1 to use it anyway"
      )
      set(_datapar_arch)
    elseif(NOT _datapar_arch IN_LIST _datapar_arch_values OR _datapar_arch
                                                             STREQUAL "AUTO"
    )
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=AUTO detected ${_datapar_arch}, which isn't one of the values for this target and compiler, choose one explicitly"
      )
    endif()
    if(_datapar_arch)
      hpx_info(
        "HPX_WITH_DATAPAR_ARCH=AUTO: this machine supports ${_datapar_arch}"
      )
    endif()
  endif()

  if(_datapar_arch STREQUAL "native")
    set(_datapar_arch_flags -march=native)
  elseif(_datapar_arch_x86)
    if(MSVC)
      # MSVC doesn't define the macros of the SSE levels above SSE2 and of FMA,
      # which EVE reads; it takes EVE_ASSUME_... instead
      if(_datapar_arch STREQUAL "SSE2")
        if("${_datapar_target_arch}" STREQUAL "i386")
          set(_datapar_arch_flags /arch:SSE2)
        endif()
      elseif(_datapar_arch STREQUAL "SSE4.2")
        set(_datapar_arch_flags /arch:SSE4.2)
        set(_datapar_arch_eve_assume SSE3 SSSE3 SSE4_1 SSE4_2)
      elseif(_datapar_arch STREQUAL "AVX")
        set(_datapar_arch_flags /arch:AVX)
      elseif(_datapar_arch STREQUAL "AVX2")
        set(_datapar_arch_flags /arch:AVX2)
        set(_datapar_arch_eve_assume FMA3)
      elseif(_datapar_arch STREQUAL "AVX512")
        set(_datapar_arch_flags /arch:AVX512)
        set(_datapar_arch_eve_assume FMA3)
      endif()
    else()
      if(_datapar_arch STREQUAL "SSE2")
        set(_datapar_arch_flags -msse2)
      elseif(_datapar_arch STREQUAL "SSE4.2")
        set(_datapar_arch_flags -msse4.2)
      elseif(_datapar_arch STREQUAL "AVX")
        set(_datapar_arch_flags -mavx)
      elseif(_datapar_arch STREQUAL "AVX2")
        set(_datapar_arch_flags -mavx2 -mfma)
      elseif(_datapar_arch STREQUAL "AVX512")
        # the AVX-512 subsets of Skylake-SP and later, which the backends use
        set(_datapar_arch_flags -mavx512f -mavx512cd -mavx512vl -mavx512bw
                                -mavx512dq -mfma
        )
      endif()
      # 32-bit x86 does the scalar floating-point math on the x87 unit by
      # default (with its excess precision); MSVC uses SSE2 there already
      if("${_datapar_target_arch}" STREQUAL "i386")
        list(APPEND _datapar_arch_flags -mfpmath=sse)
      endif()
    endif()
  elseif(_datapar_arch_aarch64)
    # every AArch64 CPU has NEON, the compilers use it without flags
    if(_datapar_arch MATCHES "^SVE([0-9]+)$")
      set(_datapar_sve_bits ${CMAKE_MATCH_1})
      # the vector length of SVE is chosen by the hardware; the backends need it
      # at compile time, which -msve-vector-bits fixes
      set(_datapar_arch_flags -march=armv8.2-a+sve
                              -msve-vector-bits=${_datapar_sve_bits}
      )
      # the SVE backend fixes its own vector length (its SVE_LEN and its
      # -msve-vector-bits), which has to be the same
      if("SVE" IN_LIST HPX_DATAPAR_BACKENDS AND TARGET SVE::sve)
        get_target_property(
          _datapar_sve_definitions SVE::sve INTERFACE_COMPILE_DEFINITIONS
        )
        if("${_datapar_sve_definitions}" MATCHES "SVE_LEN=([0-9]+)"
           AND NOT CMAKE_MATCH_1 EQUAL _datapar_sve_bits
        )
          hpx_error(
            "HPX_WITH_DATAPAR_ARCH=${_datapar_arch}: the SVE backend uses a vector length of ${CMAKE_MATCH_1} bits, use SVE${CMAKE_MATCH_1} or an SVE backend for ${_datapar_sve_bits} bits (HPX_WITH_SVE_LENGTH with HPX_WITH_FETCH_SVE)"
          )
        endif()
      endif()
    endif()
  endif()

  set(_datapar_rvv_bits)
  if(_datapar_arch_riscv64 AND _datapar_arch MATCHES "^RVV([0-9]+)$")
    set(_datapar_rvv_bits ${CMAKE_MATCH_1})
    # as with SVE, the hardware chooses the vector length: -mrvv-vector-bits=zvl
    # fixes it to the one of -march (zvl<bits>b)
    set(_datapar_arch_flags -march=rv64gcv_zvl${_datapar_rvv_bits}b
                            -mrvv-vector-bits=zvl
    )
  elseif(_datapar_arch STREQUAL "RVV0_7_1")
    if(NOT "RVV" IN_LIST HPX_DATAPAR_BACKENDS)
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=${HPX_WITH_DATAPAR_ARCH}: RVV 0.7.1 is supported by HPX_WITH_DATAPAR_BACKEND=RVV only"
      )
    endif()
    hpx_check_rvv_0_7_1_compiler()
    # the compiler assumes 128 bits, there are no zvl extensions for it
    set(_datapar_rvv_bits 128)
    set(_datapar_arch_flags -march=rv64gc_xtheadvector -mrvv-vector-bits=zvl)
  endif()
  if(_datapar_rvv_bits)
    # an RVV library configured with a vector length of its own (its RVV_LEN and
    # its flags) has to use the same one
    if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
      get_target_property(
        _datapar_rvv_definitions RVV::rvv INTERFACE_COMPILE_DEFINITIONS
      )
      if("${_datapar_rvv_definitions}" MATCHES "RVV_LEN=([0-9]+)"
         AND NOT CMAKE_MATCH_1 EQUAL _datapar_rvv_bits
      )
        hpx_error(
          "HPX_WITH_DATAPAR_ARCH=${_datapar_arch}: the RVV library was configured for a vector length of ${CMAKE_MATCH_1} bits, use RVV${CMAKE_MATCH_1} or an RVV library for ${_datapar_rvv_bits} bits (or HPX_WITH_FETCH_RVV=ON)"
        )
      endif()
    endif()
  endif()

  string(REPLACE ";" " " _datapar_arch_flags_string "${_datapar_arch_flags}")
  if(_datapar_arch_flags)
    # the result is cached, one variable for each instruction set
    include(CheckCXXCompilerFlag)
    string(MAKE_C_IDENTIFIER "${_datapar_arch}" _datapar_arch_id)
    set(_datapar_arch_check HPX_DATAPAR_ARCH_${_datapar_arch_id}_SUPPORTED)
    check_cxx_compiler_flag(
      "${_datapar_arch_flags_string}" ${_datapar_arch_check}
    )
    if(NOT ${_datapar_arch_check})
      hpx_error(
        "HPX_WITH_DATAPAR_ARCH=${_datapar_arch}: the compiler doesn't accept ${_datapar_arch_flags_string}"
      )
    endif()
    foreach(_flag ${_datapar_arch_flags})
      hpx_add_target_compile_option(${_flag} PUBLIC)
    endforeach()
  endif()

  # flags in CMAKE_CXX_FLAGS (for instance -march=haswell) may enable a wider
  # instruction set than the one chosen, which the packs would then use while
  # HPX records and exports the chosen one
  if(_datapar_arch_x86 AND NOT _datapar_arch STREQUAL "native")
    if(_datapar_arch STREQUAL "SSE2")
      set(_datapar_arch_wider "defined(__SSE4_2__) || defined(__AVX__)")
    elseif(_datapar_arch STREQUAL "SSE4.2")
      set(_datapar_arch_wider "defined(__AVX__)")
    elseif(_datapar_arch STREQUAL "AVX")
      set(_datapar_arch_wider "defined(__AVX2__)")
    elseif(_datapar_arch STREQUAL "AVX2")
      set(_datapar_arch_wider "defined(__AVX512F__)")
    else()
      unset(_datapar_arch_wider)
    endif()
    if(_datapar_arch_wider)
      include(CheckCXXSourceCompiles)
      # each configuration the build may use: those of a multi-configuration
      # generator (Visual Studio, Ninja Multi-Config), chosen at build time,
      # else the build type
      get_property(
        _datapar_arch_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG
      )
      if(_datapar_arch_multi_config)
        set(_datapar_arch_configurations ${CMAKE_CONFIGURATION_TYPES})
      elseif(CMAKE_BUILD_TYPE)
        set(_datapar_arch_configurations ${CMAKE_BUILD_TYPE})
      else()
        set(_datapar_arch_configurations "")
      endif()
      if(NOT _datapar_arch_configurations)
        # (one check with CMAKE_CXX_FLAGS alone)
        set(_datapar_arch_configurations "-")
      endif()
      set(_datapar_arch_try_configuration "${CMAKE_TRY_COMPILE_CONFIGURATION}")
      foreach(_datapar_arch_configuration ${_datapar_arch_configurations})
        # the flags of the configuration too (CMAKE_CXX_FLAGS_RELEASE, ...)
        set(_datapar_arch_build_flags "${CMAKE_CXX_FLAGS}")
        if(NOT _datapar_arch_configuration STREQUAL "-")
          string(TOUPPER "${_datapar_arch_configuration}"
                         _datapar_arch_build_type
          )
          string(APPEND _datapar_arch_build_flags
                 " ${CMAKE_CXX_FLAGS_${_datapar_arch_build_type}}"
          )
        endif()
        # the result is cached, one variable for each instruction set and set of
        # flags
        string(MD5 _datapar_arch_flags_hash
                   "${_datapar_arch_build_flags} ${_datapar_arch_flags_string}"
        )
        string(SUBSTRING "${_datapar_arch_flags_hash}" 0 8
                         _datapar_arch_flags_hash
        )
        string(MAKE_C_IDENTIFIER "${_datapar_arch}" _datapar_arch_id)
        set(_datapar_arch_check
            HPX_DATAPAR_ARCH_${_datapar_arch_id}_${_datapar_arch_flags_hash}_NOT_WIDER
        )
        # the check compiles with the flags of the configuration in place of
        # those of its default one
        if(NOT _datapar_arch_configuration STREQUAL "-")
          set(CMAKE_TRY_COMPILE_CONFIGURATION "${_datapar_arch_configuration}")
        endif()
        set(CMAKE_REQUIRED_FLAGS "${_datapar_arch_flags_string}")
        check_cxx_source_compiles(
          "#if ${_datapar_arch_wider}
#error wider instruction set
#endif
int main() { return 0; }"
          ${_datapar_arch_check}
        )
        unset(CMAKE_REQUIRED_FLAGS)
        set(CMAKE_TRY_COMPILE_CONFIGURATION
            "${_datapar_arch_try_configuration}"
        )
        if(NOT ${_datapar_arch_check})
          hpx_error(
            "HPX_WITH_DATAPAR_ARCH=${_datapar_arch}: the compiler flags (${_datapar_arch_build_flags}) enable a wider instruction set, remove those flags or choose the instruction set they enable"
          )
        endif()
      endforeach()
    endif()
  endif()

  if("EVE" IN_LIST HPX_DATAPAR_BACKENDS)
    foreach(_assume ${_datapar_arch_eve_assume})
      hpx_add_target_compile_definition(EVE_ASSUME_${_assume} PUBLIC)
    endforeach()
  endif()

  if(_datapar_arch)
    # for the version registry (with AUTO, the detected instruction set)
    hpx_add_config_define(HPX_HAVE_DATAPAR_ARCH "\"${_datapar_arch}\"")

    hpx_info(
      "Compiling for the instruction set ${_datapar_arch} (${_datapar_arch_flags_string})"
    )
  endif()
endif()

# std::experimental::simd may not work with the instruction set, which can have
# changed since the backend was chosen (and neither the check for the default
# backend nor an explicit choice knows all of the flags)
if("STD_EXPERIMENTAL_SIMD" IN_LIST HPX_DATAPAR_BACKENDS AND HPX_WITH_DATAPAR)
  if(NOT HPX_WITH_DATAPAR_ARCH)
    set(_datapar_arch_flags_string "")
  endif()
  hpx_check_for_cxx20_experimental_simd_arch(
    _hpx_datapar_experimental_simd "${_datapar_arch_flags_string}"
  )
  if(NOT _hpx_datapar_experimental_simd)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=STD_EXPERIMENTAL_SIMD: std::experimental::simd of this standard library doesn't work with ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} and the instruction set of the compiler flags (with Clang, AVX-512 needs a libstdc++ that supports it). Choose another instruction set (HPX_WITH_DATAPAR_ARCH or the compiler flags) or another backend."
    )
  endif()
endif()

# the RVV backend has no packs without a vector length known at compile time
if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
  hpx_check_rvv_supported(${_datapar_arch_flags})
endif()
