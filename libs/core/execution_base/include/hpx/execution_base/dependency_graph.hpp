//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file dependency_graph.hpp
/// \page hpx::execution::experimental::dependency_graph
/// \headerfile hpx/execution.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/execution_base/job_graph.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <ranges>
#include <span>
#include <utility>
#include <vector>
#endif

namespace hpx::execution::experimental {

    /// A graph of jobs that wait for other jobs, for the executor operations
    /// bulk_sync_execute_dependent and bulk_async_execute_dependent. The jobs
    /// are grouped in nodes: the jobs of a node may run in parallel, and they
    /// start only after all jobs of the nodes the node depends on (its
    /// predecessors) have finished. Jobs are numbered in the order their
    /// nodes are added, from zero.
    ///
    /// A graph is built once: nodes are added after their predecessors, so
    /// that the graph has no cycles, then \a finish adds the nodes that wait
    /// for each node. A finished graph is not changed while an operation runs
    /// it, so it can be run more than once.
    ///
    /// The graph is two arrays: the nodes (the first job, the first
    /// predecessor, the first successor and the level of each) and the
    /// predecessors followed by the successors of all nodes. With \a reserve,
    /// building and finishing a graph allocates each of them once.
    ///
    /// A finished graph is a static_job_graph: its run object counts the
    /// jobs and predecessors of the nodes (see start).
    HPX_CXX_CORE_EXPORT class dependency_graph
    {
    public:
        /// The type of node and job numbers.
        using size_type = std::uint32_t;

        dependency_graph() = default;

        /// Reserves room for \a nodes nodes and \a edges dependencies, to
        /// build and finish the graph without reallocations.
        void reserve(std::size_t nodes, std::size_t edges)
        {
            nodes_.reserve(nodes + 1);
            edges_.reserve(2 * edges);
        }

        /// Adds a node with \a jobs jobs (at least one) that wait for the
        /// nodes \a predecessors lists. Each of them must have been added
        /// before. The list may be the predecessors of a node of this graph.
        /// If adding the node throws, the graph is left unchanged.
        /// \returns the number of the new node.
        template <std::ranges::input_range Predecessors>
        size_type add_node(size_type jobs, Predecessors&& predecessors)
        {
            HPX_ASSERT_MSG(jobs != 0, "a node needs at least one job");
            HPX_ASSERT_MSG(!finished_, "the graph has been finished already");

            auto const node = nodes();
            HPX_ASSERT_MSG(node != (std::numeric_limits<size_type>::max)() - 1,
                "too many nodes");
            HPX_ASSERT_MSG(
                this->jobs() <= (std::numeric_limits<size_type>::max)() - jobs,
                "too many jobs");

            auto const first_predecessor = edges_.size();
            try
            {
                append_edges(predecessors);
            }
            catch (...)
            {
                edges_.resize(first_predecessor);
                throw;
            }
            std::span<size_type const> const added(
                edges_.data() + first_predecessor,
                edges_.data() + edges_.size());
            HPX_ASSERT_MSG(std::ranges::all_of(
                               added, [node](size_type p) { return p < node; }),
                "a predecessor must be added before the node");

            // one more than the highest level of the predecessors
            size_type const level = added.empty() ?
                0 :
                (std::ranges::max) (added |
                    std::views::transform(
                        [this](size_type p) { return nodes_[p].level; })) +
                    1;

            // the end of the list, which starts the next node (the last
            // operation that can throw)
            try
            {
                nodes_.push_back({nodes_.back().first_job + jobs,
                    static_cast<size_type>(edges_.size()), 0, 0});
            }
            catch (...)
            {
                edges_.resize(first_predecessor);
                throw;
            }
            nodes_[node].level = level;

            levels_ = (std::max) (levels_, level + 1);
            if (level == 0)
            {
                root_jobs_ += jobs;
            }
            return node;
        }

        /// \copydoc add_node
        size_type add_node(
            size_type jobs, std::initializer_list<size_type> predecessors)
        {
            return add_node<std::initializer_list<size_type> const&>(
                jobs, predecessors);
        }

        /// Adds the nodes that wait for each node (its successors). The
        /// graph can't be changed after that. If finishing the graph throws,
        /// the graph is left unchanged.
        void finish()
        {
            HPX_ASSERT_MSG(!finished_, "the graph has been finished already");

            size_type const n = nodes();
            if (n == 0)
            {
                finished_ = true;
                return;
            }

            // The successors of each node, after the predecessors (as many
            // as there are predecessors): make room for them first (the only
            // operation that can throw), count them, set the start of each
            // node to the end of its successors, and fill them in from the
            // back.
            auto const predecessor_edges = edges_.size();
            edges_.resize(2 * predecessor_edges);
            for (std::size_t e = 0; e != predecessor_edges; ++e)
            {
                ++nodes_[edges_[e]].first_successor;
            }
            auto end = static_cast<size_type>(predecessor_edges);
            for (node_data& node : nodes_)
            {
                end += node.first_successor;
                node.first_successor = end;
            }
            HPX_ASSERT(end == edges_.size());
            for (size_type t = n; t-- != 0;)
            {
                for (size_type const p : predecessors(t))
                {
                    edges_[--nodes_[p].first_successor] = t;
                }
            }
            finished_ = true;
        }

        /// \returns whether \a finish has been called.
        [[nodiscard]] bool finished() const noexcept
        {
            return finished_;
        }

        /// \returns the number of nodes.
        [[nodiscard]] size_type nodes() const noexcept
        {
            return static_cast<size_type>(nodes_.size() - 1);
        }

        /// \returns the number of jobs, of all nodes.
        [[nodiscard]] size_type jobs() const noexcept
        {
            return nodes_.back().first_job;
        }

        /// \returns the first job of \a node.
        [[nodiscard]] size_type first_job(size_type node) const noexcept
        {
            HPX_ASSERT(node < nodes());
            return nodes_[node].first_job;
        }

        /// \returns the job after the last job of \a node.
        [[nodiscard]] size_type last_job(size_type node) const noexcept
        {
            HPX_ASSERT(node < nodes());
            return nodes_[node + 1].first_job;
        }

        /// \returns the node of \a job: a binary search in the nodes.
        [[nodiscard]] size_type node_of(size_type job) const noexcept
        {
            HPX_ASSERT(job < jobs());
            // the last node that starts at or before the job (the first
            // jobs of the nodes increase, every node has at least one job)
            return static_cast<size_type>(std::ranges::upper_bound(nodes_, job,
                                              {}, &node_data::first_job) -
                nodes_.begin() - 1);
        }

        /// \returns the nodes \a node waits for.
        [[nodiscard]] std::span<size_type const> predecessors(
            size_type node) const noexcept
        {
            HPX_ASSERT(node < nodes());
            return {edges_.data() + nodes_[node].first_predecessor,
                edges_.data() + nodes_[node + 1].first_predecessor};
        }

        /// \returns the nodes that wait for \a node. Needs \a finish.
        [[nodiscard]] std::span<size_type const> successors(
            size_type node) const noexcept
        {
            HPX_ASSERT(finished_ && node < nodes());
            return {edges_.data() + nodes_[node].first_successor,
                edges_.data() + nodes_[node + 1].first_successor};
        }

        /// \returns the nodes that wait for no other node (the nodes of
        /// level zero), in the order they were added: a bidirectional view
        /// of the nodes that skips the others.
        [[nodiscard]] auto roots() const
        {
            return std::views::iota(size_type(0), nodes()) |
                std::views::filter(
                    [this](size_type node) { return level(node) == 0; });
        }

        /// \returns the number of jobs of the nodes that wait for no other
        /// node.
        [[nodiscard]] size_type root_jobs() const noexcept
        {
            return root_jobs_;
        }

        /// \returns the level of \a node: zero for a node that waits for
        /// nothing, else one more than the highest level of its
        /// predecessors.
        [[nodiscard]] size_type level(size_type node) const noexcept
        {
            HPX_ASSERT(node < nodes());
            return nodes_[node].level;
        }

        /// \returns the number of levels: the number of nodes in the
        /// longest chain of nodes that wait for each other.
        [[nodiscard]] size_type levels() const noexcept
        {
            return levels_;
        }

        /// The state of one run of the graph (see job_graph): the jobs of
        /// each node that haven't finished, and the predecessors of each node
        /// that haven't finished. finish may be called concurrently.
        class run_state
        {
        public:
            explicit run_state(dependency_graph const& graph)
              : graph_(&graph)
              , counters_(std::make_unique<std::atomic<size_type>[]>(
                    2 * std::size_t(graph.nodes())))
            {
                HPX_ASSERT(graph.finished());
                for (size_type node = 0; node != graph.nodes(); ++node)
                {
                    counters_[2 * std::size_t(node)].store(
                        graph.last_job(node) - graph.first_job(node),
                        std::memory_order_relaxed);
                    counters_[2 * std::size_t(node) + 1].store(
                        static_cast<size_type>(graph.predecessors(node).size()),
                        std::memory_order_relaxed);
                }
            }

            /// Reports the jobs of the roots, one node at a time.
            template <typename Sink>
            void ready(Sink&& sink) const
            {
                for (size_type const node : graph_->roots())
                {
                    sink(graph_->first_job(node), graph_->last_job(node));
                }
            }

            /// Counts \a job as finished. If it was the last job of its node,
            /// reports the jobs of the successors that waited only for it,
            /// one node at a time.
            template <typename Sink>
            void finish(size_type job, Sink&& sink)
            {
                size_type const node = graph_->node_of(job);
                if (counters_[2 * std::size_t(node)].fetch_sub(
                        1, std::memory_order_acq_rel) != 1)
                {
                    return;
                }
                for (size_type const successor : graph_->successors(node))
                {
                    if (counters_[2 * std::size_t(successor) + 1].fetch_sub(
                            1, std::memory_order_acq_rel) == 1)
                    {
                        sink(graph_->first_job(successor),
                            graph_->last_job(successor));
                    }
                }
            }

        private:
            dependency_graph const* graph_;
            std::unique_ptr<std::atomic<size_type>[]> counters_;
        };

        /// \returns the state of a new run of the finished graph (see
        /// job_graph).
        [[nodiscard]] run_state start() const
        {
            HPX_ASSERT(finished_);
            return run_state(*this);
        }

    private:
        // Appends the predecessors to edges_. They may be read from edges_
        // itself (the predecessors of a node of this graph): if edges_ has
        // to grow, its old storage is kept until all of them have been read.
        template <typename Predecessors>
        void append_edges(Predecessors& predecessors)
        {
            std::vector<size_type> old_edges;
            for (auto&& p : predecessors)
            {
                if (edges_.size() == edges_.capacity() &&
                    old_edges.capacity() == 0)
                {
                    std::vector<size_type> grown;
                    grown.reserve(
                        (std::max) (std::size_t(16), 2 * edges_.capacity()));
                    grown.assign(edges_.begin(), edges_.end());
                    old_edges.swap(edges_);
                    edges_.swap(grown);
                }
                edges_.push_back(static_cast<size_type>(p));
            }
        }

        // A node, followed by the starts of the node after the last one. The
        // jobs, predecessors and successors of a node end where the ones of
        // the next node start.
        struct node_data
        {
            size_type first_job;
            size_type first_predecessor;    // in edges_
            size_type first_successor;      // in edges_, computed by finish
            size_type level;
        };

        std::vector<node_data> nodes_{node_data{0, 0, 0, 0}};

        // the predecessors of the nodes, then (computed by finish) their
        // successors
        std::vector<size_type> edges_;

        // the number of levels, and the number of jobs of the roots
        size_type levels_ = 0;
        size_type root_jobs_ = 0;

        bool finished_ = false;
    };

    static_assert(static_job_graph<dependency_graph>);
}    // namespace hpx::execution::experimental
