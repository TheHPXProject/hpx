# Copyright (c) 2017 Taeguk Kwon
# Copyright (c) 2017 Google
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(benchmarks
    benchmark_adjacent_difference
    benchmark_chunking_overhead
    benchmark_uninitialized_relocate
    benchmark_inplace_merge
    benchmark_is_heap
    benchmark_is_heap_until
    benchmark_merge
    benchmark_merge_sweep
    benchmark_nth_element
    benchmark_nth_element_parallel
    benchmark_partial_sort
    benchmark_partial_sort_parallel
    benchmark_partition
    benchmark_partition_copy
    benchmark_radix_sort
    benchmark_reduce_deterministic
    benchmark_remove
    benchmark_remove_if
    benchmark_reverse
    benchmark_rotate
    benchmark_scan_algorithms
    benchmark_sort
    benchmark_unique
    benchmark_unique_copy
    foreach_report
    foreach_scaling
    task_size_chunk_size_sweep
    task_size_single_loop
    transform_reduce_scaling
)

if(HPX_WITH_DATAPAR)
  list(
    APPEND
    benchmarks
    benchmark_copy_if
    benchmark_search
    benchmark_search_n
    benchmark_lexicographical_compare
    benchmark_is_sorted
    benchmark_datapar_algorithms
    set_difference_simd
    set_intersection_c1
  )
  set(set_difference_simd_PARAMETERS THREADS_PER_LOCALITY 1 ARGS --size=1024
                                     --iterations=1
  )
  set(set_intersection_c1_PARAMETERS THREADS_PER_LOCALITY 1 ARGS --size=1024
                                     --iterations=1
  )
  # only to see that it runs (the driver is benchmark_datapar_algorithms.hpp,
  # which other libraries use with their executors as well)
  set(benchmark_datapar_algorithms_PARAMETERS
      THREADS_PER_LOCALITY
      4
      ARGS
      --algorithms=all,group4,elements
      --max_exp=12
      --min_runs=1
      --min_time=0
  )
endif()

set(perftest_reports
    foreach_report
    transform_reduce_scaling
    benchmark_is_heap_until
    benchmark_merge
    benchmark_inplace_merge
    benchmark_is_heap
    benchmark_remove
    benchmark_remove_if
    benchmark_partial_sort
    benchmark_partial_sort_parallel
    benchmark_nth_element
    benchmark_nth_element_parallel
)

# foreach_report, future_overhead_report and stream_report were the only
# benchmarks of the earlier performance report, they keep its 50 executions so
# that their results stay comparable
# cmake-format: off
set(foreach_report_perftest_PARAMETERS
    THREADS_PER_LOCALITY 4
    N_EXECUTIONS 50
    --hpx:ini=hpx.thread_queue.init_threads_count=100
    --hpx:queuing=local-priority-fifo-double
    --vector_size=104857
    --work_delay=1
    --chunk_size=0
    --test_count=200
)
# cmake-format: on

set(transform_reduce_scaling_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                                 --test_count=100
)

set(benchmark_is_heap_until_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                                --test_count=100
)

# The default of 2^28 elements takes about a minute per execution, 2^24 elements
# a few seconds
set(benchmark_merge_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                        --vector_size=16777216 --test_count=10
)
# the same for the test, which otherwise runs 100 times with 2^28 elements; the
# Debug configuration keeps its default of 268435 elements (selected when the
# test runs, as multi-configuration generators have no CMAKE_BUILD_TYPE)
set(benchmark_merge_PARAMETERS
    ARGS --vector_size=$<IF:$<CONFIG:Debug>,268435,16777216> --test_count=10
)

# As a test, the sort benchmark sorts fewer and, in the Debug configuration,
# shorter vectors: with its defaults it sorts 1200 vectors of 10^6 elements
set(benchmark_sort_PARAMETERS
    ARGS --vector_size=$<IF:$<CONFIG:Debug>,50000,1000000> --test_count=2
)

set(benchmark_inplace_merge_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                                --test_count=100
)

set(benchmark_is_heap_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                          --test_count=100
)

set(benchmark_remove_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                         --test_count=100
)

set(benchmark_remove_if_perftest_PARAMETERS THREADS_PER_LOCALITY 4
                                            --test_count=100
)

set(benchmark_partial_sort_perftest_PARAMETERS THREADS_PER_LOCALITY 4)

set(benchmark_partial_sort_parallel_perftest_PARAMETERS THREADS_PER_LOCALITY 4)

set(benchmark_nth_element_perftest_PARAMETERS THREADS_PER_LOCALITY 4)

set(benchmark_nth_element_parallel_perftest_PARAMETERS THREADS_PER_LOCALITY 4)

# As a test, the sweep runs only short loops, each once after its warm-up
set(task_size_chunk_size_sweep_PARAMETERS
    THREADS_PER_LOCALITY 4 ARGS --max_work_us=100 --time_per_case_ms=0
    --min_reps=1
)

set(task_size_single_loop_PARAMETERS
    THREADS_PER_LOCALITY
    4
    ARGS
    --elements=16384
    --placements=warm,foreign
    --time_per_case_ms=0
    --min_reps=1
    --max_reps=1
    --warmup_ms=0
)

# each family of algorithms is compiled on its own, so that a change to one
# doesn't change the code measured for the others
set(task_size_single_loop_SOURCES
    task_size_single_loop/loops.hpp
    task_size_single_loop/adjacent_difference.cpp
    task_size_single_loop/all_any_none.cpp
    task_size_single_loop/copy.cpp
    task_size_single_loop/copy_if.cpp
    task_size_single_loop/count.cpp
    task_size_single_loop/data.cpp
    task_size_single_loop/equal.cpp
    task_size_single_loop/factors.cpp
    task_size_single_loop/find.cpp
    task_size_single_loop/lexicographical_compare.cpp
    task_size_single_loop/merge.cpp
    task_size_single_loop/minmax.cpp
    task_size_single_loop/mismatch.cpp
    task_size_single_loop/neighbours.cpp
    task_size_single_loop/partition.cpp
    task_size_single_loop/rates.cpp
    task_size_single_loop/reduce.cpp
    task_size_single_loop/remove.cpp
    task_size_single_loop/replace.cpp
    task_size_single_loop/reverse.cpp
    task_size_single_loop/rotate.cpp
    task_size_single_loop/scan.cpp
    task_size_single_loop/set_operations.cpp
    task_size_single_loop/swap_ranges.cpp
    task_size_single_loop/sweep.cpp
    task_size_single_loop/transform.cpp
    task_size_single_loop/unique.cpp
)

foreach(benchmark ${benchmarks})
  set(sources ${benchmark}.cpp ${${benchmark}_SOURCES})

  source_group("Source Files" FILES ${sources})

  # add example executable
  add_hpx_executable(
    ${benchmark}_test INTERNAL_FLAGS
    SOURCES ${sources}
    EXCLUDE_FROM_ALL ${${benchmark}_FLAGS}
    FOLDER "Benchmarks/Modules/Core/Algorithms"
  )

  add_hpx_performance_test(
    "modules.algorithms" ${benchmark} ${${benchmark}_PARAMETERS}
  )
  if(HPX_WITH_TESTS_RUN_BENCHMARKS AND (${benchmark} IN_LIST perftest_reports))
    add_hpx_performance_report_test(
      "modules.algorithms" ${benchmark}_perftest
      ${${benchmark}_perftest_PARAMETERS}
    )
    set_target_properties(
      ${benchmark}_perftest
      PROPERTIES FOLDER "Benchmarks/Modules/Core/Algorithms/CDashResults"
    )
  endif()
endforeach()

# The factors of the loops (see tools/iteration_factors.py): as a test each loop
# runs a few times only, without checking what it measures
add_hpx_performance_test(
  "modules.algorithms" task_size_single_loop_factors
  EXECUTABLE task_size_single_loop
  PSEUDO_DEPS_NAME task_size_single_loop
  THREADS_PER_LOCALITY 2
  ARGS --factors
       --loops=all
       --executor=shared_suspending_fork_join
       --elements=4096
       --time_per_case_ms=0
       --min_reps=1
       --max_reps=1
       --warmup_ms=0
)

# The loops at other copy rates: again only to see that it runs
add_hpx_performance_test(
  "modules.algorithms" task_size_single_loop_rates
  EXECUTABLE task_size_single_loop
  PSEUDO_DEPS_NAME task_size_single_loop
  THREADS_PER_LOCALITY 4
  ARGS --rates
       --loops=all
       --executor=shared_suspending_fork_join
       --elements=16384
       --time_per_case_ms=0
       --min_reps=1
       --max_reps=1
       --warmup_ms=0
)
