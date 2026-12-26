# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests multiple_init multiple_init_2918 reentrant_stop shutdown_hang_6699
          unhandled_exception_582
)

set(unhandled_exception_582_PARAMETERS THREADS_PER_LOCALITY 1)

if(HPX_WITH_NETWORKING)
  set(tests ${tests} multiple_init_distributed)
  # MPI can't be initialized again after it was finalized, which rules out the
  # MPI, LCI, and LCW parcelports
  set(multiple_init_distributed_PARAMETERS LOCALITIES 2 PARCELPORTS gasnet tcp)

  set(tests ${tests} multiple_init_slow_shutdown)
  set(multiple_init_slow_shutdown_PARAMETERS LOCALITIES 2 PARCELPORTS tcp)
endif()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} dijkstra_termination_timeout_bound)
  set(dijkstra_termination_timeout_bound_FLAGS DEPENDENCIES process_component)
  add_hpx_executable(
    dijkstra_termination_timeout_bound_worker INTERNAL_FLAGS
    SOURCES dijkstra_termination_timeout_bound_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )
  set(dijkstra_termination_timeout_bound_PARAMETERS
      RUN_SERIAL TIMEOUT 120
      --launch=$<TARGET_FILE:dijkstra_termination_timeout_bound_worker>
  )
endif()

# localities that connect at runtime receive actions while they still start
if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} early_parcels_connecting_locality)

  set(early_parcels_connecting_locality_FLAGS DEPENDENCIES process_component)

  add_hpx_executable(
    early_parcels_connecting_locality_worker INTERNAL_FLAGS
    SOURCES early_parcels_connecting_locality_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )

  # Each launch is given 60 s to connect (see the test). With a single thread
  # the console doesn't send the lookups fast enough to hit the window in which
  # a worker doesn't run its thread manager yet.
  set(early_parcels_connecting_locality_PARAMETERS
      THREADS_PER_LOCALITY 4 RUN_SERIAL TIMEOUT 600
      --launch=$<TARGET_FILE:early_parcels_connecting_locality_worker>
  )
endif()

if(HPX_WITH_FORCE_DISCONNECT)
  set(tests ${tests} dijkstra_termination_disconnected_locality_7474
            dijkstra_termination_disconnected_localities_7474
  )

  set(dijkstra_termination_disconnected_locality_7474_FLAGS DEPENDENCIES
                                                            process_component
  )
  add_hpx_executable(
    dijkstra_termination_disconnected_locality_7474_worker INTERNAL_FLAGS
    SOURCES dijkstra_termination_disconnected_locality_7474_worker.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )
  set(dijkstra_termination_disconnected_locality_7474_PARAMETERS
      RUN_SERIAL
      --launch=$<TARGET_FILE:dijkstra_termination_disconnected_locality_7474_worker>
  )
  set(dijkstra_termination_disconnected_localities_7474_FLAGS DEPENDENCIES
                                                              process_component
  )
  set(dijkstra_termination_disconnected_localities_7474_PARAMETERS
      RUN_SERIAL
      --launch=$<TARGET_FILE:dijkstra_termination_disconnected_locality_7474_worker>
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" ${test} ${${test}_PARAMETERS}
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      ${test}_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endforeach()

if(HPX_WITH_FORCE_DISCONNECT)
  add_dependencies(
    dijkstra_termination_disconnected_locality_7474_test
    dijkstra_termination_disconnected_locality_7474_worker
  )

  add_dependencies(
    dijkstra_termination_disconnected_localities_7474_test
    dijkstra_termination_disconnected_locality_7474_worker
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      dijkstra_termination_disconnected_locality_7474_worker
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endif()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  add_dependencies(
    early_parcels_connecting_locality_test
    early_parcels_connecting_locality_worker
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      early_parcels_connecting_locality_worker
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endif()

if(HPX_WITH_NETWORKING)
  set(sources startup_exception_8070.cpp)
  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    startup_exception_8070_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )

  # MSVC before V1944 was not tested compiling this in C++20 module mode
  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      startup_exception_8070_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_startup_loc0
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    TIMEOUT 60
    ARGS "--phase=startup" "--failing-locality=0"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_startup_loc1
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    TIMEOUT 60
    ARGS "--phase=startup" "--failing-locality=1"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_registration_loc0
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    PARCELPORTS tcp
    TIMEOUT 60
    ARGS "--phase=registration" "--failing-locality=0"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_registration_loc1
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    PARCELPORTS tcp
    TIMEOUT 60
    ARGS "--phase=registration" "--failing-locality=1"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_optional_registration
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    PARCELPORTS tcp
    TIMEOUT 60
    ARGS "--phase=optional-registration"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_pre_startup_loc0
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    TIMEOUT 60
    ARGS "--phase=pre-startup" "--failing-locality=0"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_exception_8070_pre_startup_loc1
    EXECUTABLE startup_exception_8070
    PSEUDO_DEPS_NAME startup_exception_8070
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    TIMEOUT 60
    ARGS "--phase=pre-startup" "--failing-locality=1"
  )
endif()

# Startup decode-error regressions (Addresses #8278). The decode hook is
# HPX_DEBUG-only; sequential includes an injected-error run, and off tests the
# disabled injection path. Disable the tests in non-Debug configurations.
get_property(_hpx_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

if(HPX_WITH_NETWORKING AND (_hpx_multi_config OR CMAKE_BUILD_TYPE STREQUAL
                                                 "Debug")
)
  if(NOT TARGET startup_decode_error_injection_test)
    add_hpx_executable(
      startup_decode_error_injection_test INTERNAL_FLAGS
      SOURCES startup_decode_error_injection.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
    )
  endif()

  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      startup_decode_error_injection_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_decode_error_injection_sequential
    EXECUTABLE startup_decode_error_injection
    PSEUDO_DEPS_NAME startup_decode_error_injection
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    PARCELPORTS tcp
    TIMEOUT 400
    ARGS "--startup-mode=sequential"
         "--hpx:ini=hpx.startup.inject_decode_error!=1"
  )
  if(HPX_WITH_PARCELPORT_TCP)
    set_tests_properties(
      tests.regressions.modules.runtime_distributed.distributed.tcp.startup_decode_error_injection_sequential
      PROPERTIES DISABLED "$<NOT:$<CONFIG:Debug>>"
    )
  endif()

  add_hpx_regression_test(
    "modules.runtime_distributed" startup_decode_error_injection_off
    EXECUTABLE startup_decode_error_injection
    PSEUDO_DEPS_NAME startup_decode_error_injection
    LOCALITIES 2
    THREADS_PER_LOCALITY 2
    PARCELPORTS tcp
    TIMEOUT 120
    ARGS "--startup-mode=off"
  )
  if(HPX_WITH_PARCELPORT_TCP)
    set_tests_properties(
      tests.regressions.modules.runtime_distributed.distributed.tcp.startup_decode_error_injection_off
      PROPERTIES DISABLED "$<NOT:$<CONFIG:Debug>>"
    )
  endif()
endif()

# a component created on another locality from a CUDA (or HIP) translation unit;
# stdexec can't be compiled by nvcc with MSVC as the host compiler
if(HPX_WITH_NETWORKING
   AND (HPX_WITH_CUDA OR HPX_WITH_HIP)
   AND NOT (MSVC AND CMAKE_CUDA_COMPILER_ID STREQUAL "NVIDIA")
)
  set(sources create_component_nvcc.cu)
  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    create_component_nvcc_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Full/RuntimeDistributed"
  )

  add_hpx_regression_test(
    "modules.runtime_distributed" create_component_nvcc LOCALITIES 2
  )
endif()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  add_dependencies(
    dijkstra_termination_timeout_bound_test
    dijkstra_termination_timeout_bound_worker
  )

  if(HPX_WITH_CXX_MODULES
     AND (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
     AND (MSVC_VERSION LESS 1944)
  )
    target_compile_definitions(
      dijkstra_termination_timeout_bound_worker
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endif()
