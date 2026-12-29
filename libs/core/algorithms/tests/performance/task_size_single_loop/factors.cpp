//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    // The data of the loops on one core. Up to 64 K elements the timed runs
    // take turns over sets of different values: the branch predictor would
    // learn the outcomes of a set that runs again and again.
    std::vector<data> make_sets(std::size_t const elements)
    {
        std::vector<data> sets;
        sets.reserve(4);
        sets.emplace_back(elements);
        if (elements <= 65536)
        {
            for (std::uint64_t const seed : {43, 44, 45})
                sets.emplace_back(elements, seed);
        }
        return sets;
    }

    // the median time per element of the loop on one core, in nanoseconds
    double time_per_element(config const& cfg, executor const& exec,
        loop const& l, std::size_t const elements, std::vector<data>& sets)
    {
        shape const one_core{.cores = 1, .chunk_size = elements};
        std::vector<double> times;
        auto const start = std::chrono::steady_clock::now();
        while (times.size() < cfg.min_reps ||
            (times.size() < cfg.max_reps &&
                std::chrono::steady_clock::now() - start < cfg.time_per_case))
        {
            data& d = sets[times.size() % sets.size()];
            restore(l, d);
            if (sets.size() == 1)
            {
                // warm: the same loop on the same core first
                l.run(exec, one_core, d);
                restore(l, d);
            }
            else
            {
                touch(l, d);
            }
            if (cfg.pause.count() > 0)
                hpx::this_thread::sleep_for(cfg.pause);
            times.push_back(
                static_cast<double>(l.run(exec, one_core, d).count()));
        }
        std::sort(times.begin(), times.end());
        return times[times.size() / 2] / static_cast<double>(elements);
    }

    // the time per element of each loop on one core, next to the run time
    // per iteration task_size_chunk_size measures for it
    void run_per_element(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes)
    {
        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,ns_per_element,measured_iteration_ns"
                  << std::endl;
        for (std::size_t const elements : sizes)
        {
            std::vector<data> sets = make_sets(elements);
            for (loop const& l : loops)
            {
                decision const chosen = decide(exec, l, sets.front());
                std::cout << l.name << ',' << elements << ','
                          << time_per_element(cfg, exec, l, elements, sets)
                          << ','
                          << static_cast<double>(chosen.iteration_ps) / 1000.0
                          << std::endl;
            }
        }
    }

    // the factor of each loop: its time per byte on one core over that of
    // copy, next to the one HPX has for it (0 where one isn't known: for a
    // loop whose bytes HPX doesn't know, or one it knows nothing about)
    void run_factors(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<loop> const& all)
    {
        constexpr std::string_view scalar = "_scalar";
        auto const named = [&](std::string_view const name) -> loop const& {
            return *std::ranges::find(all, name, &loop::name);
        };
        loop const& copy = named("copy");

        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,ns_per_element,bytes,factor,measured_factor"
                  << std::endl;
        for (std::size_t const elements : sizes)
        {
            std::vector<data> sets = make_sets(elements);
            std::size_t const copy_bytes =
                decide(exec, copy, sets.front()).bytes;
            // (the first runs on new data take longer)
            (void) time_per_element(cfg, exec, copy, elements, sets);

            for (loop const& l : loops)
            {
                decision const chosen = decide(exec, l, sets.front());
                std::size_t bytes = chosen.bytes;
                if (bytes == 0 && l.name.ends_with(scalar))
                {
                    bytes = decide(exec,
                        named(l.name.substr(0, l.name.size() - scalar.size())),
                        sets.front())
                                .bytes;
                }

                // copy right before each loop, so that both run at the same
                // clock speed
                double const copy_ns =
                    time_per_element(cfg, exec, copy, elements, sets);
                double const ns =
                    time_per_element(cfg, exec, l, elements, sets);
                // (without a factor of its own the time of the bytes counts
                // once)
                float const factor = chosen.bytes == 0 ? 0.f :
                    chosen.factor == 0.f               ? 1.f :
                                                         chosen.factor;
                // (HPX's bytes are those of an iteration, ns the time of an
                // element)
                std::size_t const per_iteration =
                    l.properties.elements_per_iteration;
                double const bytes_per_element = per_iteration == 0 ?
                    0.0 :
                    static_cast<double>(bytes) /
                        static_cast<double>(per_iteration);
                double const measured = bytes_per_element == 0.0 ?
                    0.0 :
                    (ns / bytes_per_element) /
                        (copy_ns / static_cast<double>(copy_bytes));
                std::cout << l.name << ',' << elements << ',' << ns << ','
                          << bytes << ',' << factor << ',' << measured
                          << std::endl;
            }
        }
    }
}    // namespace single_loop
