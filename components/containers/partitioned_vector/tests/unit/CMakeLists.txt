#  Copyright (c) 2014-2016 Hartmut Kaiser
#  Copyright (c) 2011 Thomas Heller
#
# SPDX-License-Identifier: BSL-1.0
#  Distributed under the Boost Software License, Version 1.0. (See accompanying
#  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    is_iterator_partitioned_vector
    partitioned_vector_view
    partitioned_vector_view_iterator
    partitioned_vector_subview
    coarray
    coarray_all_reduce
    serialization_partitioned_vector
)

set(is_iterator_partitioned_vector_FLAGS COMPONENT_DEPENDENCIES
                                         partitioned_vector
)
set(is_iterator_partitioned_vector_PARAMETERS THREADS_PER_LOCALITY 4)

set(partitioned_vector_view_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(partitioned_vector_view_PARAMETERS THREADS_PER_LOCALITY 4)

set(partitioned_vector_view_iterator_FLAGS COMPONENT_DEPENDENCIES
                                           partitioned_vector
)
set(partitioned_vector_view_iterator_PARAMETERS THREADS_PER_LOCALITY 4)

set(partitioned_vector_subview_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(partitioned_vector_subview_PARAMETERS THREADS_PER_LOCALITY 4)

set(coarray_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(coarray_PARAMETERS THREADS_PER_LOCALITY 4)

set(coarray_all_reduce_FLAGS COMPONENT_DEPENDENCIES partitioned_vector)
set(coarray_all_reduce_PARAMETERS THREADS_PER_LOCALITY 4)

set(serialization_partitioned_vector_FLAGS COMPONENT_DEPENDENCIES
                                           partitioned_vector
)
set(serialization_partitioned_vector_PARAMETERS THREADS_PER_LOCALITY 4)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Components/Containers/PartitionedVector")

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_unit_test(
    "components.partitioned_vector" ${test} ${${test}_PARAMETERS}
  )
endforeach()

# algorithms on a partitioned_vector whose partitions are thrust::device_vector,
# with the Thrust device policy; stdexec can't be compiled by nvcc with MSVC as
# the host compiler (the tests include hpx/modules/thrust.hpp, which may include
# stdexec)
if(HPX_WITH_CUDA
   AND HPX_WITH_THRUST
   AND NOT (MSVC AND CMAKE_CUDA_COMPILER_ID STREQUAL "NVIDIA")
)
  set(device_tests
      partitioned_device_vector_all_of
      partitioned_device_vector_any_of
      partitioned_device_vector_count
      partitioned_device_vector_count_if
      partitioned_device_vector_fill
      partitioned_device_vector_find
      partitioned_device_vector_for_each
      partitioned_device_vector_for_each_n
      partitioned_device_vector_generate
      partitioned_device_vector_is_partitioned
      partitioned_device_vector_is_sorted
      partitioned_device_vector_max_element
      partitioned_device_vector_min_element
      partitioned_device_vector_minmax_element
      partitioned_device_vector_none_of
      partitioned_device_vector_reduce
      partitioned_device_vector_replace
      partitioned_device_vector_transform_reduce
  )

  foreach(test ${device_tests})
    set(sources ${test}.cu)

    source_group("Source Files" FILES ${sources})

    add_hpx_executable(
      ${test}_test INTERNAL_FLAGS
      SOURCES ${sources}
      COMPONENT_DEPENDENCIES partitioned_vector
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Unit/Components/Containers/PartitionedVector"
    )

    # two localities, so that partitions are also on another locality
    add_hpx_unit_test(
      "components.partitioned_vector" ${test}
      LOCALITIES 2
      THREADS_PER_LOCALITY 4
    )
  endforeach()
endif()
