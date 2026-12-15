# Copyright (c) 2007-2025 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests partitioned_vector_2201 partitioned_vector_constructor_6650
          partitioned_vector_fewer_partitions_than_localities
          partitioned_vector_from_id
)

set(partitioned_vector_2201_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(partitioned_vector_constructor_6650_FLAGS COMPONENT_DEPENDENCIES
                                              partitioned_vector
)
set(partitioned_vector_fewer_partitions_than_localities_FLAGS
    COMPONENT_DEPENDENCIES partitioned_vector
)
set(partitioned_vector_fewer_partitions_than_localities_PARAMETERS LOCALITIES 3)
set(partitioned_vector_from_id_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(partitioned_vector_from_id_PARAMETERS LOCALITIES 2)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Components/Containers/PartitionedVector"
  )

  add_hpx_regression_test(
    "components.partitioned_vector" ${test} ${${test}_PARAMETERS}
  )
endforeach()
