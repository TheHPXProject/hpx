# Copyright (c) 2014 Hartmut Kaiser
# Copyright (c) 2011 Bryce Lelbach
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(example_programs 1d_stencil_1 1d_stencil_2 1d_stencil_3 1d_stencil_4
                     1d_stencil_4_parallel
)

if(HPX_WITH_APEX)
  set(example_programs ${example_programs} 1d_stencil_4_repart
                       1d_stencil_4_throttle
  )

  set(1d_stencil_4_repart_PARAMETERS THREADS_PER_LOCALITY 4)
  # the example's defaults (nx 100, np 1000, nt 450) run for over 25 minutes in
  # a Debug build; the test runs the size of 1d_stencil_4, with the APEX
  # policies as they are
  set(1d_stencil_4_throttle_PARAMETERS THREADS_PER_LOCALITY 4 ARGS --nx=10
                                       --np=10 --nt=45
  )
endif()

if(HPX_WITH_EXAMPLES_OPENMP)
  set(example_programs ${example_programs} 1d_stencil_1_omp 1d_stencil_3_omp)
endif()

if(HPX_WITH_DISTRIBUTED_RUNTIME)
  list(
    APPEND
    example_programs
    1d_stencil_5
    1d_stencil_6
    1d_stencil_7
    1d_stencil_8
    1d_stencil_channel
  )
endif()

set(1d_stencil_1_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_2_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_3_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_4_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_4_parallel_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_5_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_6_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_7_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_8_PARAMETERS THREADS_PER_LOCALITY 4)
set(1d_stencil_5_FLAGS COMPONENT_DEPENDENCIES iostreams)
set(1d_stencil_6_FLAGS COMPONENT_DEPENDENCIES iostreams)
set(1d_stencil_7_FLAGS COMPONENT_DEPENDENCIES iostreams)
set(1d_stencil_8_FLAGS COMPONENT_DEPENDENCIES iostreams)

foreach(example_program ${example_programs})

  set(sources ${example_program}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${example_program} INTERNAL_FLAGS
    SOURCES ${sources} ${${example_program}_FLAGS}
    FOLDER "Examples/1D Stencil" ${HPX_WITH_CXX_MODULES_OPTION}
  )

  add_hpx_example_target_dependencies("1d_stencil" ${example_program})

  if(HPX_WITH_TESTS AND HPX_WITH_TESTS_EXAMPLES)
    add_hpx_example_test(
      "1d_stencil" ${example_program} ${${example_program}_PARAMETERS}
    )
  endif()

endforeach()

# 1d_stencil_8 on several localities, over each of the parcelports. The time
# steps exchange single elements, at the end locality 0 fetches all partitions:
# 32 KiB each, with the threshold lowered to let them go through a device
# conduit that moves host memory. The conduit checks first that it reaches a
# locality, until then the parcelport moves the partitions: there have to be
# enough of them. The threads aren't bound, there may be more than cores.
if(HPX_WITH_TESTS
   AND HPX_WITH_TESTS_EXAMPLES
   AND HPX_WITH_DISTRIBUTED_RUNTIME
   AND HPX_WITH_NETWORKING
)
  add_hpx_example_test(
    "1d_stencil"
    1d_stencil_8_localities
    EXECUTABLE
    1d_stencil_8
    PSEUDO_DEPS_NAME
    1d_stencil_8
    LOCALITIES
    4
    THREADS_PER_LOCALITY
    2
    ARGS
    --hpx:bind=none
    --nx=4096
    --np=48
    --hpx:ini=hpx.parcel.conduit_host_threshold=16384
  )
endif()

# the examples running on a GPU (thrust::device_vector partitions)
if((HPX_WITH_CUDA OR HPX_WITH_HIP) AND HPX_WITH_THRUST)
  set(gpu_example_programs 1d_stencil_4_gpu)
  if(HPX_WITH_DISTRIBUTED_RUNTIME)
    list(APPEND gpu_example_programs 1d_stencil_8_gpu)
  endif()

  set(1d_stencil_4_gpu_PARAMETERS THREADS_PER_LOCALITY 4)
  set(1d_stencil_8_gpu_PARAMETERS THREADS_PER_LOCALITY 4)
  set(1d_stencil_8_gpu_FLAGS COMPONENT_DEPENDENCIES iostreams)

  # the examples include thrust headers directly: with modules built as static
  # libraries, hpx_core links hpx_thrust privately and doesn't forward the
  # include directories of rocThrust
  set(gpu_example_dependencies)
  if(HPX_WITH_HIP AND TARGET roc::rocthrust)
    set(gpu_example_dependencies roc::rocthrust)
  endif()

  foreach(example_program ${gpu_example_programs})
    set(sources ${example_program}.cu)

    source_group("Source Files" FILES ${sources})

    add_hpx_executable(
      ${example_program} INTERNAL_FLAGS
      SOURCES ${sources} ${${example_program}_FLAGS}
      DEPENDENCIES ${gpu_example_dependencies}
      FOLDER "Examples/1D Stencil"
    )

    add_hpx_example_target_dependencies("1d_stencil" ${example_program})

    if(HPX_WITH_TESTS AND HPX_WITH_TESTS_EXAMPLES)
      add_hpx_example_test(
        "1d_stencil" ${example_program} ${${example_program}_PARAMETERS}
      )
    endif()
  endforeach()
endif()

if(HPX_WITH_EXAMPLES_OPENMP)
  set_target_properties(
    1d_stencil_1_omp PROPERTIES COMPILE_FLAGS "${OpenMP_CXX_FLAGS}"
  )
  set_target_properties(
    1d_stencil_3_omp PROPERTIES COMPILE_FLAGS "${OpenMP_CXX_FLAGS}"
  )
  if(NOT MSVC)
    set_target_properties(
      1d_stencil_1_omp PROPERTIES LINK_FLAGS "${OpenMP_CXX_FLAGS}"
    )
    set_target_properties(
      1d_stencil_3_omp PROPERTIES LINK_FLAGS "${OpenMP_CXX_FLAGS}"
    )
  endif()
endif()
