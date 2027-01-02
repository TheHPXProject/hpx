# Copyright (c) 2014-2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# add subdirectories
set(subdirs detail util)

foreach(subdir ${subdirs})
  add_hpx_pseudo_target(tests.unit.modules.algorithms.${subdir})
  add_subdirectory(${subdir})
  add_hpx_pseudo_dependencies(
    tests.unit.modules.algorithms tests.unit.modules.algorithms.${subdir}
  )
endforeach()

# add tests
set(tests
    adjacentdifference
    adjacentfind
    adjacentfind_binary
    all_of
    any_of
    contiguous_iterators
    copy
    copyif_random
    copyif_forward
    copyif_exception
    copyif_bad_alloc
    copyn
    count
    countif
    destroy
    destroyn
    distance
    ends_with
    equal
    equal_binary
    exception_list_elements
    exclusive_scan
    exclusive_scan2
    exclusive_scan_exception
    exclusive_scan_bad_alloc
    exclusive_scan_validate
    fill
    fill_memset
    filln
    find
    find_last
    find_last_if
    find_last_if_not
    findend
    findfirstof
    findfirstof_binary
    findif
    findifnot
    foreach
    foreach_executors
    foreach_prefetching
    foreach_scheduler
    foreachn
    foreachn_exception
    foreachn_bad_alloc
    for_each_index
    for_loop
    for_loop_exception
    for_loop_induction
    for_loop_induction_async
    for_loop_n
    for_loop_n_strided
    for_loop_reduction
    for_loop_reduction_async
    for_loop_strided
    for_loop_strided_chunk_size
    generate
    generaten
    heap_operations
    is_heap
    is_heap_until
    iota
    includes
    includes_adaptive
    inclusive_scan
    inclusive_scan_exception
    inplace_merge
    is_partitioned
    is_sorted
    is_sorted_until
    iterator_customizations
    lexicographical_compare
    make_heap
    make_heap_bands
    max_element
    merge
    merge_move_iterator
    min_element
    minmax_element
    minmax_element_copies
    mismatch
    mismatch_binary
    move
    move_only_elements
    nth_element
    none_of
    one_core_results
    parallel_sort
    partial_sort
    partial_sort_copy
    partition
    partition_copy
    partition_sizes
    proxy_inputs
    radix_sort
    reduce_
    reduce_by_key
    reduce_deterministic
    remove
    remove1
    remove2
    remove_if
    remove_if1
    remove_large
    remove_copy
    remove_copy_if
    replace
    replace_if
    replace_copy
    replace_copy_if
    reverse
    reverse_copy
    rotate
    rotate_copy
    rotate_parts
    search
    search_n
    set_difference
    set_intersection
    set_operations_chunks
    set_symmetric_difference
    set_union
    shared_elements
    shift_left
    shift_parts
    shift_right
    sort
    sort_by_key
    sort_paths
    sort_exceptions
    stable_partition
    stable_sort
    stable_sort_exceptions
    starts_with
    swapranges
    task_executors
    transform
    transform_binary
    transform_binary2
    transform_exclusive_scan
    transform_inclusive_scan
    transform_reduce
    transform_reduce_binary
    transform_reduce_binary_exception
    transform_reduce_binary_bad_alloc
    uninitialized_copy
    uninitialized_copyn
    uninitialized_default_construct
    uninitialized_default_constructn
    uninitialized_fill
    uninitialized_filln
    uninitialized_move
    uninitialized_moven
    uninitialized_parts
    uninitialized_relocate_backward
    uninitialized_relocate
    uninitialized_relocaten
    uninitialized_value_construct
    uninitialized_value_constructn
    unique
    unique_copy
)

if(HPX_WITH_CXX17_STD_EXECUTION_POLICES)
  set(tests ${tests} foreach_std_policies)
endif()

set(sender_tests
    adjacentdifference_sender
    adjacentfind_sender
    all_of_sender
    any_of_sender
    copy_sender
    copy_if_sender
    copyn_sender
    count_sender
    countif_sender
    destroy_sender
    destroyn_sender
    ends_with_sender
    equal_sender
    equal_binary_sender
    exclusive_scan_sender
    fill_sender
    filln_sender
    find_sender
    findend_sender
    findfirstof_sender
    findif_sender
    findifnot_sender
    foreach_sender
    foreachn_sender
    for_loop_induction_sender
    for_loop_n_sender
    for_loop_n_strided_sender
    for_loop_reduction_sender
    for_loop_sender
    for_loop_strided_induction_sender
    for_loop_strided_sender
    generate_sender
    generaten_sender
    inclusive_scan_sender
    inplace_merge_sender
    is_heap_sender
    is_heap_until_sender
    includes_sender
    is_partitioned_sender
    is_sorted_sender
    is_sorted_until_sender
    lexicographical_compare_sender
    make_heap_sender
    max_element_sender
    merge_sender
    min_element_sender
    minmax_element_sender
    mismatch_sender
    mismatch_binary_sender
    move_sender
    none_of_sender
    nth_element_extended_sender
    nth_element_sender
    partial_sort_copy_sender
    partial_sort_extended_sender
    partial_sort_sender
    partition_copy_sender
    partition_sender
    reduce_by_key_sender
    reduce_sender
    remove_sender
    remove_copy_sender
    remove_if_sender
    replace_sender
    replace_if_sender
    replace_copy_sender
    replace_copy_if_sender
    reverse_sender
    reverse_copy_sender
    rotate_sender
    rotate_copy_sender
    search_n_sender
    search_sender
    scan_partitioner_sender
    sender_algorithm_contracts
    set_difference_sender
    set_intersection_sender
    set_symmetric_difference_sender
    set_union_sender
    shift_left_sender
    shift_right_sender
    sort_by_key_sender
    sort_sender
    stable_partition_sender
    stable_sort_sender
    starts_with_sender
    swapranges_sender
    transform_exclusive_scan_sender
    transform_inclusive_scan_sender
    transform_sender
    transform_binary_sender
    transform_binary2_sender
    transform_reduce_sender
    transform_reduce_binary_sender
    uninitialized_copy_sender
    uninitialized_copyn_sender
    uninitialized_default_construct_sender
    uninitialized_default_constructn_sender
    uninitialized_fill_sender
    uninitialized_filln_sender
    uninitialized_move_sender
    uninitialized_moven_sender
    uninitialized_relocate_sender
    uninitialized_relocate_backward_sender
    uninitialized_relocaten_sender
    uninitialized_value_construct_sender
    uninitialized_value_constructn_sender
    unique_sender
)

set(tests ${tests} ${sender_tests})

foreach(test ${tests})
  set(sources ${test}.cpp)

  set(${test}_PARAMETERS THREADS_PER_LOCALITY 4)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Core/Algorithms")

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  target_link_libraries(
    ${test}_test PRIVATE hpx_iterator_support_test_utilities
  )

  add_hpx_unit_test(
    "modules.algorithms.algorithms" ${test} ${${test}_PARAMETERS}
  )
endforeach()

if(HPX_WITH_CXX_MODULES AND (CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
  # Clang (last tested version is v23.1.6) crashes compiling the following tests
  # when C++ module support is enabled.
  set(failing_clang_tests
      copy_if_sender
      foreach_sender
      lexicographical_compare_sender
      max_element_sender
      merge_sender
      min_element_sender
      move_sender
      partial_sort_sender
      partition_copy_sender
      reduce_by_key_sender
      replace_if_sender
      search_sender
      set_difference_sender
      set_intersection_sender
      shift_right_sender
  )
  foreach(test ${failing_clang_tests})
    target_compile_definitions(
      ${test}_test PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endforeach()
endif()

# Contract precondition violation tests for the sorting/heap algorithm family
# (nth_element, partial_sort, partial_sort_copy, is_heap, is_heap_until,
# make_heap, sort_by_key). Each of these deliberately calls the algorithm with
# an out-of-order iterator argument that violates its HPX_PRE precondition.
# Under native C++26 contracts the precondition check aborts before the
# (otherwise unsafe) algorithm body runs; without native contracts (or with
# HPX_WITH_CONTRACTS=OFF) HPX_PRE is a no-op and the call would fall through
# into undefined behavior unrelated to contracts. These tests are therefore only
# built and run when contracts are enabled and native contracts are available,
# mirroring the gating used by libs/core/contracts/tests/unit/CMakeLists.txt.
if(HPX_WITH_CONTRACTS AND HPX_WITH_CXX26_CONTRACTS)
  set(contract_violation_tests
      nth_element_contract_violation
      partial_sort_contract_violation
      partial_sort_copy_contract_violation
      is_heap_contract_violation
      is_heap_until_contract_violation
      make_heap_contract_violation
      sort_by_key_contract_violation
  )

  foreach(test ${contract_violation_tests})
    set(${test}_PARAMETERS FAILURE_EXPECTED)

    source_group("Source Files" FILES ${test}.cpp)

    add_hpx_executable(
      ${test}_test INTERNAL_FLAGS
      SOURCES ${test}.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Unit/Modules/Core/Algorithms"
    )

    add_hpx_unit_test(
      "modules.algorithms.algorithms" ${test} ${${test}_PARAMETERS}
    )
  endforeach()
endif()
