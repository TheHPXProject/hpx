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
    FLAGS
    ${_flags}
  )
  if(NOT HPX_RVV_VECTOR_EXTENSION)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the compiler flags don't enable the RISC-V vector extension. Set HPX_WITH_DATAPAR_ARCH (RVV128, RVV256, RVV512, RVV1024) to the vector length of the hardware, or add -mrvv-vector-bits=zvl and a matching -march or -mcpu to CMAKE_CXX_FLAGS"
    )
  endif()

  hpx_check_rvv_source(
    HPX_RVV_FIXED_LENGTH
    "#if !defined(__riscv_v_fixed_vlen)
#error \"no fixed vector length\"
#endif
int main() { return 0; }"
    FLAGS
    ${_flags}
  )
  if(NOT HPX_RVV_FIXED_LENGTH)
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the compiler flags don't fix the vector length. Set HPX_WITH_DATAPAR_ARCH (RVV128, RVV256, RVV512, RVV1024) to the one of the hardware, or add -mrvv-vector-bits=zvl to CMAKE_CXX_FLAGS (with a -march or -mcpu that names the length, for instance -march=rv64gcv_zvl512b)"
    )
  endif()

  # the library itself, with packs and masks in one and in several registers
  get_target_property(_include_dirs RVV::rvv INTERFACE_INCLUDE_DIRECTORIES)
  if(NOT _include_dirs)
    set(_include_dirs)
  endif()
  # (keep the build interface directories of a fetched library)
  list(FILTER _include_dirs EXCLUDE REGEX "^\\$<INSTALL_INTERFACE:")
  list(TRANSFORM _include_dirs REPLACE "^\\$<BUILD_INTERFACE:(.*)>$" "\\1")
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
    FLAGS
    ${CMAKE_CXX${HPX_CXX_STANDARD}_STANDARD_COMPILE_OPTION}
    ${_flags}
    INCLUDE_DIRECTORIES
    ${_include_dirs}
  )
  if(NOT HPX_RVV_LIBRARY)
    string(REPLACE ";" " " _flags "${CMAKE_CXX_FLAGS};${_flags}")
    hpx_error(
      "HPX_WITH_DATAPAR_BACKEND=RVV: the RVV library in ${_include_dirs} doesn't compile with ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} and the flags ${_flags}. The errors are in the log of CMake's checks in ${CMAKE_BINARY_DIR}/CMakeFiles"
    )
  endif()
endfunction()

if("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "RVV")
  hpx_check_rvv_compiler()
endif()

if(("${HPX_WITH_DATAPAR_BACKEND}" STREQUAL "RVV") AND NOT TARGET RVV::rvv)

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
