# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Writes the header with the iteration factors that replace HPX's defaults,
# those of the file HPX_WITH_ITERATION_FACTORS_FILE (none if it is empty). The
# file is a CMake script that sets HPX_ITERATION_FACTORS_COPY_BYTES_PER_NS, the
# copy rate the factors were measured with (HPX's built-in one), and
# HPX_ITERATION_FACTORS, a list of <name>=<num>/<den>. The names are those of
# the constants in the two iteration_factors.hpp.
function(hpx_setup_iteration_factors output)
  set(HPX_ITERATION_FACTORS)
  set(HPX_ITERATION_FACTORS_COPY_BYTES_PER_NS)
  set(HPX_ITERATION_FACTORS_COUNT 0)
  set(HPX_ITERATION_FACTORS_ENTRIES)

  if(HPX_WITH_ITERATION_FACTORS_FILE)
    set(factors_file "${HPX_WITH_ITERATION_FACTORS_FILE}")
    if(NOT IS_ABSOLUTE "${factors_file}")
      set(factors_file "${CMAKE_SOURCE_DIR}/${factors_file}")
    endif()
    if(NOT EXISTS "${factors_file}" OR IS_DIRECTORY "${factors_file}")
      hpx_error(
        "HPX_WITH_ITERATION_FACTORS_FILE: there is no file ${factors_file}"
      )
    endif()

    # configure again if the file changes
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS "${factors_file}"
    )
    include("${factors_file}")

    # the factors belong to a rate
    file(
      STRINGS
      "${HPX_SOURCE_DIR}/libs/core/execution/src/task_size_chunk_size_defaults.cpp"
      built_in_rate
      REGEX "constexpr std::size_t default_copy_bytes_per_ns = [0-9]+;"
    )
    if(NOT "${built_in_rate}" MATCHES "= ([0-9]+)")
      hpx_error("There is no default_copy_bytes_per_ns to compare with")
    endif()
    set(built_in_rate "${CMAKE_MATCH_1}")
    if(NOT "${HPX_ITERATION_FACTORS_COPY_BYTES_PER_NS}" STREQUAL
       "${built_in_rate}"
    )
      hpx_error(
        "${factors_file}: the factors were measured with a copy rate of "
        "'${HPX_ITERATION_FACTORS_COPY_BYTES_PER_NS}' bytes per ns, HPX's is "
        "${built_in_rate}: measure them again"
      )
    endif()

    # the constants whose factor can be replaced
    set(include_dir
        "${HPX_SOURCE_DIR}/libs/core/algorithms/include/hpx/parallel"
    )
    file(READ "${include_dir}/algorithms/iteration_factors.hpp" header)
    file(READ "${include_dir}/datapar/iteration_factors.hpp" datapar_header)
    string(REGEX MATCHALL "factor_or\\([ \n]*\"[a-z_0-9]+\"" names
                 "${header}${datapar_header}"
    )
    list(TRANSFORM names REPLACE "factor_or\\([ \n]*\"([a-z_0-9]+)\"" "\\1")

    set(seen)
    foreach(entry IN LISTS HPX_ITERATION_FACTORS)
      if(NOT "${entry}" MATCHES
         "^([a-z_0-9]+)=([1-9][0-9]?[0-9]?)/([1-9][0-9]?[0-9]?)$"
      )
        hpx_error(
          "${factors_file}: '${entry}' is not <name>=<num>/<den> with numbers "
          "from 1 to 999"
        )
      endif()
      set(name "${CMAKE_MATCH_1}")
      set(num "${CMAKE_MATCH_2}")
      set(den "${CMAKE_MATCH_3}")
      if(NOT name IN_LIST names)
        string(REPLACE ";" ", " known "${names}")
        hpx_error(
          "${factors_file}: HPX has no iteration factor '${name}', it has: "
          "${known}"
        )
      endif()
      if(name IN_LIST seen)
        hpx_error("${factors_file}: '${name}' is given twice")
      endif()
      list(APPEND seen "${name}")
      string(APPEND HPX_ITERATION_FACTORS_ENTRIES
             "\n            configured_factor{\"${name}\", ${num}, ${den}},"
      )
    endforeach()
    list(LENGTH seen HPX_ITERATION_FACTORS_COUNT)
    if(seen)
      # (the braces of the array in std::array)
      set(HPX_ITERATION_FACTORS_ENTRIES "{${HPX_ITERATION_FACTORS_ENTRIES}}")
    endif()
    hpx_info(
      "Using ${HPX_ITERATION_FACTORS_COUNT} iteration factors from ${factors_file}"
    )
  endif()

  hpx_configure_if_changed(
    INPUT
      "${HPX_SOURCE_DIR}/libs/core/algorithms/cmake/templates/configured_iteration_factors.hpp.in"
    OUTPUT "${output}"
    CONFIGURE_ARGS @ONLY
  )
endfunction()
