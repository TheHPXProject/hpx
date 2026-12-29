//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <random>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    namespace {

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
    }    // namespace

    // The time of each loop with what task_size_chunk_size decides at copy
    // rates from an eighth to eight times the given one. The time of an
    // iteration is its bytes times the loop's factor over the rate, so a loop
    // at twice the rate runs as it would with half its factor: the rate at
    // which a loop is fastest says what its factor should be. The rates take
    // turns, in another order in each repetition.
    void run_rates(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements)
    {
        std::size_t const workers = hpx::get_num_worker_threads();
        std::size_t const built_in =
            ex::detail::get_task_size_chunk_size_defaults().copy_bytes_per_ns;
        // (rates by cache level would take precedence)
        ex::detail::set_memory_rates({});

        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,placement,factor,built_in_rate,rate,cores,"
                     "median_us"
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

                    float const factor = decide(exec, l, d).factor;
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
                        std::cout << l.name << ',' << elements << ','
                                  << placement_name(where) << ','
                                  << (factor == 0.f ? 1.f : factor) << ','
                                  << built_in << ',' << r.rate << ',' << r.cores
                                  << ',' << r.times[r.times.size() / 2]
                                  << std::endl;
                    }
                }
            }
        }
    }
}    // namespace single_loop
