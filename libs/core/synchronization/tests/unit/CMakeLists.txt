# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    async_rw_mutex
    barrier_cpp20
    binary_semaphore_cpp20
    channel_close
    channel_mpmc_fib
    channel_mpmc_shift
    channel_mpsc_dont_support_close
    channel_mpsc_fib
    channel_mpsc_shift
    channel_spsc_fib
    channel_spsc_shift
    condition_variable
    condition_variable_abort_stress
    condition_variable_interrupted_relock
    condition_variable_late_wakeup
    counting_semaphore
    counting_semaphore_cpp20
    in_place_stop_token
    in_place_stop_token_cb2
    latch_cpp20
    latch_notification
    local_latch
    local_latch_reset
    local_barrier
    local_barrier_count_up
    local_barrier_reset
    local_event
    local_mutex
    sliding_semaphore
    spinlock_pool
    stop_token
    stop_token_cb2
)

# only with the lock verification: an HPX thread that suspends while it holds a
# lock is reported
if(HPX_WITH_VERIFY_LOCKS)
  list(APPEND tests lock_held_while_suspending)
endif()

set(async_rw_mutex_PARAMETERS THREADS_PER_LOCALITY 4)
set(barrier_cpp20_PARAMETERS THREADS_PER_LOCALITY 4)
set(binary_semaphore_cpp20_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_close_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_mpmc_fib_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_mpmc_shift_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_mpsc_dont_support_close_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_mpsc_fib_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_mpsc_shift_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_spsc_fib_PARAMETERS THREADS_PER_LOCALITY 4)
set(channel_spsc_shift_PARAMETERS THREADS_PER_LOCALITY 4)
set(condition_variable_abort_stress_PARAMETERS THREADS_PER_LOCALITY 4)
set(condition_variable_interrupted_relock_PARAMETERS THREADS_PER_LOCALITY 4)
set(condition_variable_late_wakeup_PARAMETERS THREADS_PER_LOCALITY 4)

set(counting_semaphore_PARAMETERS THREADS_PER_LOCALITY 4)
set(counting_semaphore_cpp20_PARAMETERS THREADS_PER_LOCALITY 4)

set(latch_cpp20_PARAMETERS THREADS_PER_LOCALITY 4)
set(latch_notification_PARAMETERS THREADS_PER_LOCALITY 4)
set(local_barrier_PARAMETERS THREADS_PER_LOCALITY 4)
set(local_latch_PARAMETERS THREADS_PER_LOCALITY 4)
set(local_latch_reset_PARAMETERS THREADS_PER_LOCALITY 4)
set(local_event_PARAMETERS THREADS_PER_LOCALITY 4)
set(local_mutex_PARAMETERS THREADS_PER_LOCALITY 4)

set(sliding_semaphore_PARAMETERS THREADS_PER_LOCALITY 4)
set(spinlock_pool_PARAMETERS THREADS_PER_LOCALITY 4)

set(stop_token_cb2_PARAMETERS THREADS_PER_LOCALITY 4)
set(stop_token_PARAMETERS THREADS_PER_LOCALITY 4)

set(in_place_stop_token_cb2_PARAMETERS THREADS_PER_LOCALITY 4)
set(in_place_stop_token_PARAMETERS THREADS_PER_LOCALITY 4)

foreach(test ${tests})

  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/Synchronization"
  )

  add_hpx_unit_test("modules.synchronization" ${test} ${${test}_PARAMETERS})

endforeach()

# HPX_PRE is a no-op when HPX_WITH_CONTRACTS=OFF or native contracts are absent.
# Fallback IGNORE uses HPX_ASSERT, which does not call the contract handler.
if(HPX_WITH_CONTRACTS AND HPX_WITH_CXX26_CONTRACTS)
  set(contract_tests
      barrier_arrive_contract_violation
      barrier_ctor_contract_violation
      channel_mpmc_ctor_contract_violation
      channel_mpsc_ctor_contract_violation
      channel_mpsc_dont_support_close_ctor_contract_violation
      channel_spsc_ctor_contract_violation
      channel_spsc_dont_support_close_ctor_contract_violation
      latch_arrive_and_wait_contract_violation
      latch_count_down_contract_violation
      latch_ctor_contract_violation
  )
elseif(HPX_WITH_CONTRACTS AND NOT HPX_WITH_CONTRACTS_MODE STREQUAL "IGNORE")
  set(contract_tests barrier_fallback_handler channel_fallback_handler
                     latch_fallback_handler
  )
  set(barrier_fallback_handler_PARAMETERS THREADS_PER_LOCALITY 4)
  set(channel_fallback_handler_PARAMETERS THREADS_PER_LOCALITY 4)
  set(latch_fallback_handler_PARAMETERS THREADS_PER_LOCALITY 4)
endif()

foreach(test ${contract_tests})
  source_group("Source Files" FILES ${test}.cpp)

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${test}.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/Synchronization"
  )

  # without the checks some of the calls would block forever
  add_hpx_unit_test(
    "modules.synchronization" ${test} ${${test}_PARAMETERS} TIMEOUT 60
  )
endforeach()

if(HPX_WITH_CXX_MODULES AND ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "Clang"))
  # Clang (last tested version is v22.1.8) crashes compiling the following tests
  # when C++ module support is enabled.
  set(failing_clang_tests async_rw_mutex)
  foreach(test ${failing_clang_tests})
    target_compile_definitions(
      ${test}_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endforeach()
endif()

if(HPX_WITH_COMPILE_ONLY_TESTS)
  # add compile time tests
  set(compile_tests)

  if(HPX_WITH_FAIL_COMPILE_TESTS)
    set(fail_compile_tests fail_compile_mutex_move fail_compile_spinlock_move
                           fail_compile_spinlock_no_backoff_move
    )
    foreach(fail_compile_test ${fail_compile_tests})
      set(${fail_compile_test}_FLAGS FAILURE_EXPECTED)
    endforeach()

    set(compile_tests ${compile_tests} ${fail_compile_tests})
  endif()

  foreach(compile_test ${compile_tests})
    set(sources ${compile_test}.cpp)

    add_hpx_unit_compile_test(
      "modules.synchronization" ${compile_test}
      SOURCES ${sources} ${${compile_test}_FLAGS}
      FOLDER "Tests/Unit/Modules/Core/Synchronization/CompileOnly"
    )

  endforeach()

endif()

# ##############################################################################
set(subdirs shared_mutex range_mutex)

# add sub directories
foreach(subdir ${subdirs})
  add_hpx_pseudo_target(tests.unit.modules.synchronization.${subdir})
  add_subdirectory(${subdir})
  add_hpx_pseudo_dependencies(
    tests.unit.modules.synchronization
    tests.unit.modules.synchronization.${subdir}
  )
endforeach()
