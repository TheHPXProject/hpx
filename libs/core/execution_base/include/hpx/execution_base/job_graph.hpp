//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file job_graph.hpp
/// \page hpx::execution::experimental::job_graph
/// \headerfile hpx/execution.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <functional>
#include <numeric>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::execution::experimental {

    namespace detail {

        // A sink of ready jobs, for the checks of the concepts.
        struct job_sink_archetype
        {
            void operator()(std::uint32_t, std::uint32_t) const noexcept {}
        };

        template <typename Graph>
        using job_graph_run_t =
            std::remove_cvref_t<decltype(std::declval<Graph const&>().start())>;
    }    // namespace detail

    /// A graph of jobs for the executor operations
    /// bulk_sync_execute_dependent and bulk_async_execute_dependent: the jobs
    /// that are ready at the start, and the jobs that become ready when a job
    /// has finished. Jobs are std::uint32_t numbers that the graph hands out;
    /// the function of the operation gets them and maps them to its data.
    ///
    /// The state of one run of the graph is a run object, from
    /// graph.start(), so that a graph whose jobs are only known while it runs
    /// can still be run more than once:
    ///
    /// - run.ready(sink) reports the jobs that are ready at the start;
    /// - run.finish(job, sink) reports the jobs that become ready because
    ///   \a job has finished (released or created by it). It is called once
    ///   for each job that has run, concurrently from any thread.
    ///
    /// Both report the jobs to the sink as ranges, sink(first, last) for the
    /// jobs [first, last), so that a graph reports a group of jobs with one
    /// call. A run is complete when every job it reported has finished and
    /// the last of them reported nothing new.
    HPX_CXX_CORE_EXPORT template <typename Graph>
    concept job_graph = requires(Graph const& graph) { graph.start(); } &&
        requires(detail::job_graph_run_t<Graph>& run, std::uint32_t job,
            detail::job_sink_archetype const& sink) {
            run.ready(sink);
            run.finish(job, sink);
        };

    /// A job graph that is known before its first job runs: the jobs are
    /// grouped in nodes, the jobs of a node are the contiguous numbers
    /// [first_job(node), last_job(node)) and run once all jobs of the nodes
    /// predecessors(node) lists have finished. Every node has at least one
    /// job (a node without jobs would have no job that finishes it and
    /// releases its successors). The graph doesn't change while
    /// an operation runs it. Executors can plan the whole run from it, and
    /// every executor can run it level by level (see level_order).
    ///
    /// The nodes and jobs are numbered from zero, the levels are zero for the
    /// nodes that wait for nothing (roots()) and one more than the highest
    /// level of the predecessors for the others.
    ///
    /// The queries may throw while an executor plans the run, which then
    /// fails before any job runs. successors(node) is also called while the
    /// jobs run, where nothing can report an exception: it must not throw
    /// (return a view of data the graph holds, not a range it allocates).
    HPX_CXX_CORE_EXPORT template <typename Graph>
    concept static_job_graph = job_graph<Graph> &&
        requires(Graph const& graph, std::uint32_t const n) {
            { graph.finished() } -> std::convertible_to<bool>;
            { graph.nodes() } -> std::convertible_to<std::uint32_t>;
            { graph.jobs() } -> std::convertible_to<std::uint32_t>;
            { graph.first_job(n) } -> std::convertible_to<std::uint32_t>;
            { graph.last_job(n) } -> std::convertible_to<std::uint32_t>;
            { graph.node_of(n) } -> std::convertible_to<std::uint32_t>;
            { graph.level(n) } -> std::convertible_to<std::uint32_t>;
            { graph.levels() } -> std::convertible_to<std::uint32_t>;
            { graph.predecessors(n) } -> std::ranges::input_range;
            { graph.successors(n) } -> std::ranges::input_range;
            { graph.roots() } -> std::ranges::input_range;
        };

    /// The jobs of a static job graph by level. The jobs of a level depend
    /// only on jobs of the levels before it, so the levels can be run one
    /// after the other, each in parallel (on executors that can't run the
    /// graph themselves). It allocates one array, and the graph must outlive
    /// it unchanged.
    HPX_CXX_CORE_EXPORT template <static_job_graph Graph>
    class level_order
    {
    public:
        /// The type of node and job numbers.
        using size_type = std::uint32_t;

        /// Sorts the nodes of \a graph by level.
        explicit level_order(Graph const& graph)
          : graph_(&graph)
          , data_(2 * std::size_t(graph.nodes()) + graph.levels() + 2, 0)
        {
            HPX_ASSERT(graph.finished());
            size_type const n = graph.nodes();
            auto const by_level = nodes_by_level();
            auto const starts = level_starts();

            // Count the nodes of each level (in the start of the next), sum
            // the counts up, and put each node at the start of its level,
            // which then is the start of the next: shift them back.
            for (size_type t = 0; t != n; ++t)
            {
                ++starts[graph.level(t) + 1];
            }
            std::partial_sum(starts.begin(), starts.end(), starts.begin());
            for (size_type t = 0; t != n; ++t)
            {
                by_level[starts[graph.level(t)]++] = t;
            }
            std::shift_right(starts.begin(), starts.end(), 1);
            starts[0] = 0;

            // the position of the first job of each node in the jobs of all
            // levels
            auto const positions = job_positions();
            std::transform_exclusive_scan(by_level.begin(), by_level.end(),
                positions.begin(), size_type(0), std::plus<>(),
                [&graph](size_type t) {
                    return static_cast<size_type>(
                        graph.last_job(t) - graph.first_job(t));
                });
            positions.back() = graph.jobs();
        }

        /// \returns the number of levels.
        [[nodiscard]] size_type levels() const noexcept
        {
            return graph_->levels();
        }

        /// \returns the jobs of the nodes of \a level: a sized random access
        /// range, by node in the order the nodes were added, the jobs of each
        /// node in the order of their numbers. A job is found with a binary
        /// search in the nodes of the level.
        [[nodiscard]] auto jobs_of_level(size_type level) const
        {
            HPX_ASSERT(level < levels());
            auto const starts = level_starts();
            size_type const first = starts[level];
            size_type const last = starts[level + 1];
            auto const nodes = nodes_by_level().subspan(first, last - first);
            auto const positions = job_positions().subspan(first, last - first);
            auto const graph = graph_;

            return std::views::iota(
                       job_positions()[first], job_positions()[last]) |
                std::views::transform([graph, nodes, positions](
                                          size_type position) {
                    // the last node that starts at or before the position
                    auto const i =
                        std::ranges::upper_bound(positions, position) -
                        positions.begin() - 1;
                    return static_cast<size_type>(
                        graph->first_job(nodes[i]) + (position - positions[i]));
                });
        }

    private:
        Graph const* graph_;

        // The nodes by level, each level in the order the nodes were added,
        // the position of the first job of each in the jobs of all levels
        // (followed by the number of jobs), and the start of each level in
        // both (followed by the number of nodes).
        std::vector<size_type> data_;

        [[nodiscard]] std::span<size_type> nodes_by_level() noexcept
        {
            return {data_.data(), graph_->nodes()};
        }
        [[nodiscard]] std::span<size_type const> nodes_by_level() const noexcept
        {
            return {data_.data(), graph_->nodes()};
        }
        [[nodiscard]] std::span<size_type> job_positions() noexcept
        {
            return {data_.data() + graph_->nodes(),
                std::size_t(graph_->nodes()) + 1};
        }
        [[nodiscard]] std::span<size_type const> job_positions() const noexcept
        {
            return {data_.data() + graph_->nodes(),
                std::size_t(graph_->nodes()) + 1};
        }
        [[nodiscard]] std::span<size_type> level_starts() noexcept
        {
            return {data_.data() + 2 * std::size_t(graph_->nodes()) + 1,
                std::size_t(graph_->levels()) + 1};
        }
        [[nodiscard]] std::span<size_type const> level_starts() const noexcept
        {
            return {data_.data() + 2 * std::size_t(graph_->nodes()) + 1,
                std::size_t(graph_->levels()) + 1};
        }
    };
}    // namespace hpx::execution::experimental
