//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The loops of task_size_single_loop: their data, the shapes and executors they
// run with, and what the driver knows about each. Every family of algorithms
// has its own source file, which instantiates its loops for all executors: the
// compiler decides about one family without the others, so that a
// change to an algorithm doesn't change the code measured for the rest.

#pragma once

#include <hpx/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/threading_base.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace single_loop {

    namespace ex = hpx::execution::experimental;

    // the shape of a loop as the executor parameters decided it
    struct decision
    {
        std::size_t cores = 0;
        std::size_t chunk_size = 0;
        std::int64_t iteration_ps = 0;
        // what the algorithm says about its iteration: the bytes it reads and
        // writes, and the factor of their time (0: none of its own)
        std::size_t bytes = 0;
        float factor = 0.f;
    };

    // The executor parameters the loops run with: the given cores and chunk
    // size, whatever the loop body, or, without cores, what
    // task_size_chunk_size decides, which is recorded in the given decision (a
    // plain pointer: an algorithm may copy the parameters into each of its
    // chunks; a loop that records isn't timed). One type for all three: with
    // one for each, the loops of a source file were so many that GCC 13 stopped
    // inlining the operations of some.
    struct shape
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&& exec, F&& f, std::size_t const count) const
        {
            if (cores != 0)
            {
                return std::chrono::nanoseconds(1);
            }
            auto const time = tscs.measure_iteration(exec, f, count);
            if (record != nullptr)
            {
                record->iteration_ps = time.as_picoseconds().count();
                auto const timing =
                    hpx::traits::get_task_timing<std::decay_t<F>>::call(f);
                record->bytes = timing.bytes;
                record->factor = timing.factor;
            }
            return time;
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const
        {
            if (cores != 0)
            {
                return cores;
            }
            std::size_t const chosen =
                tscs.processing_units_count(exec, iteration_duration, count);
            if (record != nullptr)
            {
                record->cores = chosen;
            }
            return chosen;
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const num_cores, std::size_t const count) const
        {
            if (cores != 0)
            {
                return chunk_size;
            }
            std::size_t const chosen =
                tscs.get_chunk_size(exec, iteration_duration, num_cores, count);
            if (record != nullptr)
            {
                record->chunk_size = chosen;
            }
            return chosen;
        }

        // one core and one chunk: the loop takes the path of a small loop, on
        // the calling thread (which doesn't ask for the cores and the chunk
        // size, so a loop that records them never does)
        template <typename Executor>
        bool runs_on_one_core(Executor const& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const noexcept
        {
            if (cores != 0)
            {
                return cores == 1 && chunk_size >= count;
            }
            return record == nullptr &&
                tscs.runs_on_one_core(exec, iteration_duration, count);
        }

        std::size_t cores = 0;
        std::size_t chunk_size = 0;
        decision* record = nullptr;
        ex::task_size_chunk_size tscs = {};
    };
}    // namespace single_loop

template <>
struct hpx::execution::experimental::is_executor_parameters<single_loop::shape>
  : std::true_type
{
};

namespace single_loop {

    // the executors a loop runs with
    using executor = std::variant<hpx::execution::parallel_executor,
        ex::shared_suspending_fork_join_executor,
        ex::suspending_fork_join_executor, ex::fork_join_executor>;

    // an element that isn't arithmetic, so that no datapar kernel applies:
    // the element-wise loops of the algorithms without a predicate (the
    // _scalar twins of reverse and swap_ranges)
    struct boxed
    {
        double value = 0.0;

        bool operator==(boxed const&) const = default;
    };

    // the data of a loop: inputs a and b (and their values, to write them
    // back), the outputs c and rest, chars for equal on chars, ones
    struct data
    {
        explicit data(std::size_t n, std::uint64_t seed = 42);

        std::vector<double> a, b, c;
        std::vector<double> rest;
        std::vector<double> values_a, sorted_b;
        // about every other element of the first half of b, in order
        std::vector<double> some_b, values_some_b;
        std::vector<char> chars_a, chars_b;
        // all the same: sorted, and a heap
        std::vector<double> ones;
        std::vector<double> coin, values_coin;
        // whether a loop has changed coin since it got its values
        bool coin_changed = false;
        std::vector<boxed> boxed_c, boxed_rest;
    };

    // the array a loop reads
    enum class input
    {
        random,           // a
        sorted_halves,    // b
        coin,             // coin
        ones              // ones
    };

    struct traits
    {
        // runs without --loops
        bool by_default = false;
        input reads = input::random;
        // changes coin, which gets its values back before the next loop that
        // reads it (see restore)
        bool changes_input = false;
        // 0: the algorithm runs several loops, HPX's bytes are those of the
        // last one only, and no factor is measured
        std::size_t elements_per_iteration = 1;
    };

    struct loop
    {
        // runs the loop once and gives the time it took: the calls through
        // the pointer and the policy it makes aren't part of the time
        std::chrono::nanoseconds run(
            executor const& exec, shape const& s, data& d) const
        {
            d.coin_changed = d.coin_changed || properties.changes_input;
            return call(exec, s, d);
        }

        std::string_view name;
        traits properties;
        std::chrono::nanoseconds (*call)(
            executor const& exec, shape const& s, data& d);
    };

    // The loop that calls the (captureless) function f with a policy, for each
    // of the executors, and the data.
    template <typename F>
    loop make_loop(std::string_view const name, traits const properties, F)
    {
        return {name, properties,
            [](executor const& exec, shape const& s, data& d) {
                return std::visit(
                    [&](auto const& e) {
                        auto const policy = hpx::execution::par.on(e).with(s);
                        auto const start = std::chrono::steady_clock::now();
                        F{}(policy, d);
                        return std::chrono::duration_cast<
                            std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now() - start);
                    },
                    exec);
            }};
    }

    // the loops of each family, defined in <family>.cpp
    std::vector<loop> copy_loops();
    std::vector<loop> copy_if_loops();
    std::vector<loop> transform_loops();
    std::vector<loop> reduce_loops();
    std::vector<loop> equal_loops();
    std::vector<loop> mismatch_loops();
    std::vector<loop> lexicographical_compare_loops();
    std::vector<loop> find_loops();
    std::vector<loop> all_any_none_loops();
    std::vector<loop> minmax_loops();
    std::vector<loop> merge_loops();
    std::vector<loop> set_operation_loops();
    std::vector<loop> count_loops();
    std::vector<loop> replace_loops();
    std::vector<loop> remove_loops();
    std::vector<loop> unique_loops();
    std::vector<loop> swap_ranges_loops();
    std::vector<loop> reverse_loops();
    std::vector<loop> rotate_loops();
    std::vector<loop> partition_loops();
    std::vector<loop> scan_loops();
    std::vector<loop> adjacent_difference_loops();
    std::vector<loop> neighbours_loops();

    // gives coin its values back if the given loop reads it and an earlier one
    // changed it: whatever ran before, all loops named ..._coin read coin flips
    void restore(loop const& l, data& d);

    // reads the arrays of the loops, those of the given loop last, so that they
    // are in the caches where they fit without running the loop on them
    void touch(loop const& l, data const& d);

    // writes the given ranges with all workers, worker i the block that
    // worker workers - 1 - i reads in a loop of all of them; gives the coin
    // its values back as well (see restore)
    void write_foreign(executor const& exec, std::size_t workers, data& d);

    // writes the eviction buffer with all workers
    void evict(executor const& exec, std::size_t workers,
        std::vector<char>& buffer, char value);

    struct config
    {
        std::chrono::milliseconds time_per_case;
        std::size_t min_reps;
        std::size_t max_reps;
        std::size_t evict_bytes;
        std::chrono::milliseconds warmup;
        std::chrono::microseconds pause;
    };

    enum class placement
    {
        warm,
        foreign,
        cold
    };

    char const* placement_name(placement p);

    // runs the loops round-robin with task_size_chunk_size for the time
    // given, so that the first case doesn't pay for the start of the
    // executor's workers, the first touch of the data and the clock speed
    // going up
    void warm_up(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::size_t elements);

    // what task_size_chunk_size decides for the loop, in an untimed run
    decision decide(executor const& exec, loop const& l, data& d);

    // The modes of the tool: the chosen shape against a sweep, the time per
    // element of each loop (--per_element), the factors (--factors), which look
    // up copy and the loops the _scalar ones are named after in all, and the
    // time at other copy rates (--rates).
    void run_sweep(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements);
    void run_per_element(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes);
    void run_factors(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<loop> const& all);
    void run_rates(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements);
}    // namespace single_loop
