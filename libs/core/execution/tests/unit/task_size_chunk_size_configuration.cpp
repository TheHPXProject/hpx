//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The defaults of task_size_chunk_size come from the configuration of the
// runtime, and from the library if the configuration gives none. An executor
// can have a minimal run time of a chunk of its own.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
namespace ex = hpx::execution::experimental;

// the executors whose costs are the configured ones and that take the number
// of cores from the parameters: task_size_chunk_size can tell that a loop
// runs on one core on them without asking them for its cores and chunks
static_assert(ex::detail::has_configured_chunking_costs_v<
    hpx::execution::parallel_executor>);
static_assert(
    ex::detail::has_configured_chunking_costs_v<ex::fork_join_executor>);
static_assert(ex::detail::has_configured_chunking_costs_v<
    ex::suspending_fork_join_executor>);
static_assert(ex::detail::has_configured_chunking_costs_v<
    ex::shared_suspending_fork_join_executor>);
static_assert(!ex::detail::has_configured_chunking_costs_v<
    hpx::execution::sequenced_executor>);

// the bounds of the executor with the given number (parallel, fork_join,
// suspending_fork_join)
ex::detail::chunking_cost_bounds bounds_of(std::size_t const executor)
{
    return ex::detail::get_chunking_cost_bounds(
        static_cast<ex::detail::chunking_cost_executor>(executor));
}

// The defaults of the suspending fork-join executors' kind, where nothing is
// configured for them or globally: 1 us, a start cost of 3 us and a cost of
// a core of 230 ns, so that a loop shorter than the start cost runs on one
// core.
void check_suspending_defaults()
{
    auto const costs =
        ex::detail::get_executor_chunking_costs("suspending_fork_join", 2);
    HPX_TEST(costs.min_chunk_time == 1us);
    HPX_TEST(costs.start_cost == 3us);
    HPX_TEST(costs.core_cost == 230ns);

    auto const bounds = bounds_of(2);
    HPX_TEST(bounds.min_chunk_time == 1us);
    HPX_TEST(bounds.core_cost == 230ns);
    HPX_TEST(bounds.start_cost == 3us);
    HPX_TEST(!bounds.without_core_cost);
    HPX_TEST_EQ(bounds.single_core_work, 3.0e6);

    ex::task_size_chunk_size const configured;
    ex::suspending_fork_join_executor suspending;
    HPX_TEST(configured.runs_on_one_core(suspending, 1ns, 2999));
    HPX_TEST(!configured.runs_on_one_core(suspending, 1ns, 3000));
    HPX_TEST_EQ(configured.processing_units_count(suspending, 1ns, 2999), 1u);
}

// The defaults of the parallel_executor's kind, where nothing is configured
// for it or globally: the global minimal run time, a start cost of 12 us and
// a cost of a core of 710 ns.
void check_parallel_defaults()
{
    auto const costs = ex::detail::get_executor_chunking_costs("parallel", 2);
    HPX_TEST(costs.min_chunk_time == 2500ns);
    HPX_TEST(costs.start_cost == 12us);
    HPX_TEST(costs.core_cost == 710ns);

    auto const bounds = bounds_of(0);
    HPX_TEST(bounds.min_chunk_time == 2500ns);
    HPX_TEST(bounds.core_cost == 710ns);
    HPX_TEST(bounds.start_cost == 12us);
    HPX_TEST(!bounds.without_core_cost);
    HPX_TEST_EQ(bounds.single_core_work, 12.0e6);
}

int hpx_main_configured()
{
    auto const defaults = ex::detail::get_task_size_chunk_size_defaults();
    HPX_TEST(defaults.min_chunk_time == 20us);
    HPX_TEST_EQ(defaults.chunks_per_core, 2u);
    HPX_TEST_EQ(defaults.copy_bytes_per_ns, 32u);

    // the configured global value replaces the defaults of every kind
    HPX_TEST(ex::detail::get_executor_chunking_costs("suspending_fork_join", 2)
                 .min_chunk_time == 20us);

    hpx::execution::parallel_executor exec;

    // 20 us and 2 chunks per core: a core needs 40 iterations of 1 us (on
    // the fork_join_executor, whose kind has no costs of its own; those of
    // the parallel_executor's kind decide its cores)
    ex::fork_join_executor fork_join;
    std::size_t const available = ex::processing_units_count(fork_join);
    ex::task_size_chunk_size const configured;
    HPX_TEST_EQ(configured.processing_units_count(fork_join, 1us, 80),
        (std::min) (std::size_t(2), available));

    // 1000 iterations in 2 chunks for each of 4 cores
    HPX_TEST_EQ(configured.get_chunk_size(exec, 1us, 4, 1000), 125u);

    // chunks are not shorter than 20 us
    HPX_TEST_EQ(configured.get_chunk_size(exec, 1us, 4, 100), 20u);

    // given values win, a chunks_per_core of 0 stands for the default
    ex::task_size_chunk_size const given(5us, 4);
    HPX_TEST_EQ(given.get_chunk_size(exec, 1us, 4, 1000), 63u);

    ex::task_size_chunk_size const given_time(5us);
    HPX_TEST_EQ(given_time.get_chunk_size(exec, 1us, 4, 1000), 125u);
    HPX_TEST_EQ(given_time.get_chunk_size(exec, 1us, 4, 20), 5u);

    return hpx::local::finalize();
}

int hpx_main_executors()
{
    // configured for every number of worker threads, and for some
    HPX_TEST(ex::detail::get_executor_min_chunk_time("fork_join", 2) == 250ns);
    HPX_TEST(ex::detail::get_executor_min_chunk_time("fork_join", 3) == 500ns);
    HPX_TEST(ex::detail::get_executor_min_chunk_time("fork_join", 4) == 750ns);
    HPX_TEST(ex::detail::get_executor_min_chunk_time("parallel", 2) == 10us);
    HPX_TEST(ex::detail::get_executor_min_chunk_time("other", 2) == 2500ns);

    // the executors ask for the values configured for them and their number
    // of worker threads, an executor without a value of its own gets the
    // default
    hpx::execution::parallel_executor exec;
    HPX_TEST(ex::get_chunking_costs(exec).min_chunk_time == 10us);

    hpx::execution::experimental::fork_join_executor fork_join;
    std::size_t const num_threads =
        hpx::threads::count(ex::get_processing_units_mask(fork_join));
    std::chrono::nanoseconds const fork_join_time =
        num_threads == 2 ? 250ns : (num_threads == 4 ? 750ns : 500ns);
    HPX_TEST(
        ex::get_chunking_costs(fork_join).min_chunk_time == fork_join_time);

    hpx::execution::sequenced_executor seq;
    HPX_TEST(ex::get_chunking_costs(seq).min_chunk_time == 2500ns);

    // asking for the costs never throws, with or without a query
    static_assert(noexcept(ex::get_chunking_costs(exec)));
    static_assert(noexcept(ex::get_chunking_costs(fork_join)));
    static_assert(noexcept(ex::get_chunking_costs(seq)));

    ex::task_size_chunk_size const configured;

    // chunks are not shorter than 10 us on the parallel_executor ...
    HPX_TEST_EQ(configured.get_chunk_size(exec, 1us, 4, 100), 10u);

    // ... and fork_join_time on the fork_join_executor (2.5 us, the default,
    // would make it one chunk of all 20 iterations)
    HPX_TEST_EQ(configured.get_chunk_size(fork_join, 100ns, 2, 20),
        static_cast<std::size_t>((fork_join_time + 99ns) / 100ns));

    // a given minimal run time wins over the executor's
    ex::task_size_chunk_size const given(1us);
    HPX_TEST_EQ(given.get_chunk_size(fork_join, 100ns, 2, 20), 10u);

    // the smallest of the values each executor may get: 10 us for the
    // parallel_executor (which replaces the default), 250 ns for the
    // fork_join_executor; neither has a cost of a core or a start cost
    std::chrono::nanoseconds const min_chunk_times[] = {10us, 250ns};
    for (std::size_t i = 0; i != 2; ++i)
    {
        auto const bounds = bounds_of(i);
        HPX_TEST(bounds.min_chunk_time == min_chunk_times[i]);
        HPX_TEST(bounds.core_cost == 0ns);
        HPX_TEST(bounds.start_cost == 0ns);
        HPX_TEST(bounds.without_core_cost);

        // 8 chunks of that time
        HPX_TEST_EQ(bounds.single_core_work,
            8.0 * 1000.0 * static_cast<double>(min_chunk_times[i].count()));
    }

    // the suspending fork-join executors get the defaults of their kind
    check_suspending_defaults();

    // a loop shorter than 8 chunks of 250 ns runs on one core on the
    // fork_join_executor (whatever its number of worker threads), one
    // shorter than 8 chunks of 10 us on the parallel_executor
    HPX_TEST(configured.runs_on_one_core(fork_join, 1ns, 1999));
    HPX_TEST(!configured.runs_on_one_core(fork_join, 1ns, 2000));
    HPX_TEST_EQ(configured.processing_units_count(fork_join, 1ns, 1999), 1u);
    HPX_TEST(configured.runs_on_one_core(exec, 1ns, 79999));
    HPX_TEST(!configured.runs_on_one_core(exec, 1ns, 80000));
    HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 79999), 1u);

    // with a given minimal run time and number of chunks: 2 of 1 us on both
    ex::task_size_chunk_size const given_two(1us, 2);
    HPX_TEST(given_two.runs_on_one_core(fork_join, 1ns, 1999));
    HPX_TEST(!given_two.runs_on_one_core(fork_join, 1ns, 2000));
    HPX_TEST(given_two.runs_on_one_core(exec, 1ns, 1999));
    HPX_TEST(!given_two.runs_on_one_core(exec, 1ns, 2000));

    // without the run time of an iteration it can't be told
    HPX_TEST(!configured.runs_on_one_core(exec, hpx::chrono::null_duration, 1));

    return hpx::local::finalize();
}

int hpx_main_floor_and_cost()
{
    HPX_TEST_EQ(ex::detail::get_min_iteration_time_ps(), 400);
    HPX_TEST(ex::detail::get_core_cost() == 500ns);

    // (the fork_join_executor: the parallel_executor's kind has a start
    // cost of its own, which the configured cost of a core leaves to it)
    ex::fork_join_executor exec;
    std::size_t const available = ex::processing_units_count(exec);

    // with a cost per core the cores are the square root of the loop's time
    // on one core over the cost: 1000 iterations of 8 ns (8 us) over 500 ns
    // are 4 cores, 100 of them (800 ns) one
    ex::task_size_chunk_size const configured;
    HPX_TEST_EQ(configured.processing_units_count(exec, 8ns, 1000),
        (std::min) (std::size_t(4), available));
    HPX_TEST_EQ(configured.processing_units_count(exec, 8ns, 100), 1u);

    // fewer than two cores below 4 times the cost of a core, 2 us
    HPX_TEST(configured.runs_on_one_core(exec, 8ns, 100));
    HPX_TEST(!configured.runs_on_one_core(exec, 8ns, 250));

    return hpx::local::finalize();
}

int hpx_main_executor_costs()
{
    // per executor, for all numbers of worker threads or for one, else the
    // global values; a negative value is ignored
    auto const parallel =
        ex::detail::get_executor_chunking_costs("parallel", 2);
    HPX_TEST(parallel.core_cost == 300ns);
    HPX_TEST(parallel.start_cost == 5us);
    HPX_TEST(parallel.continuation_cost == 30us);

    auto const fork_join_2 =
        ex::detail::get_executor_chunking_costs("fork_join", 2);
    HPX_TEST(fork_join_2.core_cost == 100ns);
    HPX_TEST(fork_join_2.start_cost == 20us);
    HPX_TEST(fork_join_2.continuation_cost == 8us);

    auto const fork_join_3 =
        ex::detail::get_executor_chunking_costs("fork_join", 3);
    HPX_TEST(fork_join_3.core_cost == 100ns);
    HPX_TEST(fork_join_3.start_cost == 0ns);
    HPX_TEST(fork_join_3.continuation_cost == 12us);

    // an entry with only a continuation cost is kept
    auto const suspending_2 =
        ex::detail::get_executor_chunking_costs("suspending_fork_join", 2);
    HPX_TEST(suspending_2.continuation_cost == 40us);
    // a configured global cost replaces the default of the kind, one that
    // isn't configured (zero) doesn't
    HPX_TEST(suspending_2.core_cost == 100ns);
    HPX_TEST(suspending_2.start_cost == 3us);
    HPX_TEST(ex::detail::get_continuation_cost() == 12us);
    // the configured global value replaces the default of every kind
    HPX_TEST(ex::detail::get_default_continuation_cost("parallel") == 12us);
    HPX_TEST(ex::detail::get_default_continuation_cost("fork_join") == 12us);

    // an entry with costs only leaves the minimal run time of a chunk alone
    HPX_TEST(ex::detail::get_executor_min_chunk_time("parallel", 2) ==
        ex::detail::get_task_size_chunk_size_defaults().min_chunk_time);

    // the executors ask for their own costs, others get the global ones
    hpx::execution::parallel_executor exec;
    HPX_TEST(ex::get_chunking_costs(exec).core_cost == 300ns);
    HPX_TEST(ex::get_chunking_costs(exec).start_cost == 5us);
    HPX_TEST(ex::get_chunking_costs(exec).continuation_cost == 30us);

    hpx::execution::sequenced_executor seq;
    HPX_TEST(ex::get_chunking_costs(seq).core_cost == 100ns);
    HPX_TEST(ex::get_chunking_costs(seq).start_cost == 0ns);
    HPX_TEST(ex::get_chunking_costs(seq).continuation_cost == 12us);

    // a loop shorter than the start cost runs on one core: 4000 iterations
    // of 1 ns (4 us) against 5 us; 1000 of 8 ns (8 us) on the square root of
    // 8 us over 300 ns, 5 cores
    std::size_t const available = ex::processing_units_count(exec);
    ex::task_size_chunk_size const configured;
    HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 4000), 1u);
    HPX_TEST_EQ(configured.processing_units_count(exec, 8ns, 1000),
        (std::min) (std::size_t(5), available));

    // the parallel_executor's own costs replace the global ones: a loop runs
    // on one core on it below its start cost, 5 us
    auto const parallel_bounds = bounds_of(0);
    HPX_TEST(parallel_bounds.core_cost == 300ns);
    HPX_TEST(parallel_bounds.start_cost == 5us);
    HPX_TEST(!parallel_bounds.without_core_cost);
    HPX_TEST(configured.runs_on_one_core(exec, 1ns, 4999));
    HPX_TEST(!configured.runs_on_one_core(exec, 1ns, 5000));

    // the fork_join_executor's start cost for 2 worker threads leaves it the
    // global one for other numbers, zero, and its negative cost of a core is
    // ignored: below 4 times the global cost of a core, 100 ns
    auto const fork_join_bounds = bounds_of(1);
    HPX_TEST(fork_join_bounds.core_cost == 100ns);
    HPX_TEST(fork_join_bounds.start_cost == 0ns);
    HPX_TEST(!fork_join_bounds.without_core_cost);

    ex::fork_join_executor fork_join;
    HPX_TEST(configured.runs_on_one_core(fork_join, 1ns, 399));
    HPX_TEST(!configured.runs_on_one_core(fork_join, 1ns, 400));

    return hpx::local::finalize();
}

int hpx_main_executor_bounds()
{
    // as hpx_tune writes them: every executor with its own start cost and
    // cost of a core for all numbers of worker threads, which replace the
    // global ones (a start cost of zero): a loop runs on one core on each of
    // them below its start cost, not only below 4 times the cost of a core
    std::chrono::nanoseconds const start_costs[] = {6us, 3us, 2us};
    for (std::size_t i = 0; i != ex::detail::num_chunking_cost_executors; ++i)
    {
        auto const bounds = bounds_of(i);
        HPX_TEST(bounds.start_cost == start_costs[i]);
        HPX_TEST(bounds.core_cost == 100ns);
        HPX_TEST(!bounds.without_core_cost);
        HPX_TEST_EQ(bounds.single_core_work,
            1000.0 * static_cast<double>(start_costs[i].count()));
    }

    ex::task_size_chunk_size const configured;
    hpx::execution::parallel_executor exec;
    HPX_TEST(configured.runs_on_one_core(exec, 1ns, 5999));
    HPX_TEST(!configured.runs_on_one_core(exec, 1ns, 6000));

    ex::fork_join_executor fork_join;
    HPX_TEST(configured.runs_on_one_core(fork_join, 1ns, 2999));
    HPX_TEST(!configured.runs_on_one_core(fork_join, 1ns, 3000));

    ex::suspending_fork_join_executor suspending;
    HPX_TEST(configured.runs_on_one_core(suspending, 1ns, 1999));
    HPX_TEST(!configured.runs_on_one_core(suspending, 1ns, 2000));

    // the shared one may run a loop through its parallel_executor: below
    // the smaller of the two start costs
    ex::shared_suspending_fork_join_executor shared;
    HPX_TEST(configured.runs_on_one_core(shared, 1ns, 1999));
    HPX_TEST(!configured.runs_on_one_core(shared, 1ns, 2000));

    // and processing_units_count says the same on each of them
    HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 5999), 1u);
    HPX_TEST_EQ(configured.processing_units_count(fork_join, 1ns, 2999), 1u);
    HPX_TEST_EQ(configured.processing_units_count(suspending, 1ns, 1999), 1u);

    return hpx::local::finalize();
}

// the mask of the given processing units, large enough for them also on a
// machine with fewer
hpx::threads::mask_type mask_of(std::vector<std::size_t> const& pus)
{
    std::size_t size = hpx::threads::hardware_concurrency();
    for (std::size_t const pu : pus)
    {
        size = (std::max) (size, pu + 1);
    }
    hpx::threads::mask_type mask = hpx::threads::mask_type();
    hpx::threads::resize(mask, size);
    for (std::size_t const pu : pus)
    {
        hpx::threads::set(mask, pu);
    }
    return mask;
}

int hpx_main_compositions()
{
    // the names of compositions: the number of worker threads per kind of
    // core, <number>k<kind> joined by '_'
    using composition = std::vector<std::size_t>;
    HPX_TEST(ex::detail::parse_composition("5k0_5k1") == composition({5, 5}));
    HPX_TEST(ex::detail::parse_composition("10k1") == composition({0, 10}));
    HPX_TEST_EQ(ex::detail::composition_name({5, 5}), std::string("5k0_5k1"));
    HPX_TEST_EQ(ex::detail::composition_name({0, 10}), std::string("10k1"));
    for (char const* const name : {"", "k1", "5k", "0k1", "1k0_1k0", "1k0_",
             "_1k0", "1x0", "1k256", "2", "1k0_x"})
    {
        HPX_TEST(ex::detail::parse_composition(name).empty());
    }

    // The runtime keeps the configured values for compositions only where
    // the cores are of more than one kind; elsewhere the executor gets the
    // values for its number of worker threads.
    bool const kinds_differ =
        hpx::threads::create_topology().get_number_of_core_kinds() > 1;
    HPX_TEST_EQ(ex::detail::has_executor_compositions(), kinds_differ);
    hpx::execution::parallel_executor exec;
    std::size_t const available = ex::processing_units_count(exec);
    if (!kinds_differ)
    {
        HPX_TEST(ex::get_chunking_costs(exec).core_cost ==
            (available == 2 ? 400ns : 300ns));
    }

    // The lookup, with the values given as the runtime gives them: for all
    // numbers of worker threads, for 2, and for the compositions 2k0 and
    // 1k0_1k1.
    auto const entry = [](std::size_t const pool_size,
                           std::chrono::nanoseconds const core_cost,
                           std::vector<std::size_t> composition) {
        return ex::detail::executor_min_chunk_time{"parallel", pool_size,
            std::chrono::nanoseconds(-1), core_cost,
            std::chrono::nanoseconds(-1), std::move(composition)};
    };
    ex::detail::set_executor_min_chunk_times({entry(0, 300ns, {}),
        entry(2, 400ns, {}), entry(2, 500ns, {2}), entry(2, 700ns, {1, 1})});
    HPX_TEST(ex::detail::has_executor_compositions());
    auto const core_cost = [](std::vector<std::size_t> const& pus) {
        return ex::detail::get_executor_chunking_costs("parallel", mask_of(pus))
            .core_cost;
    };

    // with the kinds of the cores given: processing units 0 and 2 of kind 0,
    // 1 and 3 of kind 1, the others of kind 0
    ex::detail::set_core_kinds({0, 1, 0, 1});
    HPX_TEST(core_cost({0, 1}) == 700ns);       // 1k0_1k1
    HPX_TEST(core_cost({0, 2}) == 500ns);       // 2k0
    HPX_TEST(core_cost({1, 3}) == 400ns);       // 2k1: none, so by number
    HPX_TEST(core_cost({0, 1, 2}) == 300ns);    // 2k0_1k1: none, nor for 3

    // by the number of worker threads, compositions don't take part
    HPX_TEST(ex::detail::get_executor_chunking_costs("parallel", 2).core_cost ==
        400ns);

    // the executor asks with its own processing units: all of kind 0
    ex::detail::set_core_kinds({});
    HPX_TEST(ex::get_chunking_costs(exec).core_cost ==
        (available == 2 ? 500ns : 300ns));

    return hpx::local::finalize();
}

int hpx_main_cores_by_work()
{
    // the text of a table: <work in us>:<cores> in strictly increasing work
    auto const table = ex::detail::parse_cores_by_work(" 2:2, 8.5 : 4 ");
    HPX_TEST_EQ(table.size(), 2u);
    HPX_TEST_EQ(table[0].work_ps, 2e6);
    HPX_TEST_EQ(table[0].cores, 2u);
    HPX_TEST_EQ(table[1].work_ps, 8.5e6);
    HPX_TEST_EQ(table[1].cores, 4u);
    HPX_TEST_EQ(ex::detail::parse_cores_by_work("0:1").size(), 1u);
    // whole picoseconds: 2.007 us is 2007000 ps, not just above
    HPX_TEST_EQ(
        ex::detail::parse_cores_by_work("2.007:2")[0].work_ps, 2007000.0);
    for (char const* const text : {"", " ", "2", "2:", ":2", "2:0", "2:-1",
             "2:2.5", "x:2", "2:x", "-1:2", "nan:2", "inf:2", "2e6:2",
             "8:4,2:2", "2:2,2:4", "2:2,", ",2:2", "2:2;8:4", "2 2:2"})
    {
        HPX_TEST(ex::detail::parse_cores_by_work(text).empty());
    }

    // as configured: for the parallel_executor 2:2,8:4 for all numbers of
    // worker threads, and 1:3 for 1000; the fork_join_executor's starts
    // with one core; the suspending one has none
    auto const parallel =
        ex::detail::get_executor_chunking_costs("parallel", 2);
    HPX_TEST(parallel.cores_by_work != nullptr);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel, 1.999e6), 1u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel, 2e6), 2u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel, 7.999e6), 2u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel, 8e6), 4u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel, 1e12), 4u);

    auto const parallel_1000 =
        ex::detail::get_executor_chunking_costs("parallel", 1000);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel_1000, 0.999e6), 1u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel_1000, 1e6), 3u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(parallel_1000, 1e12), 3u);

    auto const fork_join =
        ex::detail::get_executor_chunking_costs("fork_join", 2);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(fork_join, 0.0), 1u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(fork_join, 2.999e6), 1u);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(fork_join, 3e6), 2u);

    auto const suspending =
        ex::detail::get_executor_chunking_costs("suspending_fork_join", 2);
    HPX_TEST(suspending.cores_by_work == nullptr);
    HPX_TEST_EQ(ex::detail::get_cores_by_work(suspending, 1e12), 0u);

    // the smallest work from which a table gives more than one core
    HPX_TEST_EQ(bounds_of(0).cores_by_work_from, 1e6);
    HPX_TEST_EQ(bounds_of(1).cores_by_work_from, 3e6);
    HPX_TEST_EQ(
        bounds_of(2).cores_by_work_from, (std::numeric_limits<double>::max)());

    // the table replaces the cores computed from the costs (a cost of a
    // core of 100 ns: from 400 ns on more than one core, 8 for 8 us)
    hpx::execution::parallel_executor exec;
    std::size_t const available = ex::processing_units_count(exec);
    if (available != 1000)
    {
        ex::task_size_chunk_size const configured;
        HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 1999), 1u);
        HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 2000),
            (std::min) (std::size_t(2), available));
        HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 8000),
            (std::min) (std::size_t(4), available));

        // one core without asking the executor below both the costs' 400 ns
        // and the table's 1 us for 1000 worker threads, and maybe more from
        // that 1 us on (in between, the chunks of the executor's minimal
        // chunk time may keep a loop on one core); one core told without
        // asking the executor is what it gives
        HPX_TEST(configured.runs_on_one_core(exec, 1ns, 399));
        HPX_TEST(!configured.runs_on_one_core(exec, 1ns, 1000));
        for (std::size_t const count : {399, 400, 999, 1000, 1999, 2000})
        {
            if (configured.runs_on_one_core(exec, 1ns, count))
            {
                HPX_TEST_EQ(
                    configured.processing_units_count(exec, 1ns, count), 1u);
            }
        }

        // the suspending executor computes its cores from the costs
        ex::suspending_fork_join_executor suspending_exec;
        HPX_TEST_EQ(
            configured.processing_units_count(suspending_exec, 1ns, 8000),
            (std::min) (std::size_t(8),
                ex::processing_units_count(suspending_exec)));
    }

    // the shared suspending executor may run a loop through its
    // parallel_executor: the smaller of the two
    HPX_TEST_EQ(ex::detail::min_chunking_cost_bounds(bounds_of(0), bounds_of(2))
                    .cores_by_work_from,
        1e6);

    return hpx::local::finalize();
}

// the compiled-in cost of a continuation, from the first runtime without a
// value (negative until then)
std::chrono::nanoseconds compiled_continuation_cost(-1);

int hpx_main_compiled()
{
    // a runtime started without the configuration entries uses the compiled
    // defaults again
    auto const defaults = ex::detail::get_task_size_chunk_size_defaults();
    HPX_TEST(defaults.min_chunk_time == 2500ns);
    HPX_TEST_EQ(defaults.chunks_per_core, 8u);
    HPX_TEST_EQ(defaults.copy_bytes_per_ns, 16u);
    HPX_TEST(ex::detail::get_executor_min_chunk_time("fork_join", 2) ==
        defaults.min_chunk_time);
    HPX_TEST_EQ(ex::detail::get_min_iteration_time_ps(), 0);
    HPX_TEST(ex::detail::get_core_cost() == 0ns);
    HPX_TEST(ex::detail::get_start_cost() == 0ns);
    HPX_TEST(
        ex::detail::get_executor_chunking_costs("parallel", 2).cores_by_work ==
        nullptr);
    HPX_TEST_EQ(
        bounds_of(0).cores_by_work_from, (std::numeric_limits<double>::max)());
    // the compiled-in cost of a continuation, the same for every runtime
    // without a value of its own, also for one with a value of 0 or out of
    // range
    if (compiled_continuation_cost.count() < 0)
    {
        compiled_continuation_cost = ex::detail::get_continuation_cost();
    }
    HPX_TEST(ex::detail::get_continuation_cost() == compiled_continuation_cost);
    HPX_TEST(compiled_continuation_cost.count() > 0);
    // a default per kind of executor: the fork-join executors (and those of
    // other kinds) get the compiled-in global value, a parallel_executor,
    // which wakes another worker for a continuation, a larger one
    HPX_TEST(ex::detail::get_default_continuation_cost("fork_join") ==
        compiled_continuation_cost);
    HPX_TEST(ex::detail::get_default_continuation_cost(
                 "suspending_fork_join") == compiled_continuation_cost);
    HPX_TEST(ex::detail::get_default_continuation_cost("parallel") >
        compiled_continuation_cost);
    HPX_TEST(ex::get_chunking_costs(hpx::execution::parallel_executor())
                 .continuation_cost ==
        ex::detail::get_default_continuation_cost("parallel"));
    {
        ex::fork_join_executor const exec;
        HPX_TEST(ex::get_chunking_costs(exec).continuation_cost ==
            compiled_continuation_cost);
    }
    {
        ex::suspending_fork_join_executor const exec;
        HPX_TEST(ex::get_chunking_costs(exec).continuation_cost ==
            compiled_continuation_cost);
    }
    HPX_TEST(ex::get_chunking_costs(hpx::execution::sequenced_executor())
                 .continuation_cost == compiled_continuation_cost);
    HPX_TEST(!ex::detail::has_executor_compositions());

    // 8 chunks of 2.5 us on the fork_join_executor: a loop shorter than 20
    // us runs on one core
    {
        auto const bounds = bounds_of(1);
        HPX_TEST(bounds.min_chunk_time == 2500ns);
        HPX_TEST(bounds.core_cost == 0ns);
        HPX_TEST(bounds.start_cost == 0ns);
        HPX_TEST(bounds.without_core_cost);
        HPX_TEST_EQ(bounds.single_core_work, 20.0e6);
    }

    // the parallel_executor and the suspending fork-join executors get the
    // defaults of their kind
    check_parallel_defaults();
    check_suspending_defaults();

    // on the parallel_executor below its start cost, 12 us
    ex::task_size_chunk_size const configured;
    hpx::execution::parallel_executor exec;
    HPX_TEST(configured.runs_on_one_core(exec, 1ns, 11999));
    HPX_TEST(!configured.runs_on_one_core(exec, 1ns, 12000));
    HPX_TEST_EQ(configured.processing_units_count(exec, 1ns, 11999), 1u);

    // through the customization point, also with the parameters joined with
    // others, and on an executor without costs of its own, which gets the
    // global defaults
    HPX_TEST(ex::runs_on_one_core(configured, exec, 1ns, 11999));
    HPX_TEST(!ex::runs_on_one_core(configured, exec, 1ns, 12000));
    auto const joined =
        ex::join_executor_parameters(configured, ex::max_num_chunks(4));
    HPX_TEST(ex::runs_on_one_core(joined, exec, 1ns, 11999));
    HPX_TEST(!ex::runs_on_one_core(joined, exec, 1ns, 12000));

    // a minimal run time of a chunk given to the parameters caps the cores
    // the costs give: 100 us of work in chunks of at least 50 us, 2 per
    // core, is one core, 1 ms 10 (the costs alone: 11 and 37)
    ex::task_size_chunk_size const given(50us, 2);
    std::size_t const available = ex::processing_units_count(exec);
    HPX_TEST_EQ(given.processing_units_count(exec, 100ns, 1000), 1u);
    HPX_TEST(given.runs_on_one_core(exec, 100ns, 999));
    HPX_TEST_EQ(given.processing_units_count(exec, 100ns, 10000),
        (std::min) (std::size_t(10), available));
    HPX_TEST_EQ(configured.processing_units_count(exec, 100ns, 1000),
        (std::min) (std::size_t(11), available));

    hpx::execution::sequenced_executor seq_exec;
    static_assert(!ex::detail::has_configured_chunking_costs_v<
        hpx::execution::sequenced_executor>);
    HPX_TEST(ex::runs_on_one_core(configured, seq_exec, 1ns, 19999));
    HPX_TEST(!ex::runs_on_one_core(configured, seq_exec, 1ns, 20000));

    // without task_size_chunk_size it can't be told
    HPX_TEST(!ex::runs_on_one_core(ex::max_num_chunks(4), exec, 1ns, 1));

    return hpx::local::finalize();
}

int hpx_main_cache()
{
    // the executors, which cache their costs (see the test
    // chunking_costs_cache), answer with the values configured after they
    // were asked; the shared executor with those of its shared instance
    // while that has free slots (nothing else runs here)
    hpx::execution::parallel_executor parallel;
    ex::fork_join_executor fork_join;
    ex::suspending_fork_join_executor suspending;
    ex::shared_suspending_fork_join_executor shared;
    hpx::experimental::for_loop(
        hpx::execution::par.on(suspending), 0, 100, [](int) {});
    hpx::experimental::for_loop(
        hpx::execution::par.on(shared), 0, 100, [](int) {});

    // a different value for each executor
    auto const configure = [](std::chrono::nanoseconds const cost) {
        ex::detail::set_executor_min_chunk_times(
            {ex::detail::executor_min_chunk_time{
                 "parallel", 0, -1ns, cost, -1ns},
                ex::detail::executor_min_chunk_time{
                    "fork_join", 0, -1ns, cost + 10ns, -1ns},
                ex::detail::executor_min_chunk_time{
                    "suspending_fork_join", 0, -1ns, cost + 20ns, -1ns}});
    };
    for (auto const cost : {300ns, 400ns, 500ns})
    {
        configure(cost);
        for (int i = 0; i != 2; ++i)
        {
            HPX_TEST(ex::get_chunking_costs(parallel).core_cost == cost);
            HPX_TEST(
                ex::get_chunking_costs(fork_join).core_cost == cost + 10ns);
            HPX_TEST(
                ex::get_chunking_costs(suspending).core_cost == cost + 20ns);
            HPX_TEST(ex::get_chunking_costs(shared).core_cost == cost + 20ns);
        }
    }

    // executors on fewer cores of the same pool share its cache, by key
    ex::detail::set_executor_min_chunk_times(
        {ex::detail::executor_min_chunk_time{"parallel", 1, -1ns, 600ns},
            ex::detail::executor_min_chunk_time{"parallel", 0, -1ns, 700ns}});
    auto const one = ex::with_processing_units_count(parallel, 1);
    for (int i = 0; i != 2; ++i)
    {
        HPX_TEST(ex::get_chunking_costs(one).core_cost == 600ns);
        HPX_TEST(ex::get_chunking_costs(parallel).core_cost ==
            (hpx::get_num_worker_threads() == 1 ? 600ns : 700ns));
    }

    return hpx::local::finalize();
}

// The defaults of kinds of executors outside the core library
// (register_executor_kind_defaults): those of a device in place of the
// global values, each where it isn't configured, those of a host executor
// as HPX's own kinds' (as a set, under the configured global values).
int hpx_main_registered()
{
    // a device's own defaults, not the configured global values
    auto const device_4 =
        ex::detail::get_executor_chunking_costs("test_device", 4);
    HPX_TEST(device_4.min_chunk_time == 4us);
    HPX_TEST(device_4.core_cost == 2800ns);
    HPX_TEST(device_4.start_cost == 0ns);
    HPX_TEST(device_4.continuation_cost == 900ns);

    // a value configured for the device replaces only its default
    auto const device_8 =
        ex::detail::get_executor_chunking_costs("test_device", 8);
    HPX_TEST(device_8.min_chunk_time == 4us);
    HPX_TEST(device_8.core_cost == 1500ns);
    HPX_TEST(device_8.start_cost == 0ns);

    // a device's minimal run time of 0 is the compiled-in one, not the
    // configured global one
    auto const bare = ex::detail::get_executor_chunking_costs("test_bare", 2);
    HPX_TEST(bare.min_chunk_time == 2500ns);
    HPX_TEST(bare.core_cost == 100ns);
    // and its continuation cost of 0 the compiled-in default of the
    // executors other than the parallel_executor
    HPX_TEST(bare.continuation_cost == 350ns);

    // a host kind's defaults under the configured global values
    auto const host = ex::detail::get_executor_chunking_costs("test_host", 2);
    HPX_TEST(host.min_chunk_time == 20us);
    HPX_TEST(host.core_cost == 5us);
    HPX_TEST(host.start_cost == 7us);
    HPX_TEST(host.continuation_cost == 12us);

    // and none of them where one of its values is configured
    auto const configured =
        ex::detail::get_executor_chunking_costs("test_host_configured", 2);
    HPX_TEST(configured.min_chunk_time == 20us);
    HPX_TEST(configured.core_cost == 5us);
    HPX_TEST(configured.start_cost == 100ns);

    // registered while the runtime runs, with a value already configured
    HPX_TEST(ex::detail::register_executor_kind_defaults(
        {"test_late", 1us, 3us, 230ns}));
    auto const late = ex::detail::get_executor_chunking_costs("test_late", 2);
    HPX_TEST(late.min_chunk_time == 20us);
    HPX_TEST(late.core_cost == 600ns);
    HPX_TEST(late.start_cost == 7us);

    auto const defaults =
        ex::detail::get_kind_default_chunking_costs("test_device");
    HPX_TEST(defaults.min_chunk_time == 4us);
    HPX_TEST(defaults.core_cost == 2800ns);
    HPX_TEST(defaults.start_cost == 0ns);
    HPX_TEST(defaults.continuation_cost == 900ns);

    // not again, not for HPX's executors, not with a name that is empty or
    // too long, or with a negative value
    HPX_TEST(!ex::detail::register_executor_kind_defaults(
        {"test_device", 1us, 1us, 1us}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults(
        {"parallel", 1us, 1us, 1us}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults(
        {"fork_join", 1us, 1us, 1us}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults({"", 1us, 1us, 1us}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults(
        {std::string_view("abcdefghijklmnopqrstuvwxyz0123456"), 1us, 1us,
            1us}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults(
        {"test_negative", 1us, -1us, 1us}));

    // up to max_registered_kinds kinds (5 are registered)
    static_assert(ex::detail::max_registered_kinds == 8);
    HPX_TEST(ex::detail::register_executor_kind_defaults({"test_6"}));
    HPX_TEST(ex::detail::register_executor_kind_defaults({"test_7"}));
    HPX_TEST(ex::detail::register_executor_kind_defaults({"test_8"}));
    HPX_TEST(!ex::detail::register_executor_kind_defaults({"test_9"}));

    return hpx::local::finalize();
}

struct two_worker_executor
{
    ex::chunking_costs query(ex::get_chunking_costs_t) const noexcept
    {
        return {};
    }

    std::size_t query(ex::processing_units_count_t, ex::null_parameters_t,
        hpx::chrono::steady_duration const&, std::size_t) const noexcept
    {
        return 2;
    }
};

void check_balanced_chunk_size_overflow()
{
    std::size_t const max = (std::numeric_limits<std::size_t>::max)();
    hpx::execution::sequenced_executor exec;

    ex::task_size_chunk_size const one_chunk_per_core(0ns, 1);
    HPX_TEST_EQ(
        one_chunk_per_core.get_chunk_size(exec, 1ns, 2, max), max / 2 + 1);

    ex::task_size_chunk_size const many_chunks_per_core(0ns, max / 2 + 1);
    HPX_TEST_EQ(many_chunks_per_core.get_chunk_size(exec, 1ns, 2, 2), 1u);

    two_worker_executor two_workers;
    ex::task_size_chunk_size const max_chunks_per_core(0ns, max);
    auto const workers =
        max_chunks_per_core.processing_units_count(two_workers, 1us, 16);
    HPX_TEST_EQ(workers, 2u);
    HPX_TEST_EQ(
        max_chunks_per_core.get_chunk_size(two_workers, 1us, workers, 16), 1u);
}

int main(int argc, char* argv[])
{
    check_balanced_chunk_size_overflow();

    // before the runtime starts, as from a static initializer of a module
    HPX_TEST(ex::detail::register_executor_kind_defaults(
        {"test_device", 4us, 0ns, 2800ns, 900ns, true}));
    HPX_TEST(ex::detail::register_executor_kind_defaults(
        {"test_bare", 0ns, 0ns, 100ns, 0ns, true}));
    HPX_TEST(ex::detail::register_executor_kind_defaults(
        {"test_host", 1us, 3us, 230ns}));
    HPX_TEST(ex::detail::register_executor_kind_defaults(
        {"test_host_configured", 1us, 3us, 230ns}));

    // outside the runtime a parallel_executor of a given number of cores
    // still answers with the values configured for it (it caches nothing:
    // there is no pool)
    {
        ex::detail::set_executor_min_chunk_times(
            {ex::detail::executor_min_chunk_time{"parallel", 2, -1ns, 800ns}});
        auto const two = ex::with_processing_units_count(
            hpx::execution::parallel_executor(), 2);
        for (int i = 0; i != 2; ++i)
        {
            HPX_TEST(ex::get_chunking_costs(two).core_cost == 800ns);
        }
        ex::detail::reset_task_size_chunk_size_defaults();
        ex::detail::set_executor_min_chunk_times({});
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.min_chunk_time_us=20",
            "hpx.task_size_chunk_size.core_cost_ns=5000",
            "hpx.task_size_chunk_size.start_cost_ns=7000",
            "hpx.task_size_chunk_size.continuation_cost_ns=12000",
            "hpx.task_size_chunk_size.test_device.8.core_cost_ns!=1500",
            std::string("hpx.task_size_chunk_size.test_host_configured.") +
                "start_cost_ns!=100",
            "hpx.task_size_chunk_size.test_late.core_cost_ns!=600"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_registered, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.min_chunk_time_us=20",
            "hpx.task_size_chunk_size.chunks_per_core=2",
            "hpx.task_size_chunk_size.copy_bytes_per_ns=32"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_configured, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {
            "hpx.task_size_chunk_size.fork_join.min_chunk_time_us!=0.5",
            "hpx.task_size_chunk_size.fork_join.2.min_chunk_time_us!=0.25",
            "hpx.task_size_chunk_size.fork_join.4.min_chunk_time_us!=0.75",
            "hpx.task_size_chunk_size.fork_join.x.min_chunk_time_us!=1",
            "hpx.task_size_chunk_size.parallel.min_chunk_time_us!=10"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_executors, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.min_iteration_time_ps=400",
            "hpx.task_size_chunk_size.core_cost_ns=500"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_floor_and_cost, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.core_cost_ns=100",
            "hpx.task_size_chunk_size.parallel.core_cost_ns!=300",
            "hpx.task_size_chunk_size.parallel.start_cost_ns!=5000",
            "hpx.task_size_chunk_size.fork_join.2.start_cost_ns!=20000",
            "hpx.task_size_chunk_size.fork_join.core_cost_ns!=-5",
            "hpx.task_size_chunk_size.continuation_cost_ns=12000",
            "hpx.task_size_chunk_size.parallel.continuation_cost_ns!=30000",
            "hpx.task_size_chunk_size.fork_join.2.continuation_cost_ns!=8000",
            "hpx.task_size_chunk_size.fork_join.continuation_cost_ns!=-1",
            std::string("hpx.task_size_chunk_size.suspending_fork_join.2.") +
                "continuation_cost_ns!=40000"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_executor_costs, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {
            "hpx.task_size_chunk_size.parallel.start_cost_ns!=6000",
            "hpx.task_size_chunk_size.parallel.core_cost_ns!=100",
            "hpx.task_size_chunk_size.fork_join.start_cost_ns!=3000",
            "hpx.task_size_chunk_size.fork_join.core_cost_ns!=100",
            "hpx.task_size_chunk_size.suspending_fork_join.start_cost_ns!=2000",
            "hpx.task_size_chunk_size.suspending_fork_join.core_cost_ns!=100"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_executor_bounds, argc, argv, init_args),
            0, "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.parallel.core_cost_ns!=300",
            "hpx.task_size_chunk_size.parallel.2.core_cost_ns!=400",
            "hpx.task_size_chunk_size.parallel.2k0.core_cost_ns!=500",
            "hpx.task_size_chunk_size.parallel.1k0_1k1.core_cost_ns!=700",
            "hpx.task_size_chunk_size.parallel.0k1.core_cost_ns!=900",
            "hpx.task_size_chunk_size.parallel.1k0_1k0.core_cost_ns!=900"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_compositions, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.task_size_chunk_size.core_cost_ns=100",
            "hpx.task_size_chunk_size.parallel.cores_by_work_us!=2:2,8:4",
            "hpx.task_size_chunk_size.parallel.1000.cores_by_work_us!=1:3",
            "hpx.task_size_chunk_size.fork_join.cores_by_work_us!=0.5:1,3:2",
            std::string("hpx.task_size_chunk_size.suspending_fork_join."
                        "cores_by_work_us!=") +
                "8:4,2:2"};

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_cores_by_work, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main_compiled, argc, argv), 0,
        "HPX main exited with non-zero status");

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main_cache, argc, argv), 0,
        "HPX main exited with non-zero status");

    // configured values out of range are ignored, the compiled defaults are
    // used instead
    std::vector<std::vector<std::string>> const out_of_range = {
        {"hpx.task_size_chunk_size.min_chunk_time_us=-1",
            "hpx.task_size_chunk_size.chunks_per_core=1025"},
        {"hpx.task_size_chunk_size.chunks_per_core=0"},
        {"hpx.task_size_chunk_size.copy_bytes_per_ns=0"},
        {"hpx.task_size_chunk_size.copy_bytes_per_ns=4097"},
        {"hpx.task_size_chunk_size.min_chunk_time_us=2000000"},
        {"hpx.task_size_chunk_size.min_chunk_time_us=nan"},
        {"hpx.task_size_chunk_size.min_chunk_time_us=inf"},
        {"hpx.task_size_chunk_size.min_iteration_time_ps=-1",
            "hpx.task_size_chunk_size.core_cost_ns=2000000",
            "hpx.task_size_chunk_size.start_cost_ns=-1",
            "hpx.task_size_chunk_size.continuation_cost_ns=2000000"},
        {"hpx.task_size_chunk_size.continuation_cost_ns=-1"},
        {"hpx.task_size_chunk_size.continuation_cost_ns=0",
            "hpx.task_size_chunk_size.parallel.continuation_cost_ns!=0"},
        {"hpx.task_size_chunk_size.fork_join.min_chunk_time_us!=-1",
            "hpx.task_size_chunk_size.fork_join.2.min_chunk_time_us!=nan"},
        {"hpx.task_size_chunk_size.parallel.cores_by_work_us!=8:4,2:2",
            "hpx.task_size_chunk_size.parallel.2.cores_by_work_us!=x"}};
    for (auto const& cfg : out_of_range)
    {
        hpx::local::init_params init_args;
        init_args.cfg = cfg;

        HPX_TEST_EQ_MSG(
            hpx::local::init(hpx_main_compiled, argc, argv, init_args), 0,
            "HPX main exited with non-zero status");
    }

    return hpx::util::report_errors();
}
