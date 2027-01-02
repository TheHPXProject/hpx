# Copyright (c) 2014-2025 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    auto_chunk_size_8484
    chunk_size_larger_than_count
    chunk_size_variable_regression
    count_3646
    empty_range_value_initialized
    fill_executor_5016
    findfirstof_more_searched_for
    find_proxy_support
    for_each_annotated_function
    for_each_on_main_thread
    for_loop_2281
    for_loop_5735
    for_loop_with_auto_chunk_size
    guided_chunk_size_8115
    guided_chunk_size_scan_merge
    includes_chunk_boundary
    includes_empty_ranges
    is_sorted_until_chunk_boundary
    make_heap_pow2
    merge_auto_chunk_size_8878
    minimal_findend
    mismatch_differently_sized_ranges
    named_chunk_functions_8886
    num_cores
    partial_sort_early_return
    partial_sort_throwing_comparator
    prefetching_iterator
    ranges_distinct_sentinel_8003
    ranges_distinct_sentinel_8129
    reduce_3641
    reduce_with_auto_chunk_size
    reverse_rotate_copy_result
    rotate_7861
    scan_auto_chunk_size_8483
    scan_different_inits
    scan_non_commutative
    scan_shortlength
    search_larger_2nd_range
    search_zerolength
    set_operations_3442
    set_operations_8064
    set_operations_8637
    sort_depth_limit_fallback
    spin_sort_throwing_comparator
    stable_merge_2964
    stable_sort_raw_buffer
    static_chunker_2282
    transform_inclusive_scan_4786
    transform_inclusive_scan_4787
    transform_set_intersection_result
    ranges_facilities
)

if(HPX_WITH_DATAPAR)
  list(APPEND tests counting_iterator_datapar for_each_datapar)
endif()

set(rotate_7861_PARAMETERS THREADS_PER_LOCALITY 2)

foreach(test ${tests})
  set(sources ${test}.cpp)

  if(NOT DEFINED ${test}_PARAMETERS)
    set(${test}_PARAMETERS THREADS_PER_LOCALITY 4)
  endif()

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL ${${test}_FLAGS}
    FOLDER "Tests/Regressions/Modules/Core/Algorithms/"
  )

  target_link_libraries(
    ${test}_test PRIVATE hpx_iterator_support_test_utilities
  )

  add_hpx_regression_test("modules.algorithms" ${test} ${${test}_PARAMETERS})
endforeach()
