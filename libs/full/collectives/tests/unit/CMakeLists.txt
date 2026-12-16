# Copyright (c) 2019-2025 Hartmut Kaiser
# Copyright (c) 2026 Alexander Strack
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
set(tests
    all_gather
    all_gather_sync
    all_reduce
    all_reduce_move_seed
    all_reduce_sync
    all_to_all
    all_to_all_sync
    barrier
    broadcast
    broadcast_component
    broadcast_hierarchical
    broadcast_post
    broadcast_sync
    channel_communicator
    channel_communicator_cache
    collectives_throwing_op
    cross_collective_hierarchical
    cross_collective_hierarchical_mixed
    engine_collectives
    engine_concurrent
    engine_schedules
    engine_throwing_op
    fold
    global_spmd_block
    hierarchical_helpers
    invalid_communicator
    pairwise_all_to_all
    reduce_direct
    remote_latch
    subtree_gather_scatter
)
if(HPX_WITH_NETWORKING)
  set(tests
      ${tests}
      all_gather_hierarchical
      all_reduce_hierarchical
      all_to_all_hierarchical
      barrier_hierarchical
      broadcast_direct
      concurrent_collectives
      exclusive_scan_
      exclusive_scan_hierarchical
      exclusive_scan_sync
      flattened_collective_payloads
      gather
      gather_hierarchical
      gather_sync
      hierarchical_async_nonblocking
      hierarchical_flat_fallback
      inclusive_scan_
      inclusive_scan_hierarchical
      inclusive_scan_sync
      pairwise_all_to_all_dispatch
      reduce
      reduce_hierarchical
      reduce_sync
      scatter
      scatter_hierarchical
      scatter_sync
  )
  if(HPX_COLLECTIVES_SHM_ENABLED)
    set(tests ${tests} engine_shared_memory)
  endif()
  foreach(test ${tests})
    set(${test}_PARAMETERS LOCALITIES 2)
  endforeach()

  # Four localities with arity two give a tree with several levels, so that the
  # non-zero roots are exercised across real localities.
  foreach(
    test
    all_gather_hierarchical
    all_reduce_hierarchical
    all_to_all_hierarchical
    barrier_hierarchical
    broadcast_hierarchical
    engine_collectives
    engine_concurrent
    exclusive_scan_hierarchical
    gather_hierarchical
    hierarchical_async_nonblocking
    inclusive_scan_hierarchical
    reduce_hierarchical
    scatter_hierarchical
  )
    set(${test}_PARAMETERS LOCALITIES 4)
  endforeach()

  if(HPX_COLLECTIVES_SHM_ENABLED)
    set(engine_shared_memory_PARAMETERS LOCALITIES 4)
  endif()

  # Schedule validation runs purely locally with no network communication.
  set(engine_schedules_PARAMETERS LOCALITIES 1)

  # Three localities exercise error propagation across non-trivial peer graphs.
  set(engine_throwing_op_PARAMETERS LOCALITIES 3)

  # Five localities with arity two force an uneven, three-level tree and a
  # serialized intermediate payload hop.
  set(flattened_collective_payloads_PARAMETERS LOCALITIES 5)

  # The flat-vs-tree comparison needs a real tree. Five localities with arity
  # two also exercises an uneven subtree with an intermediate payload hop.
  set(hierarchical_flat_fallback_PARAMETERS LOCALITIES 5)

  # Below three sites the direct exchange collapses into the routed one, so the
  # dispatch has nothing left to choose between.
  set(pairwise_all_to_all_dispatch_PARAMETERS LOCALITIES 3)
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
    FOLDER "Tests/Unit/Modules/Full/Collectives"
  )
  add_hpx_unit_test("modules.collectives" ${test} ${${test}_PARAMETERS})
endforeach()

if(HPX_WITH_NETWORKING)
  set(direct_engine_rerun_tests
      all_gather
      all_gather_sync
      all_reduce
      all_reduce_sync
      all_to_all
      all_to_all_sync
      barrier
      broadcast
      broadcast_sync
      concurrent_collectives
      exclusive_scan_
      exclusive_scan_sync
      gather
      gather_sync
      inclusive_scan_
      inclusive_scan_sync
      reduce
      reduce_sync
      scatter
      scatter_sync
  )

  foreach(test ${direct_engine_rerun_tests})
    add_hpx_unit_test(
      "modules.collectives" ${test}_direct_engine
      EXECUTABLE ${test}
      PSEUDO_DEPS_NAME ${test} ${${test}_PARAMETERS}
      ARGS "--hpx:ini=hpx.lcos.collectives.engine=direct"
    )
  endforeach()
endif()

# Precondition checks (HPX_CONTRACT_ASSERT) need a custom violation handler,
# which is called in fallback mode only. With HPX_WITH_CONTRACTS=OFF or in
# IGNORE mode the checks fall back to HPX_ASSERT and the handler is never
# called.
if(HPX_WITH_CONTRACTS
   AND NOT HPX_WITH_CXX26_CONTRACTS
   AND NOT HPX_WITH_CONTRACTS_MODE STREQUAL "IGNORE"
)
  set(contract_tests contracts_fallback_handler contracts_invalid_communicator)

  foreach(test ${contract_tests})
    source_group("Source Files" FILES ${test}.cpp)

    add_hpx_executable(
      ${test}_test INTERNAL_FLAGS
      SOURCES ${test}.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Unit/Modules/Full/Collectives"
    )

    add_hpx_unit_test("modules.collectives" ${test})
  endforeach()
endif()
