# Copyright (c) 2014-2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests)

if(HPX_WITH_DATAPAR)
  set(tests
      ${tests}
      adjacentfind_datapar
      adjacentdifference_datapar
      adjacent_find_first_of_kernel_datapar
      adjacentdifference_kernel_datapar
      datapar_zip_iterator_guard
      all_of_datapar
      any_of_datapar
      copy_datapar
      copyif_datapar
      copyn_datapar
      count_datapar
      count_auto_datapar
      count_kernel_datapar
      countif_datapar
      counting_iterator_packs_datapar
      destroy_datapar
      equal_binary_datapar
      equal_datapar
      equal_mismatch_kernel_datapar
      exceptions_compare_datapar
      exceptions_datapar
      exceptions_modify_datapar
      exceptions_numeric_datapar
      fill_datapar
      fill_kernel_datapar
      algorithms_backend_datapar
      loops_backend_datapar
      policy_datapar_backend_datapar
      iteration_cost_backend_datapar
      filln_datapar
      find_datapar
      find_if_kernel_datapar
      find_kernel_datapar
      find_last_datapar
      findend_datapar
      findfirstof_datapar
      findif_datapar
      findifnot_datapar
      foreach_datapar
      foreach_datapar_zipiter
      foreachn_datapar
      for_each_index_datapar
      for_loop_datapar
      generate_datapar
      generaten_datapar
      iota_datapar
      iterator_customizations_datapar
      is_heap_datapar
      is_heap_until_datapar
      is_partitioned_datapar
      is_sorted_datapar
      is_sorted_until_datapar
      lexicographical_compare_datapar
      merge_datapar
      merge_datapar_fixed_size
      merge_datapar_par
      merge_datapar_par_simd_task
      merge_datapar_par_task
      merge_datapar_seq
      merge_datapar_task
      min_max_element_kernel_datapar
      mismatch_binary_datapar
      mismatch_datapar
      multiple_backends_datapar
      non_contiguous_iterators_datapar
      none_of_datapar
      order_kernel_datapar
      order_kernel_datapar_double
      order_kernel_datapar_int
      order_kernel_datapar_uint8
      partition_copy_datapar
      reduce_datapar
      reduce_deterministic_kernel_datapar
      reduce_kernel_datapar
      remove_datapar
      remove_if_datapar
      remove_if_datapar_float
      remove_if_datapar_int
      replace_copy_if_datapar
      replace_copy_datapar
      replace_datapar
      reverse_datapar
      replace_if_datapar
      replace_kernel_datapar
      scan_datapar
      scalar_identity_projection_datapar
      scan_kernel_datapar
      search_datapar
      search_kernel_datapar
      search_n_datapar
      swap_ranges_datapar
      simd_safe_comparisons_datapar
      transform_binary_datapar
      transform_binary2_datapar
      transform_datapar
      transform_kernel_datapar
      transform_reduce_datapar
      transform_reduce_binary_datapar
      unique_datapar
      unique_copy_datapar
      vector_pack_permute_datapar
      unique_kernel_datapar
      vector_pack_traits_datapar
      volatile_iterator_datapar
      wrapped_comparators_datapar
      zip_iterator_datapar
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  set(${test}_PARAMETERS THREADS_PER_LOCALITY 4)

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Core/Algorithms/Datapar"
  )

  add_hpx_unit_test(
    "modules.algorithms.datapar_algorithms" ${test} ${${test}_PARAMETERS}
  )
endforeach()
