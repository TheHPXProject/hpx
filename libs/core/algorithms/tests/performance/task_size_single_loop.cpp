//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How well task_size_chunk_size sizes a single loop over builtin elements: for
// each algorithm, number of elements and placement of the data, the run time
// with the cores and chunk size task_size_chunk_size chooses (with the
// configuration the application is given, for instance the file of hpx_tune)
// against the best of a sweep over the number of cores (1, 2, 4, ... and all)
// and the chunks per core (1, 2, 4, 8).
//
// The placements of the data before each timed run:
//   warm     the same loop ran right before with the same cores and chunks,
//            so each core finds its share in its own caches (where the rates
//            of a core's private cache levels are meant to apply)
//   foreign  all workers wrote the inputs right before, in blocks in the
//            reverse order of the workers, so the data is in other cores'
//            caches and the shared ones (a loop after one that ran on other
//            cores)
//   cold     all workers wrote a buffer of --evict_mb right before, so the
//            data is in memory
//
// The loops of --loops=default: copy, transform with std::plus, reduce with
// std::plus, equal, find (of a value that isn't there), min_element,
// max_element, minmax_element, count, replace, remove and unique (of a value
// that isn't there, or of neighbours that are never equal) on random doubles,
// equal on chars, merge of two sorted halves of random doubles, and count,
// replace, remove, unique and partition_copy on random 0s and 1s (the loops
// named ..._coin, whose comparisons are a coin flip). The loops that change
// their input (replace, remove, unique on 0s and 1s) get it back from the
// calling thread before each run. They run on a fork_join_executor, with
// --executor=suspending_fork_join on a suspending_fork_join_executor (both with
// the static schedule, so that the same shape puts the same chunks on the same
// workers), or with --executor=parallel on the parallel executor.
//
// Prints one CSV line per case and shape (the median time, the shortest time
// and the fraction of repetitions that took more than twice that), then per
// case the shape chosen, the best one and the time of the chosen over the
// best, and the geometric mean of that ratio per placement and per loop. The
// shapes of a case are timed in turns, one repetition of each after the
// other.
//
// The loops are in task_size_single_loop/, one source file for each family of
// algorithms: a change to one algorithm doesn't change the code the compiler
// generates for the others, and only this family's numbers move.
//
// With --per_element, prints instead the time per element of each loop on
// one core (the calling thread, through the path of a loop that runs on one
// core, the data warm in its caches where it fits) next to the run time per
// iteration task_size_chunk_size measures for it, to compare the run time of
// the elements' bytes with that of a nano task. Up to 64 K elements the timed
// runs take turns over sets of different values, so that the branch predictor
// doesn't learn the outcomes of their comparisons.
//
// With --factors, prints the factors of hpx/parallel/algorithms/
// iteration_factors.hpp, measured the same way: the time a loop takes per byte
// it reads and writes over that of copy with the same number of elements, next
// to the factor HPX has for the loop. A loop named ..._scalar runs the
// element-wise loop of the algorithm instead of its datapar kernel; HPX knows
// nothing about its function, so its bytes are those of the loop it is named
// after. Take 2 threads, elements that fit into the caches (the default for
// --factors), and several runs on several machines, and combine the outputs
// with tools/iteration_factors.py.
//
// With --rates, runs each loop with what HPX decides at an eighth to eight
// times its copy rate, for the placements warm and foreign. The predicted time
// of an iteration is its bytes times the loop's factor over the rate, so a loop
// at twice the rate runs as it would with half its factor. Where a loop is
// fastest at another rate than HPX's on several machines and with both
// placements, its factor is off by the ratio of the two; where all loops are,
// the rate is. Take all the threads of the machine and the executors the loops
// will run on.

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/program_options.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "task_size_single_loop/loops.hpp"

using namespace single_loop;

namespace {

    std::vector<loop> all_loops()
    {
        std::vector<loop> all;
        for (auto const family :
            {&copy_loops, &copy_if_loops, &transform_loops, &reduce_loops,
                &equal_loops, &mismatch_loops, &lexicographical_compare_loops,
                &find_loops, &all_any_none_loops, &minmax_loops, &merge_loops,
                &count_loops, &replace_loops, &remove_loops, &unique_loops,
                &swap_ranges_loops, &reverse_loops, &rotate_loops,
                &partition_loops, &scan_loops, &adjacent_difference_loops,
                &neighbours_loops, &set_operation_loops})
        {
            std::ranges::copy(family(), std::back_inserter(all));
        }
        return all;
    }

    // The executor of the given name; the fork-join executors have the static
    // schedule, so that the same shape puts the same chunks on the same
    // workers, but the shared one, which par uses (dynamic schedule).
    std::optional<executor> make_executor(
        std::string_view const name, int const spin_us)
    {
        if (name == "parallel")
        {
            return hpx::execution::parallel_executor();
        }
        if (name == "shared_suspending_fork_join")
        {
            return ex::shared_suspending_fork_join_executor();
        }
        if (name == "suspending_fork_join")
        {
            return ex::suspending_fork_join_executor(
                hpx::threads::thread_priority::default_,
                hpx::threads::thread_stacksize::small_,
                ex::suspending_fork_join_executor::loop_schedule::static_,
                spin_us < 0 ?
                    ex::suspending_fork_join_executor::default_spin_duration :
                    std::chrono::nanoseconds(
                        std::chrono::microseconds(spin_us)));
        }
        if (name == "fork_join")
        {
            return ex::fork_join_executor(hpx::threads::thread_priority::bound,
                hpx::threads::thread_stacksize::small_,
                ex::fork_join_executor::loop_schedule::static_);
        }
        return std::nullopt;
    }

    std::vector<std::string> split(std::string const& list)
    {
        std::vector<std::string> items;
        std::stringstream in(list);
        std::string item;
        while (std::getline(in, item, ','))
        {
            if (!item.empty())
                items.push_back(item);
        }
        return items;
    }

}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    // at least one sample per case, for its median
    config const cfg{
        std::chrono::milliseconds(vm["time_per_case_ms"].as<int>()),
        (std::max) (vm["min_reps"].as<std::size_t>(), std::size_t(1)),
        vm["max_reps"].as<std::size_t>(),
        vm["evict_mb"].as<std::size_t>() << 20,
        std::chrono::milliseconds(vm["warmup_ms"].as<int>()),
        std::chrono::microseconds(vm["pause_us"].as<int>())};

    std::vector<loop> const all = all_loops();
    std::vector<loop> loops;
    for (std::string const& s : split(vm["loops"].as<std::string>()))
    {
        if (s == "all" || s == "default")
        {
            std::ranges::copy_if(
                all, std::back_inserter(loops), [&](loop const& l) {
                    return s == "all" || l.properties.by_default;
                });
            continue;
        }
        auto const it = std::ranges::find(all, s, &loop::name);
        if (it == all.end())
        {
            std::cerr << "unknown loop: " << s << ", there are:";
            for (loop const& l : all)
                std::cerr << ' ' << l.name;
            std::cerr << std::endl;
            hpx::local::finalize();
            return 1;
        }
        loops.push_back(*it);
    }
    std::vector<std::size_t> sizes;
    bool const factors = vm.count("factors") != 0;
    // (the factors matter where the work is small: in the caches)
    std::string const elements_list = factors && vm["elements"].defaulted() ?
        "4096,16384,65536" :
        vm["elements"].as<std::string>();
    for (std::string const& s : split(elements_list))
    {
        // min_element and its kind dereference their result
        auto const elements = static_cast<std::size_t>(std::stoull(s));
        if (elements == 0)
        {
            std::cerr << "the numbers of elements must be positive"
                      << std::endl;
            return hpx::local::finalize();
        }
        sizes.push_back(elements);
    }
    std::vector<placement> placements;
    for (std::string const& s : split(vm["placements"].as<std::string>()))
    {
        placements.push_back(s == "warm" ? placement::warm :
                s == "foreign"           ? placement::foreign :
                                           placement::cold);
    }

    std::optional<executor> const exec = make_executor(
        vm["executor"].as<std::string>(), vm["spin_us"].as<int>());
    if (!exec)
    {
        std::cerr << "unknown executor: " << vm["executor"].as<std::string>()
                  << std::endl;
        hpx::local::finalize();
        return 1;
    }

    if (factors)
        run_factors(cfg, *exec, loops, sizes, all);
    else if (vm.count("rates") != 0)
        run_rates(cfg, *exec, loops, sizes, placements);
    else if (vm.count("per_element") != 0)
        run_per_element(cfg, *exec, loops, sizes);
    else
        run_sweep(cfg, *exec, loops, sizes, placements);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("loops", value<std::string>()->default_value("default"),
            "the loops to run, separated by commas; default and all stand for "
            "several, an unknown name prints them all")
        ("elements", value<std::string>()->default_value(
            "16384,65536,262144,1048576,4194304"),
            "the numbers of elements, separated by commas")
        ("placements", value<std::string>()->default_value("warm,foreign,cold"),
            "the placements of the data, separated by commas")
        ("executor", value<std::string>()->default_value("fork_join"),
            "fork_join, suspending_fork_join, shared_suspending_fork_join or "
            "parallel (default: fork_join)")
        ("time_per_case_ms", value<int>()->default_value(100),
            "time to repeat each loop and shape for, in milliseconds "
            "(default: 100)")
        ("min_reps", value<std::size_t>()->default_value(5),
            "minimal number of repetitions, at least 1 (default: 5)")
        ("max_reps", value<std::size_t>()->default_value(200),
            "maximal number of repetitions (default: 200)")
        ("spin_us", value<int>()->default_value(-1),
            "the time the workers of the suspending fork-join executor spin "
            "before they suspend, in microseconds (default: the executor's)")
        ("pause_us", value<int>()->default_value(0),
            "a pause before each timed loop, in microseconds (default: none)")
        ("warmup_ms", value<int>()->default_value(500),
            "time to run the loops for before the first case, in "
            "milliseconds (default: 500)")
        ("per_element",
            "print the time per element of each loop on one core instead")
        ("factors",
            "print the time of each loop's bytes over that of copy's instead, "
            "next to the factor HPX has for the loop")
        ("rates",
            "print the time of each loop at other copy rates instead: at twice "
            "the rate it runs as with half its factor (warm and foreign)")
        ("evict_mb", value<std::size_t>()->default_value(256),
            "the buffer written to evict the caches for the cold placement, "
            "in megabytes (default: 256)")
        ;
    // clang-format on

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
