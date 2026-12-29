//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // The elements one part of a range keeps (run t), next to each other.
    HPX_CXX_CORE_EXPORT struct kept_run
    {
        std::size_t source = 0;    // S_t
        std::size_t size = 0;      // m_t

        // set by move_runs_together:
        std::size_t dest = 0;     // D_t
        std::size_t front = 0;    // f_t
        // where step 1 leaves the front
        std::size_t front_at = 0;
        // the node of the front in the graph of step 2
        std::uint32_t node = 0;
    };

    // The iterators whose elements move_runs_together moves. Those with proxies
    // for their elements don't: for std::vector<bool> two jobs may write to the
    // same word.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    concept movable_in_parallel =
        std::random_access_iterator<Iter> && std::indirectly_swappable<Iter> &&
        std::is_lvalue_reference_v<std::iter_reference_t<Iter>>;

    // Moves the elements of [first, last) to dest, which is not after first,
    // with iter_move as the sequential algorithms do (with memmove for pointers
    // to trivially copyable elements).
    HPX_CXX_CORE_EXPORT template <std::random_access_iterator Iter>
    void move_run(Iter first, Iter last, Iter dest)
    {
        if constexpr (std::indirectly_movable<Iter, Iter>)
        {
            std::ranges::move(first, last, dest);
        }
        else
        {
            std::generate_n(
                dest, std::distance(first, last), [&]() -> decltype(auto) {
                    return std::ranges::iter_move(first++);
                });
        }
    }

    // Swaps the elements i and n - 1 - i of [first, first + n) for the i in
    // [begin, end), with iter_swap.
    HPX_CXX_CORE_EXPORT template <std::random_access_iterator Iter>
    void swap_mirrored(
        Iter first, std::size_t n, std::size_t begin, std::size_t end)
    {
        auto at = [first](std::size_t const pos) {
            return std::next(
                first, static_cast<std::iter_difference_t<Iter>>(pos));
        };
        using reverse_iterator = std::reverse_iterator<Iter>;
        if constexpr (std::indirectly_swappable<Iter, reverse_iterator>)
        {
            std::ranges::swap_ranges(at(begin), at(end),
                reverse_iterator(at(n - begin)), std::unreachable_sentinel);
        }
        else
        {
            // (an iterator that has an iter_swap only for its own type)
            std::for_each(hpx::util::counting_iterator(begin),
                hpx::util::counting_iterator(end), [&](std::size_t const i) {
                    std::ranges::iter_swap(at(i), at(n - 1 - i));
                });
        }
    }

    // Moves the runs of [first, first + count) after each other to the front,
    // in parallel and in place, keeping the order of the elements; returns the
    // end of the elements kept (first + kept).
    //
    // Run t has m_t elements, starting at S_t. They go to D_t, the number of
    // elements kept before them. The territory of run t is [E_(t-1), E_t),
    // E_t = S_t + m_t: the elements dropped between the runs t-1 and t, then
    // the run. The destination of the run starts E_(t-1) - D_t elements before
    // its territory: its first f_t = min(E_(t-1) - D_t, m_t) elements (its
    // front) go to the territories before it, the others (its rest) to the
    // start of its own territory.
    //
    // Step 1 rotates each territory so that the rest is at its start, followed
    // by the front (with reversals, all territories in parallel). Step 2 moves
    // the fronts to their destinations, at the ends of the territories before
    // them: a front overwrites the fronts there, so it moves when they have
    // moved (the fronts are the nodes of a dependency graph, see
    // bulk_sync_execute_dependent), or the fronts move one after the other if
    // that's faster: with few dropped elements, where each front has the few
    // elements dropped before it, or with long chains of fronts that wait for
    // each other.
    HPX_CXX_CORE_EXPORT template <typename Executor, typename Parameters,
        std::random_access_iterator Iter>
    Iter move_runs_together(Executor&& executor, Parameters&& params,
        Iter first, std::size_t const count, std::vector<kept_run> runs)
    {
        using difference_type = std::iter_difference_t<Iter>;
        using value_type = std::iter_value_t<Iter>;

        auto at = [first](std::size_t const pos) {
            return std::next(first, static_cast<difference_type>(pos));
        };

        std::size_t kept = 0;
        std::for_each(runs.begin(), runs.end(), [&kept](kept_run& run) {
            run.dest = kept;
            kept += run.size;
        });

        // the jobs of a step: move the elements [a, a + n) to b, or reverse
        // [a, a + n) (swap the elements i and n - 1 - i for i in [b, c))
        struct job
        {
            bool reverse = false;
            std::size_t a = 0;
            std::size_t n = 0;
            std::size_t b = 0;
            std::size_t c = 0;
        };

        std::size_t const cores =
            hpx::execution::experimental::processing_units_count(
                params, executor, hpx::chrono::null_duration, count);

        // a job takes at least 16 KiB of elements, and there are about 4 jobs
        // per core for the elements of a step
        constexpr std::size_t min_job =
            (std::max) (static_cast<std::size_t>(16384 / sizeof(value_type)),
                static_cast<std::size_t>(1));
        auto job_size = [&](std::size_t elements) {
            return (std::max) (min_job, elements / (4 * cores) + 1);
        };

        // With fewer jobs than that the calling thread moves the runs, one
        // after the other: each element moves once and no step has to start.
        // Elements that aren't trivially copyable take longer to move than
        // their bytes, for them one job per core is enough for the steps.
        constexpr std::size_t jobs_per_core =
            std::is_trivially_copyable_v<value_type> ? 4 : 1;
        if (kept <= jobs_per_core * cores * min_job)
        {
            std::for_each(runs.begin(), runs.end(), [at](kept_run const& run) {
                if (run.source != run.dest)
                {
                    move_run(at(run.source), at(run.source + run.size),
                        at(run.dest));
                }
            });
            return at(kept);
        }

        // (the partitioner has told the executor of the policy the number of
        // cores, not the copy of it given here)
        auto exec = util::detail::executor_with_processing_units_count(
            HPX_FORWARD(Executor, executor), cores);

        auto add_moves = [](std::vector<job>& jobs, std::size_t a,
                             std::size_t n, std::size_t b, std::size_t chunk) {
            for (std::size_t i = 0; i < n; i += chunk)
            {
                std::size_t const len = (std::min) (chunk, n - i);
                jobs.push_back(job{false, a + i, len, b + i, 0});
            }
        };
        auto add_reverse = [](std::vector<job>& jobs, std::size_t a,
                               std::size_t n, std::size_t chunk) {
            // (chunk counts elements, a pair has two)
            std::size_t const pairs = n / 2;
            std::size_t const pair_chunk = chunk / 2 + 1;
            for (std::size_t i = 0; i < pairs; i += pair_chunk)
            {
                jobs.push_back(
                    job{true, a, n, i, (std::min) (pairs, i + pair_chunk)});
            }
        };

        auto run_job = [at](job const& j) {
            if (j.reverse)
            {
                swap_mirrored(at(j.a), j.n, j.b, j.c);
            }
            else
            {
                move_run(at(j.a), at(j.a + j.n), at(j.b));
            }
        };
        auto run_jobs = [&](std::vector<job> const& jobs) {
            if (jobs.size() == 1)
            {
                run_job(jobs.front());
            }
            else if (!jobs.empty())
            {
                hpx::parallel::execution::bulk_sync_execute(
                    exec, run_job, jobs);
            }
        };

        // step 1: rotate the territories
        std::size_t step1_elements = 0;
        std::size_t territory_begin = 0;
        for (kept_run& run : runs)
        {
            // (E_(t-1) - D_t is the number of elements dropped before the run
            // t - 1)
            run.front = (std::min) (territory_begin - run.dest, run.size);
            run.front_at = run.source;
            // (the rest moves unless it's at the start of the territory
            // already)
            std::size_t const rest = run.size - run.front;
            if (rest != 0 && run.source + run.front != territory_begin)
            {
                step1_elements += 2 * run.size;
            }
            territory_begin = run.source + run.size;
        }

        if (step1_elements != 0)
        {
            std::size_t const chunk = job_size(step1_elements);
            std::vector<job> whole, parts_of_it;
            territory_begin = 0;
            for (kept_run& run : runs)
            {
                std::size_t const rest = run.size - run.front;
                std::size_t const territory_end = run.source + run.size;
                if (rest != 0 && run.source + run.front != territory_begin)
                {
                    std::size_t const gap = run.source - territory_begin;
                    if (run.front == 0 && gap >= rest)
                    {
                        // no overlap: move the rest
                        add_moves(
                            whole, run.source, rest, territory_begin, chunk);
                    }
                    else
                    {
                        // [gap][front][rest] -> [rest^r]
                        // [front^r][gap^r] -> [rest][front]..
                        add_reverse(whole, territory_begin,
                            territory_end - territory_begin, chunk);
                        add_reverse(parts_of_it, territory_begin, rest, chunk);
                        add_reverse(parts_of_it, territory_begin + rest,
                            run.front, chunk);
                        run.front_at = territory_begin + rest;
                    }
                }
                territory_begin = territory_end;
            }
            run_jobs(whole);
            run_jobs(parts_of_it);
        }

        // step 2: move the fronts; a front goes before its territory and after
        // the fronts it overwrites
        std::size_t step2_elements = 0;
        for (kept_run const& run : runs)
        {
            step2_elements += run.front;
        }
        if (step2_elements == 0)
        {
            return at(kept);
        }

        // The fronts are the nodes of a graph of jobs: a front waits for the
        // fronts its destination overlaps (they're in the runs before it, the
        // fronts end in order), and the levels of the graph are the longest
        // chain of fronts that wait for each other. A job moves a chunk of a
        // front. (About two dependencies per front.)
        std::size_t const chunk = job_size(step2_elements);
        hpx::execution::experimental::dependency_graph graph;
        graph.reserve(runs.size(), 2 * runs.size());
        std::vector<std::size_t> front_run;    // of each node
        front_run.reserve(runs.size());
        std::vector<std::uint32_t> overlapped;
        for (std::size_t t = 0; t != runs.size(); ++t)
        {
            kept_run& run = runs[t];
            if (run.front == 0)
            {
                continue;
            }
            // the fronts before it that end after the start of its destination
            // and start before the end of it: the fronts start and end in
            // order, so these are next to each other
            auto const overlapped_begin = std::partition_point(
                front_run.begin(), front_run.end(), [&](std::size_t const u) {
                    return runs[u].front_at + runs[u].front <= run.dest;
                });
            auto const overlapped_end = std::partition_point(
                overlapped_begin, front_run.end(), [&](std::size_t const u) {
                    return runs[u].front_at < run.dest + run.front;
                });
            overlapped.clear();
            std::transform(overlapped_begin, overlapped_end,
                std::back_inserter(overlapped),
                [&](std::size_t const u) { return runs[u].node; });
            run.node = graph.add_node(
                static_cast<std::uint32_t>((run.front + chunk - 1) / chunk),
                overlapped);
            front_run.push_back(t);
        }
        graph.finish();
        std::size_t const fronts = graph.nodes();
        std::size_t const longest_chain = graph.levels();

        // the job j moves the chunk j - first_job of its front
        auto run_graph_job = [&](std::uint32_t const j) {
            std::uint32_t const node = graph.node_of(j);
            kept_run const& run = runs[front_run[node]];
            std::size_t const offset = (j - graph.first_job(node)) * chunk;
            run_job(job{false, run.front_at + offset,
                (std::min) (chunk, run.front - offset), run.dest + offset, 0});
        };

        // The fronts move one after the other if that's faster: in the time of
        // their bytes at the rate of memory (other cores wrote them in step 1),
        // or in parallel in that time over the cores plus, for each front of
        // the longest chain, its time and the cost of a front waiting for
        // another one. An executor that runs dependent jobs itself starts a job
        // that waited for another one (the continuation cost of the executor,
        // see get_chunking_costs); the others run the fronts in rounds, one for
        // each front of the longest chain (the start cost). Elements that
        // aren't trivially copyable move one after the other if they're few.
        bool one_after_the_other = false;
        if constexpr (std::is_trivially_copyable_v<value_type>)
        {
            namespace ed = hpx::execution::experimental::detail;
            std::size_t const bytes = step2_elements * sizeof(value_type);
            std::size_t const rate =
                (std::max) (ed::get_copy_bytes_per_ns(
                                (std::numeric_limits<std::size_t>::max)()),
                    std::size_t(1));
            constexpr bool runs_dependent_jobs = hpx::parallel::execution::
                detail::has_bulk_sync_execute_dependent_member<
                    std::decay_t<decltype(exec)> const&,
                    decltype(run_graph_job),
                    hpx::execution::experimental::dependency_graph>;
            auto const costs =
                hpx::execution::experimental::get_chunking_costs(exec);
            auto task_cost = runs_dependent_jobs ? costs.continuation_cost :
                                                   costs.start_cost;
            if (task_cost.count() == 0)
            {
                task_cost = costs.core_cost.count() != 0 ? costs.core_cost :
                                                           costs.min_chunk_time;
            }
            double const sequential_ns =
                static_cast<double>(bytes) / static_cast<double>(rate);
            double const front_ns = sequential_ns / static_cast<double>(fronts);
            double const parallel_ns =
                sequential_ns / static_cast<double>(cores) +
                static_cast<double>(longest_chain) *
                    (static_cast<double>(task_cost.count()) + front_ns);
            one_after_the_other = sequential_ns <= parallel_ns;
        }
        else
        {
            one_after_the_other = step2_elements <= 4 * min_job;
        }

        if (one_after_the_other)
        {
            for (kept_run const& run : runs)
            {
                if (run.front != 0)
                {
                    move_run(at(run.front_at), at(run.front_at + run.front),
                        at(run.dest));
                }
            }
            return at(kept);
        }

        // a front starts as soon as the fronts it overwrites have moved
        hpx::parallel::execution::bulk_sync_execute_dependent(
            exec, run_graph_job, graph);

        return at(kept);
    }
}    // namespace hpx::parallel::detail
