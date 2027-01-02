# Copyright (c) 2022 Srinivas Yadav
# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

include(CheckCXXSourceCompiles)

# Whether the source compiles with the flags and include directories given
# (besides those of the user). The result is cached, one variable for each set
# of flags and compiler; a failed check is repeated the next time.
function(hpx_check_rvv_source result source)
  cmake_parse_arguments(_hpx_rvv "" "" "FLAGS;INCLUDE_DIRECTORIES" ${ARGN})
  string(REPLACE ";" " " CMAKE_REQUIRED_FLAGS "${_hpx_rvv_FLAGS}")
  set(CMAKE_REQUIRED_INCLUDES ${_hpx_rvv_INCLUDE_DIRECTORIES})
  string(
    MD5 _hash
        "${CMAKE_CXX_COMPILER} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_CXX_FLAGS} ${CMAKE_REQUIRED_FLAGS} ${CMAKE_REQUIRED_INCLUDES}"
  )
  string(SUBSTRING "${_hash}" 0 8 _hash)
  check_cxx_source_compiles("${source}" ${result}_${_hash})
  if(${result}_${_hash})
    set(${result}
        ON
        PARENT_SCOPE
    )
  else()
    unset(${result}_${_hash} CACHE)
    set(${result}
        OFF
        PARENT_SCOPE
    )
  endif()
endfunction()

# Check what the RVV library needs from the compiler, whatever the flags for the
# instruction set are: called before the library is fetched or searched.
function(hpx_check_rvv_compiler)
  hpx_check_rvv_source(
    HPX_RVV_TARGET
    "#if !defined(__riscv) || __riscv_xlen != 64
#error \"not a 64 bit RISC-V target\"
#endif
int main() { return 0; }"
  )
  if(NOT HPX_RVV_TARGET)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV needs a compiler for 64 bit RISC-V, ${CMAKE_CXX_COMPILER} compiles for another architecture"
    )
  endif()

  # GCC has the fixed vector lengths (-mrvv-vector-bits=zvl) since version 14
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION
                                              VERSION_LESS 14.0
  )
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV needs GCC 14 or later (found ${CMAKE_CXX_COMPILER_VERSION})"
    )
  endif()

  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    hpx_warn(
      "HPX_WITH_DATAPAR_BACKEND=RVV was tested with GCC only (found ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION})"
    )
  endif()

  # the intrinsics in their overloaded form, with the names of their version 1.0
  hpx_check_rvv_source(
    HPX_RVV_INTRINSICS "#include <riscv_vector.h>
vint32m1_t add(vint32m1_t a, vint32m1_t b) { return __riscv_vadd(a, b, 4); }
int main() { return 0; }" FLAGS -march=rv64gcv
  )
  if(NOT HPX_RVV_INTRINSICS)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV needs the intrinsics of the RISC-V vector extension (<riscv_vector.h>), ${CMAKE_CXX_COMPILER} (${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}) doesn't have them or doesn't support -march=rv64gcv"
    )
  endif()
endfunction()

# RVV 0.7.1 (-march=rv64gc_xtheadvector) works with GCC 15 only: GCC 14 fails
# with internal errors, GCC 16 rejects masks for lanes of 16 and more bits.
function(hpx_check_rvv_0_7_1_compiler)
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
     OR CMAKE_CXX_COMPILER_VERSION VERSION_LESS 15.0
     OR CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16.0
  )
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: RVV 0.7.1 needs GCC 15 (found ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION})"
    )
  endif()
endfunction()

# Check that the flags HPX is compiled with select the vector extension and a
# fixed vector length, and that the RVV library compiles with them: called once
# the instruction set is known. The flags come from HPX_WITH_DATAPAR_ARCH (given
# here), from the user, or from an RVV library configured with a vector length.
function(hpx_check_rvv_supported)
  set(_flags ${ARGN})
  get_target_property(_options RVV::rvv INTERFACE_COMPILE_OPTIONS)
  if(_options)
    list(APPEND _flags ${_options})
  endif()

  hpx_check_rvv_source(
    HPX_RVV_VECTOR_EXTENSION
    "#if !defined(__riscv_vector)
#error \"no vector extension\"
#endif
int main() { return 0; }"
    FLAGS ${_flags}
  )
  if(NOT HPX_RVV_VECTOR_EXTENSION)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the compiler flags don't enable the RISC-V vector extension. Set HPX_WITH_DATAPAR_ARCH (RVV128, RVV256, RVV512, RVV1024) to the vector length of the hardware (RVV0_7_1 for RVV 0.7.1), or add -mrvv-vector-bits=zvl and a matching -march or -mcpu to CMAKE_CXX_FLAGS"
    )
  endif()

  hpx_check_rvv_source(
    HPX_RVV_FIXED_LENGTH
    "#if !defined(__riscv_v_fixed_vlen)
#error \"no fixed vector length\"
#endif
int main() { return 0; }"
    FLAGS ${_flags}
  )
  if(NOT HPX_RVV_FIXED_LENGTH)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the compiler flags don't fix the vector length. Set HPX_WITH_DATAPAR_ARCH (RVV128, RVV256, RVV512, RVV1024) to the one of the hardware, or add -mrvv-vector-bits=zvl to CMAKE_CXX_FLAGS (with a -march or -mcpu that names the length, for instance -march=rv64gcv_zvl512b)"
    )
  endif()

  hpx_check_rvv_source(
    HPX_RVV_0_7_1
    "#if !defined(__riscv_xtheadvector)
#error \"not RVV 0.7.1\"
#endif
int main() { return 0; }"
    FLAGS ${_flags}
  )
  # the flags of an RVV library configured with a vector length come last
  if(("${ARGN}" MATCHES "xtheadvector" AND NOT HPX_RVV_0_7_1)
     OR ("${ARGN}" MATCHES "rv64gcv" AND HPX_RVV_0_7_1)
  )
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the RVV library was configured for another version of the vector extension (${_options}) than the one of HPX_WITH_DATAPAR_ARCH (${ARGN}), use one that matches (or HPX_WITH_FETCH_RVV=ON)"
    )
  endif()
  if(HPX_RVV_0_7_1)
    hpx_check_rvv_0_7_1_compiler()
    # The T-Head C920 (SG2042) sometimes compares vectors with the element width
    # of an earlier instruction, which gives wrong results. This was seen only
    # where the compiler had copied memory with vector instructions (of 8 bit
    # elements) before.
    hpx_add_target_compile_option(-mstringop-strategy=scalar PUBLIC)
  endif()

  # the library itself, with packs and masks in one and in several registers
  get_target_property(_include_dirs RVV::rvv INTERFACE_INCLUDE_DIRECTORIES)
  if(NOT _include_dirs)
    set(_include_dirs)
  endif()
  # (keep the build interface directories of a fetched library)
  list(FILTER _include_dirs EXCLUDE REGEX "^\\$<INSTALL_INTERFACE:")
  list(TRANSFORM _include_dirs REPLACE "^\\$<BUILD_INTERFACE:(.*)>$" "\\1")
  if(HPX_RVV_0_7_1)
    # older versions compile as well, but give wrong results
    hpx_check_rvv_source(
      HPX_RVV_LIBRARY_0_7_1
      "#include <rvv/rvv.hpp>
#if !defined(RVV_VERSION_MAJOR)
#error \"no support for RVV 0.7.1\"
#endif
int main() { return 0; }"
      FLAGS ${CMAKE_CXX${HPX_CXX_STANDARD}_STANDARD_COMPILE_OPTION} ${_flags}
      INCLUDE_DIRECTORIES ${_include_dirs}
    )
    if(NOT HPX_RVV_LIBRARY_0_7_1)
      hpx_error(
        "HPX_WITH_DATAPAR_BACKEND=RVV: RVV 0.7.1 needs version 0.2.0 or later of the RVV library, the one in ${_include_dirs} is older"
      )
    endif()
  endif()
  hpx_check_rvv_source(
    HPX_RVV_LIBRARY
    "#include <rvv/rvv.hpp>
namespace ex = rvv::experimental;
template <typename V>
typename V::value_type test(V const& a, V const& b)
{
    return reduce(choose(a < b, a * b + a, b));
}
int main()
{
    using wide = ex::fixed_size_simd<double, ex::native_simd<double>::size() * 2>;
    return static_cast<int>(test(ex::native_simd<float>(1), ex::native_simd<float>(2)) +
        test(ex::native_simd<signed char>(1), ex::native_simd<signed char>(2)) +
        test(wide(1), wide(2)));
}"
    FLAGS ${CMAKE_CXX${HPX_CXX_STANDARD}_STANDARD_COMPILE_OPTION} ${_flags}
    INCLUDE_DIRECTORIES ${_include_dirs}
  )
  if(NOT HPX_RVV_LIBRARY)
    string(REPLACE ";" " " _flags "${CMAKE_CXX_FLAGS};${_flags}")
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the RVV library in ${_include_dirs} doesn't compile with ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} and the flags ${_flags}. The errors are in the log of CMake's checks in ${CMAKE_BINARY_DIR}/CMakeFiles"
    )
  endif()
endfunction()

# Whether the compiler has the intrinsics and compiles for a fixed vector length
# with the flags of the instruction set given (a value of HPX_WITH_DATAPAR_ARCH
# or empty), those of the user, and (unless WITHOUT_LIBRARY is given) those of
# an RVV library configured with a vector length.
function(hpx_check_rvv_fixed_length result arch)
  cmake_parse_arguments(_hpx_rvv "WITHOUT_LIBRARY" "" "" ${ARGN})
  set(_flags)
  if("${arch}" MATCHES "^RVV([0-9]+)$")
    set(_flags -march=rv64gcv_zvl${CMAKE_MATCH_1}b -mrvv-vector-bits=zvl)
  elseif("${arch}" STREQUAL "RVV0_7_1")
    set(_flags -march=rv64gc_xtheadvector -mrvv-vector-bits=zvl)
  elseif("${arch}" STREQUAL "native")
    set(_flags -march=native)
  endif()
  if(TARGET RVV::rvv AND NOT _hpx_rvv_WITHOUT_LIBRARY)
    get_target_property(_options RVV::rvv INTERFACE_COMPILE_OPTIONS)
    if(_options)
      list(APPEND _flags ${_options})
    endif()
  endif()

  hpx_check_rvv_source(
    HPX_RVV_USABLE
    "#if !defined(__riscv) || __riscv_xlen != 64 || !defined(__riscv_v_fixed_vlen)
#error \"no 64 bit RISC-V target with a fixed vector length\"
#endif
#include <riscv_vector.h>
vint32m1_t add(vint32m1_t a, vint32m1_t b) { return __riscv_vadd(a, b, 4); }
int main() { return 0; }"
    FLAGS ${_flags}
  )
  set(${result}
      ${HPX_RVV_USABLE}
      PARENT_SCOPE
  )
endfunction()

# The vector length of this machine in bits, empty if it has no vector extension
# (or one with a length HPX has no value of HPX_WITH_DATAPAR_ARCH for).
function(hpx_measure_rvv_length result)
  set(${result}
      ""
      PARENT_SCOPE
  )
  try_run(
    _run_result _compile_result
    "${PROJECT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/config_tests" SOURCES
    "${PROJECT_SOURCE_DIR}/cmake/tests/rvv_vector_length.cpp"
    COMPILE_DEFINITIONS -march=rv64gcv CXX_STANDARD ${HPX_CXX_STANDARD}
                        CXX_STANDARD_REQUIRED ON
    RUN_OUTPUT_VARIABLE _length
  )
  if(_compile_result
     AND "${_run_result}" STREQUAL "0"
     AND "${_length}" MATCHES "^(128|256|512|1024)$"
  )
    set(${result}
        "${_length}"
        PARENT_SCOPE
    )
  endif()
endfunction()

# The value of HPX_WITH_DATAPAR_ARCH for the vector length of this machine,
# where neither that option nor the flags give one; empty if it isn't known.
# Code for a fixed vector length runs only on hardware with the same one: with
# longer vectors, storing a whole register overwrites the memory behind a pack.
# So there is no length to assume when cross-compiling or building a package.
function(hpx_detect_rvv_arch result)
  set(${result}
      ""
      PARENT_SCOPE
  )
  if(DEFINED HPX_WITH_DATAPAR_ARCH
     OR CMAKE_CROSSCOMPILING
     OR HPX_WITH_BUILD_BINARY_PACKAGE
  )
    return()
  endif()
  hpx_check_rvv_fixed_length(_fixed_length "")
  if(_fixed_length)
    return()
  endif()

  hpx_measure_rvv_length(_length)
  if(_length)
    hpx_info(
      "The vector length of this machine is ${_length} bits, using HPX_WITH_DATAPAR_ARCH=RVV${_length}"
    )
    set(${result}
        "RVV${_length}"
        PARENT_SCOPE
    )
  endif()
endfunction()

# Whether RVV is the default backend on RISC-V (see HPX_SetupDatapar): where the
# library is at hand, the compiler supports it, and the vector length is given
# or detected (the value for HPX_WITH_DATAPAR_ARCH is returned in arch then).
function(hpx_check_rvv_default result arch)
  set(${result}
      OFF
      PARENT_SCOPE
  )
  set(${arch}
      ""
      PARENT_SCOPE
  )

  if(NOT HPX_WITH_FETCH_RVV AND NOT TARGET RVV::rvv)
    # (a library given by the user isn't below the sysroot when cross-compiling,
    # any other one has to be where the toolchain searches packages)
    set(_find_options)
    if(Rvv_ROOT
       OR RVV_ROOT
       OR DEFINED ENV{RVV_ROOT}
    )
      set(_find_options NO_CMAKE_FIND_ROOT_PATH)
    endif()
    find_package(
      RVV
      CONFIG
      QUIET
      PATHS
      ${Rvv_ROOT}
      ${RVV_ROOT}
      ${_find_options}
    )
    if(NOT RVV_FOUND)
      hpx_info(
        "No datapar backend was given and the RVV library wasn't found. Set HPX_WITH_FETCH_RVV=ON to fetch it, or Rvv_ROOT to point to an installed one, to use the RISC-V vector extension."
      )
      return()
    endif()
    # where it was found, for the code using HPX (see HPXConfig.cmake)
    if(NOT Rvv_ROOT)
      set(Rvv_ROOT
          ${RVV_DIR}
          CACHE PATH "RVV base directory"
      )
    endif()
  endif()

  # an RVV library configured with a vector length is the default only on a
  # machine with that length, unless the user's flags give one (AUTO uses the
  # length of the machine whatever they give)
  if((NOT HPX_WITH_DATAPAR_ARCH OR "${HPX_WITH_DATAPAR_ARCH}" STREQUAL "AUTO")
     AND NOT CMAKE_CROSSCOMPILING
     AND NOT HPX_WITH_BUILD_BINARY_PACKAGE
     AND TARGET RVV::rvv
  )
    get_target_property(_definitions RVV::rvv INTERFACE_COMPILE_DEFINITIONS)
    if("${_definitions}" MATCHES "RVV_LEN=([0-9]+)")
      set(_library_length ${CMAKE_MATCH_1})
      set(_user_length OFF)
      if(NOT HPX_WITH_DATAPAR_ARCH)
        hpx_check_rvv_fixed_length(_user_length "" WITHOUT_LIBRARY)
      endif()
      if(NOT _user_length)
        hpx_measure_rvv_length(_length)
        if(NOT "${_length}" STREQUAL "${_library_length}")
          hpx_warn(
            "The RVV library was configured for a vector length of ${_library_length} bits, which isn't the one of this machine: it isn't used as the datapar backend. Set HPX_WITH_FETCH_RVV=ON to fetch the RVV library, or both HPX_WITH_DATAPAR_BACKEND=RVV and HPX_WITH_DATAPAR_ARCH=RVV${_library_length} to use this one anyway."
          )
          return()
        endif()
      endif()
    endif()
  endif()

  hpx_detect_rvv_arch(_arch)
  set(_check_arch "${_arch}${HPX_WITH_DATAPAR_ARCH}")
  if(_check_arch STREQUAL "AUTO")
    # (RVV 1.0 only, the value is detected later, any one will do here)
    if(NOT CMAKE_CROSSCOMPILING AND NOT HPX_WITH_BUILD_BINARY_PACKAGE)
      hpx_measure_rvv_length(_length)
      if(NOT _length)
        hpx_info(
          "The RVV library is available, but it isn't used as the datapar backend: this machine doesn't have the version 1.0 of the RISC-V vector extension."
        )
        return()
      endif()
    endif()
    set(_check_arch RVV128)
  endif()
  hpx_check_rvv_fixed_length(_usable "${_check_arch}")
  if(_usable)
    set(${result}
        ON
        PARENT_SCOPE
    )
    set(${arch}
        "${_arch}"
        PARENT_SCOPE
    )
    return()
  endif()

  hpx_check_rvv_fixed_length(_compiler_supported RVV128)
  if(_compiler_supported)
    hpx_warn(
      "The RVV library is available, but it isn't used as the datapar backend: the vector length isn't known. Set HPX_WITH_DATAPAR_ARCH (RVV128, RVV256, RVV512, RVV1024, or RVV0_7_1 for RVV 0.7.1) to the one of the hardware HPX will run on, it has to be the same."
    )
  else()
    hpx_warn(
      "The RVV library is available, but it isn't used as the datapar backend: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} doesn't support the RISC-V vector extension with a fixed vector length (GCC does since version 14)."
    )
  endif()
endfunction()

if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
  hpx_check_rvv_compiler()
endif()

if(("RVV" IN_LIST HPX_DATAPAR_BACKENDS) AND NOT TARGET RVV::rvv)

  if(RVV_ROOT AND NOT Rvv_ROOT)
    set(Rvv_ROOT
        ${RVV_ROOT}
        CACHE PATH "RVV base directory"
    )
    unset(RVV_ROOT CACHE)
  endif()

  if(HPX_WITH_FETCH_RVV)
    if(FETCHCONTENT_SOURCE_DIR_RVV)
      hpx_info(
        "HPX_WITH_FETCH_RVV=${HPX_WITH_FETCH_RVV}, RVV will be used through CMake's FetchContent and installed alongside HPX (FETCHCONTENT_SOURCE_DIR_RVV=${FETCHCONTENT_SOURCE_DIR_RVV})"
      )
    else()
      hpx_info(
        "HPX_WITH_FETCH_RVV=${HPX_WITH_FETCH_RVV}, RVV will be fetched using CMake's FetchContent and installed alongside HPX (HPX_WITH_RVV_TAG=${HPX_WITH_RVV_TAG})"
      )
    endif()

    # The library gets no vector length of its own (RVV_LENGTH): the flags of
    # HPX_WITH_DATAPAR_ARCH or of the user select it for all of HPX.
    include(FetchContent)
    fetchcontent_declare(
      rvv
      GIT_REPOSITORY https://github.com/TheHPXProject/rvv.git
      GIT_TAG ${HPX_WITH_RVV_TAG}
    )

    fetchcontent_makeavailable(rvv)

    set(Rvv_ROOT ${rvv_SOURCE_DIR})

    install(
      TARGETS rvv
      EXPORT HPXRVVTarget
      COMPONENT core
    )

    install(
      DIRECTORY ${Rvv_ROOT}/include/
      DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
      COMPONENT core
      FILES_MATCHING
      PATTERN "*.hpp"
    )

    export(
      TARGETS rvv
      NAMESPACE RVV::
      FILE "${CMAKE_CURRENT_BINARY_DIR}/lib/cmake/${HPX_PACKAGE_NAME}/HPXRVVTarget.cmake"
    )

    install(
      EXPORT HPXRVVTarget
      NAMESPACE RVV::
      FILE HPXRVVTarget.cmake
      DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}
      COMPONENT cmake
    )

  else()
    if(Rvv_ROOT)
      # (as it is given also when cross-compiling, not below the sysroot)
      find_package(RVV REQUIRED PATHS ${Rvv_ROOT} NO_CMAKE_FIND_ROOT_PATH)
    else()
      hpx_error(
        "Rvv_ROOT not set, HPX_WITH_FETCH_RVV=ON fetches the RVV library instead"
      )
    endif()
  endif()
endif()
