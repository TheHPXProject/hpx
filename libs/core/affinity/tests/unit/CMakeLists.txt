# Copyright (c) 2011 Bryce Adelstein-Lelbach
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests parse_affinity_options)

# The synthetic tests require CORE objects and unshifted core indices.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
   AND NOT HPX_TOPOLOGY_WITH_ADDITIONAL_HWLOC_TESTING
   AND NOT HPX_PLATFORM_UC STREQUAL "XEONPHI"
)
  list(APPEND tests first_used_core numa_balanced_affinity
       numa_balanced_thread_counts
  )
endif()

set(parse_affinity_options_PARAMETERS THREADS_PER_LOCALITY 2)
set(numa_balanced_thread_counts_PARAMETERS TIMEOUT 30)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/Affinity"
  )

  add_hpx_unit_test("modules.affinity" ${test} ${${test}_PARAMETERS})
endforeach()

if(TEST tests.unit.modules.affinity.first_used_core)
  set_tests_properties(
    tests.unit.modules.affinity.first_used_core
    PROPERTIES
      ENVIRONMENT
      "HWLOC_XMLFILE=${CMAKE_CURRENT_SOURCE_DIR}/numa_balanced_unequal_cores.xml"
  )
endif()

if(TEST tests.unit.modules.affinity.numa_balanced_affinity)
  set_tests_properties(
    tests.unit.modules.affinity.numa_balanced_affinity
    PROPERTIES ENVIRONMENT "HWLOC_SYNTHETIC=node:2 core:3 pu:2"
  )
endif()

if(TEST tests.unit.modules.affinity.numa_balanced_thread_counts)
  set_tests_properties(
    tests.unit.modules.affinity.numa_balanced_thread_counts
    PROPERTIES ENVIRONMENT "HWLOC_SYNTHETIC=node:4 core:2 pu:2"
  )

  # A synthetic topology can't have cores with different numbers of PUs.
  add_hpx_unit_test(
    "modules.affinity" numa_balanced_unequal_cores
    EXECUTABLE numa_balanced_thread_counts
    PSEUDO_DEPS_NAME numa_balanced_thread_counts
    TIMEOUT 30
  )
  set_tests_properties(
    tests.unit.modules.affinity.numa_balanced_unequal_cores
    PROPERTIES
      ENVIRONMENT
      "HWLOC_XMLFILE=${CMAKE_CURRENT_SOURCE_DIR}/numa_balanced_unequal_cores.xml"
  )
endif()
