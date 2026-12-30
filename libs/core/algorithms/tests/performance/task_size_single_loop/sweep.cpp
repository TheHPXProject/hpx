//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    char const* placement_name(placement const p)
    {
        switch (p)
        {
        case placement::warm:
            return "warm";
        case placement::foreign:
            return "foreign";
        default:
            return "cold";
        }
    }

    // the times of a shape: one per repetition
    struct shape_times
    {
        std::string_view kind;    // chosen or fixed
        std::size_t cores;
        std::size_t chunk;
        shape how;
        std::vector<double> times = {};

        double median() const
        {
            std::vector<double> sorted = times;
            std::sort(sorted.begin(), sorted.end());
            std::size_t const middle = sorted.size() / 2;
            return sorted.size() % 2 != 0 ?
                sorted[middle] :
                (sorted[middle - 1] + sorted[middle]) / 2.0;
        }

        double minimum() const
        {
            return *std::min_element(times.begin(), times.end());
        }

        // the repetitions that took more than twice the shortest one
        double slow_fraction() const
        {
            double const limit = 2.0 * minimum();
            return static_cast<double>(std::count_if(times.begin(), times.end(),
                       [&](double t) { return t > limit; })) /
                static_cast<double>(times.size());
        }
    };

    struct case_result
    {
        std::string_view name;
        std::size_t elements;
        placement where;
        decision chosen;
        double chosen_us;
        std::size_t best_cores;
        std::size_t best_chunk;
        double best_us;
    };

    // Times the loop with the chosen shape and each fixed shape, in turns:
    // each repetition runs every shape once (placing the data before each),
    // so that a state of the workers that lasts (for instance workers that
    // suspended and have to be woken up) hits all shapes alike.
    case_result run_case(config const& cfg, executor const& exec,
        std::size_t const workers, loop const& l, std::size_t const elements,
        placement const where, data& d, std::vector<char>& buffer)
    {
        // what task_size_chunk_size decides, in an untimed run
        case_result result{
            l.name, elements, where, decide(exec, l, d), 0.0, 0, 0, 0.0};

        std::vector<shape_times> shapes;
        shapes.push_back(
            {"chosen", result.chosen.cores, result.chosen.chunk_size, shape{}});

        std::vector<std::size_t> core_counts;
        for (std::size_t cores = 1; cores < workers; cores *= 2)
            core_counts.push_back(cores);
        core_counts.push_back(workers);
        for (std::size_t const cores : core_counts)
        {
            for (std::size_t const cpc :
                std::initializer_list<std::size_t>{1, 2, 4, 8})
            {
                if (cores == 1 && cpc != 1)
                    continue;
                std::size_t const chunks = cores * cpc;
                std::size_t const chunk =
                    cores == 1 ? elements : (elements + chunks - 1) / chunks;
                shapes.push_back({"fixed", cores, chunk,
                    shape{.cores = cores, .chunk_size = chunk}});
            }
        }

        auto const start = std::chrono::steady_clock::now();
        auto const time_for_all = cfg.time_per_case *
            static_cast<std::chrono::milliseconds::rep>(shapes.size());
        char value = 0;
        for (std::size_t reps = 0; reps < cfg.min_reps ||
            (reps < cfg.max_reps &&
                std::chrono::steady_clock::now() - start < time_for_all);
            ++reps)
        {
            for (shape_times& s : shapes)
            {
                // coin gets its values back where a loop changed it, before
                // the data is placed, so that the timed loop reads them where
                // the placement put them
                switch (where)
                {
                case placement::warm:
                    restore(l, d);
                    l.run(exec, s.how, d);
                    restore(l, d);
                    break;
                case placement::foreign:
                    write_foreign(exec, workers, d);
                    break;
                case placement::cold:
                    restore(l, d);
                    evict(exec, workers, buffer, ++value);
                    break;
                }

                // a pause before the loop, for instance longer than the
                // workers of the suspending fork-join executor spin
                if (cfg.pause.count() > 0)
                    hpx::this_thread::sleep_for(cfg.pause);
                s.times.push_back(std::chrono::duration<double, std::micro>(
                    l.run(exec, s.how, d))
                        .count());
            }
        }

        result.chosen_us = shapes.front().median();
        result.best_us = result.chosen_us;
        result.best_cores = result.chosen.cores;
        result.best_chunk = result.chosen.chunk_size;
        for (shape_times const& s : shapes)
        {
            double const us = s.median();
            std::cout << l.name << ',' << elements << ','
                      << placement_name(where) << ',' << s.kind << ','
                      << s.cores << ',' << s.chunk << ',' << us << ','
                      << s.minimum() << ',' << s.slow_fraction() << std::endl;
            if (s.kind == "fixed" && us < result.best_us)
            {
                result.best_us = us;
                result.best_cores = s.cores;
                result.best_chunk = s.chunk;
            }
        }
        return result;
    }

    void print_summary(std::vector<case_result> const& results)
    {
        std::cout << "\nloop,elements,placement,iteration_ps,chosen_cores,"
                     "chosen_chunk,chosen_us,best_cores,best_chunk,best_us,"
                     "chosen_over_best"
                  << std::endl;
        std::map<std::string, std::pair<double, std::size_t>> by_placement,
            by_loop;
        for (case_result const& r : results)
        {
            double const ratio = r.chosen_us / r.best_us;
            std::cout << r.name << ',' << r.elements << ','
                      << placement_name(r.where) << ',' << r.chosen.iteration_ps
                      << ',' << r.chosen.cores << ',' << r.chosen.chunk_size
                      << ',' << r.chosen_us << ',' << r.best_cores << ','
                      << r.best_chunk << ',' << r.best_us << ',' << ratio
                      << std::endl;
            auto& p = by_placement[placement_name(r.where)];
            p.first += std::log(ratio);
            ++p.second;
            auto& l = by_loop[std::string(r.name)];
            l.first += std::log(ratio);
            ++l.second;
        }

        std::cout << "\ngeomean of chosen over best" << std::endl;
        for (auto const& [key, value] : by_placement)
            std::cout << key << ','
                      << std::exp(
                             value.first / static_cast<double>(value.second))
                      << std::endl;
        for (auto const& [key, value] : by_loop)
            std::cout << key << ','
                      << std::exp(
                             value.first / static_cast<double>(value.second))
                      << std::endl;
    }

    void run_sweep(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements)
    {
        std::size_t const workers = hpx::get_num_worker_threads();
        bool const any_cold = std::find(placements.begin(), placements.end(),
                                  placement::cold) != placements.end();
        std::vector<char> buffer(any_cold ? cfg.evict_bytes : 0);

        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,placement,shape,cores,chunk,median_us,"
                     "min_us,slow_fraction"
                  << std::endl;
        std::vector<case_result> results;
        for (std::size_t const elements : sizes)
        {
            data d(elements);
            for (loop const& l : loops)
            {
                for (placement const where : placements)
                {
                    results.push_back(run_case(
                        cfg, exec, workers, l, elements, where, d, buffer));
                }
            }
        }
        print_summary(results);
    }
}    // namespace single_loop
