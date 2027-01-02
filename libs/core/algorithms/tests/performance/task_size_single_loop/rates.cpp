//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/thread.hpp>
#include <hpx/version.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    namespace {

        namespace factors = hpx::experimental::iteration_factors;

        struct rate_times
        {
            std::size_t rate;
            std::size_t cores = 0;
            std::vector<double> times = {};
        };

        void set_rate(std::size_t const rate)
        {
            auto defaults = ex::detail::get_task_size_chunk_size_defaults();
            defaults.copy_bytes_per_ns = rate;
            ex::detail::set_task_size_chunk_size_defaults(defaults);
        }

        // A constant of iteration_factors.hpp and the loops that may run with
        // it. A loop with a datapar kernel is in two of them.
        struct constant
        {
            std::string_view name;
            factors::iteration_cost cost;
            std::vector<std::string_view> loops;
        };

        std::vector<constant> constants()
        {
            return {
                {"count", factors::count, {"count", "count_coin"}},
                {"find", factors::find,
                    {"find", "all_of", "any_of", "none_of"}},
                {"find_last", factors::find_last, {"find_last"}},
                {"adjacent_find", factors::adjacent_find, {"adjacent_find"}},
                {"is_partitioned", factors::is_partitioned, {"is_partitioned"}},
                {"is_heap", factors::is_heap, {"is_heap"}},
                {"make_heap", factors::make_heap, {"make_heap"}},
                {"replace", factors::replace, {"replace", "replace_coin"}},
                {"reduce", factors::reduce<double>, {"reduce_plus"}},
                {"copy_if", factors::copy_if, {"copy_if", "copy_if_coin"}},
                {"remove", factors::remove, {"remove", "remove_coin"}},
                {"unique", factors::unique, {"unique", "unique_coin"}},
                {"partition_copy", factors::partition_copy,
                    {"partition_copy_coin"}},
                {"merge", factors::merge, {"merge"}},
                {"set_operation", factors::set_operation,
                    {"set_union", "set_intersection", "set_difference",
                        "set_symmetric_difference"}},
                {"includes", factors::includes, {"includes"}},
                {"minmax_element", factors::minmax_element,
                    {"min_element", "max_element", "minmax_element"}},
#if defined(HPX_HAVE_DATAPAR)
                {"find_kernel", factors::find_kernel,
                    {"find", "find_last", "all_of", "any_of", "none_of",
                        "is_partitioned"}},
                {"adjacent_find_kernel", factors::adjacent_find_kernel,
                    {"adjacent_find"}},
                {"is_sorted_kernel", factors::is_sorted_kernel,
                    {"is_sorted", "is_sorted_until"}},
                {"is_heap_kernel", factors::is_heap_kernel, {"is_heap"}},
                {"reduce_kernel", factors::reduce_kernel, {"reduce_plus"}},
                {"reduce_deterministic_kernel",
                    factors::reduce_deterministic_kernel,
                    {"reduce_deterministic"}},
                {"remove_kernel", factors::remove_kernel,
                    {"remove", "remove_coin"}},
                {"unique_kernel", factors::unique_kernel,
                    {"unique", "unique_coin"}},
                {"minmax_element_kernel", factors::minmax_element_kernel,
                    {"min_element", "max_element", "minmax_element"}},
#endif
            };
        }

        // The constant a loop took its factor from: the one of the loop's
        // constants with this value. Both names, separated by '|', if they have
        // the same value, and '-' if the factor is none of them.
        std::string constant_of(std::string_view const loop, float const factor)
        {
            std::string names;
            for (constant const& c : constants())
            {
                if (c.cost.bytes_factor.value() == factor &&
                    std::ranges::find(c.loops, loop) != c.loops.end())
                {
                    names += names.empty() ? "" : "|";
                    names += c.name;
                }
            }
            return names.empty() ? "-" : names;
        }
    }    // namespace

    // The time of each loop with what task_size_chunk_size decides at copy
    // rates from an eighth to eight times the given one. The time of an
    // iteration is its bytes times the loop's factor over the rate, so a loop
    // at twice the rate runs as it would with half its factor: the rate at
    // which a loop is fastest says what its factor should be. The rates take
    // turns, in another order in each repetition. A factor of 0: the algorithm
    // says nothing about its iteration.
    void run_rates(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements)
    {
        std::size_t const workers = hpx::get_num_worker_threads();
        std::size_t const built_in =
            ex::detail::get_task_size_chunk_size_defaults().copy_bytes_per_ns;
        // (rates by cache level would take precedence, and a minimal time of an
        // iteration doesn't change with the rate as it does with the factor)
        ex::detail::set_memory_rates({});
        ex::detail::set_min_iteration_time_ps(0);

        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        // what tools/iteration_factors.py says about a file of factors
        std::cout << "# " << hpx::build_string() << ", "
                  << hpx::boost_compiler() << ", " << workers << " threads\n"
                  << "loop,constant,elements,placement,factor,built_in_rate,"
                     "rate,cores,median_us"
                  << std::endl;

        std::mt19937 gen(42);
        constexpr double scales[] = {0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0};
        for (std::size_t const elements : sizes)
        {
            data d(elements);
            for (loop const& l : loops)
            {
                for (placement const where : placements)
                {
                    // the caches keep the data of these two only
                    if (where == placement::cold)
                        continue;

                    decision const at_built_in = decide(exec, l, d);
                    std::string const name =
                        constant_of(l.name, at_built_in.factor);
                    // (as --factors prints it: 1 if the algorithm gives only
                    // the bytes of its iteration)
                    float const factor =
                        at_built_in.factor == 0.f && at_built_in.bytes != 0 ?
                        1.f :
                        at_built_in.factor;
                    std::vector<rate_times> results;
                    std::ranges::transform(scales, std::back_inserter(results),
                        [&](double const scale) {
                            auto const rate = static_cast<std::size_t>(
                                scale * static_cast<double>(built_in));
                            set_rate(rate);
                            return rate_times{(std::max) (rate, std::size_t(1)),
                                decide(exec, l, d).cores};
                        });

                    auto const start = std::chrono::steady_clock::now();
                    auto const time_for_all = cfg.time_per_case *
                        static_cast<std::chrono::milliseconds::rep>(
                            results.size());
                    for (std::size_t reps = 0; reps < cfg.min_reps ||
                        (reps < cfg.max_reps &&
                            std::chrono::steady_clock::now() - start <
                                time_for_all);
                        ++reps)
                    {
                        std::ranges::shuffle(results, gen);
                        for (rate_times& r : results)
                        {
                            if (where == placement::foreign)
                            {
                                set_rate(built_in);
                                write_foreign(exec, workers, d);
                                set_rate(r.rate);
                            }
                            else
                            {
                                set_rate(r.rate);
                                restore(l, d);
                                l.run(exec, shape{}, d);
                                restore(l, d);
                            }
                            if (cfg.pause.count() > 0)
                                hpx::this_thread::sleep_for(cfg.pause);
                            r.times.push_back(
                                std::chrono::duration<double, std::micro>(
                                    l.run(exec, shape{}, d))
                                    .count());
                        }
                    }
                    set_rate(built_in);

                    std::ranges::sort(results, {}, &rate_times::rate);
                    for (rate_times& r : results)
                    {
                        std::ranges::sort(r.times);
                        std::cout << l.name << ',' << name << ',' << elements
                                  << ',' << placement_name(where) << ','
                                  << factor << ',' << built_in << ',' << r.rate
                                  << ',' << r.cores << ','
                                  << r.times[r.times.size() / 2] << std::endl;
                    }
                }
            }
        }
    }
}    // namespace single_loop
