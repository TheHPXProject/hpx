//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/config/forceinline.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::execution::detail {

    ////////////////////////////////////////////////////////////////////////////
    // The graph of a plain bulk operation over the given number of chunks:
    // one root node for each worker, node w the chunks of worker w.
    // dependent_jobs_layout gives node w to worker w. The jobs of a node are
    // contiguous numbers, chunk_of maps them to the chunks: with depth-first
    // placement worker w has the w-th part of the chunks, with breadth-first
    // placement the chunks w, w + workers, w + 2 * workers, ...
    struct per_worker_graph
    {
        per_worker_graph() = default;

        per_worker_graph(std::uint32_t const chunks,
            std::uint32_t const workers, bool const breadth_first) noexcept
          : chunks_(chunks)
          , workers_(workers)
          , breadth_first_(breadth_first)
          , quotient_(chunks / workers)
          , remainder_(chunks % workers)
        {
            HPX_ASSERT(workers != 0 && chunks >= workers);
        }

        static constexpr bool finished() noexcept
        {
            return true;
        }
        std::uint32_t nodes() const noexcept
        {
            return workers_;
        }
        static constexpr std::uint32_t levels() noexcept
        {
            return 1;
        }
        std::uint32_t jobs() const noexcept
        {
            return chunks_;
        }
        std::uint32_t first_job(std::uint32_t const node) const noexcept
        {
            if (breadth_first_)
            {
                // the first nodes have one chunk more
                return node * quotient_ + (std::min) (node, remainder_);
            }
            return static_cast<std::uint32_t>(
                std::uint64_t(node) * chunks_ / workers_);
        }
        std::uint32_t last_job(std::uint32_t const node) const noexcept
        {
            return first_job(node + 1);
        }
        static constexpr std::uint32_t level(std::uint32_t) noexcept
        {
            return 0;
        }
        static constexpr std::array<std::uint32_t, 0> predecessors(
            std::uint32_t) noexcept
        {
            return {};
        }
        static constexpr std::array<std::uint32_t, 0> successors(
            std::uint32_t) noexcept
        {
            return {};
        }
        auto roots() const noexcept
        {
            return std::views::iota(std::uint32_t(0), workers_);
        }

        // the chunk a job stands for
        std::uint32_t chunk_of(std::uint32_t const job) const noexcept
        {
            if (!breadth_first_)
            {
                return job;
            }

            std::uint32_t const long_jobs = remainder_ * (quotient_ + 1);
            std::uint32_t const node = job < long_jobs ?
                job / (quotient_ + 1) :
                remainder_ + (job - long_jobs) / quotient_;
            return node + (job - first_job(node)) * workers_;
        }

    private:
        std::uint32_t chunks_ = 0;
        std::uint32_t workers_ = 1;
        bool breadth_first_ = false;
        std::uint32_t quotient_ = 0;
        std::uint32_t remainder_ = 0;
    };

    ////////////////////////////////////////////////////////////////////////////
    // The jobs of a static job graph laid out over a fixed number of workers,
    // for the executors that run the graph themselves: a job runs once all
    // jobs of the nodes its node waits for have finished.
    //
    // Each worker owns a block of entries, in level order; an entry is a part
    // of the job range of a node, an atomic_index_range. A node with at least
    // as many jobs as workers has a part on every worker, worker w the w-th
    // part. A smaller node is one entry: a root on the worker of its position
    // among the jobs of the roots, another node on the worker of its first
    // predecessor if that is small, else on the worker of its position in its
    // level. A per_worker_graph has its node w on worker w. Nothing is added
    // while the graph runs.
    //
    // An entry is ready once all predecessors of its node have finished, so
    // releasing a node only counts down its successors' predecessors. A worker
    // takes the jobs of an entry one by one, from the left of its own entries
    // and from the right of those of others (the other way around with
    // reverse placement). When it needs a new entry, it takes the ready one of
    // the lowest level it finds, its own on a tie, looking at the other
    // workers in the order after its own (if it may steal). It counts the
    // jobs it took from an entry and releases them at once when it leaves the
    // entry, after it found it empty.
    //
    // What a worker does when it finds nothing is up to the executor:
    // parallel_executor's tasks return and are spawned again when a node they
    // own is released (see release), the shares of a fork-join region poll.
    //
    // All arrays are in one allocation. The block of entries of each worker,
    // its forward links, and its data start on cache lines of their own. The
    // entries and links of a block are packed apart from padding between
    // workers. A forward link lets a search skip an entry whose range is
    // empty. An entry never gets jobs back, so links only move forward.
    template <typename Graph>
    class dependent_jobs_layout
    {
    public:
        static constexpr std::uint32_t no_entry =
            (std::numeric_limits<std::uint32_t>::max)();

        // the owner of a node that has a part on every worker
        static constexpr std::uint32_t all_workers = no_entry;

        // A worker takes the ready entry of the lowest level it finds, its
        // own on a tie. With HPX_DEPENDENT_JOBS_OWNER_FIRST it takes a ready
        // entry of its own whenever it has one (for comparisons only).
#if defined(HPX_DEPENDENT_JOBS_OWNER_FIRST)
        static constexpr bool lowest_level_first = false;
#else
        static constexpr bool lowest_level_first = true;
#endif

        // A part of the job range of a node, and its node and level.
        struct entry
        {
            hpx::concurrency::detail::atomic_index_range<> range;
            std::uint32_t node = 0;
            std::uint32_t level = 0;
        };

        // Where a worker takes jobs from: its current entry, the end of the
        // entry it takes them from, and the jobs it took from it that it
        // hasn't released yet.
        struct position
        {
            std::uint32_t entry = no_entry;
            bool from_left = true;
            std::uint32_t taken = 0;
        };

        explicit dependent_jobs_layout(Graph const& graph) noexcept
          : graph_(graph)
        {
            HPX_ASSERT(graph.finished());
        }

        dependent_jobs_layout(dependent_jobs_layout const&) = delete;
        dependent_jobs_layout& operator=(dependent_jobs_layout const&) = delete;

        // The most jobs of one level: no more workers than that can run at
        // the same time.
        static std::uint32_t width(Graph const& graph)
        {
            if (graph.levels() == 1)
            {
                return graph.jobs();
            }

            std::vector<std::uint32_t> jobs(graph.levels(), 0);
            for (std::uint32_t node = 0; node != graph.nodes(); ++node)
            {
                jobs[graph.level(node)] +=
                    graph.last_job(node) - graph.first_job(node);
            }
            return *std::ranges::max_element(jobs);
        }

        // Lay the entries out over the given number of workers, and set up
        // the counters of the nodes and the data of the workers.
        void lay_out(std::uint32_t workers);

        std::uint32_t workers() const noexcept
        {
            return workers_;
        }

        entry& operator[](std::uint32_t const i) noexcept
        {
            return entries_[i];
        }

        // Whether the first entry of a worker is a root.
        bool has_root_entry(std::uint32_t const worker) const noexcept
        {
            std::uint32_t const first = entry_start_[worker];
            return first != entry_end_[worker] && entries_[first].level == 0;
        }

        // A flag of a worker for the executor (parallel_executor: whether a
        // task runs for it).
        std::atomic<bool>& active(std::uint32_t const worker) noexcept
        {
            return workers_data_[worker].data_.active;
        }

        // seq_cst: an executor whose workers stop when they find nothing
        // checks again after it marks a worker as stopped, and the count
        // down in release must see one or the other.
        bool ready(std::uint32_t const node) const noexcept
        {
            return counters_[node].predecessors_left.load(
                       std::memory_order_seq_cst) == 0;
        }

        // Whether the graph has a single level: then all its entries are ready
        // from the start, and no job releases another one. (Known from
        // lay_out on: a worker that finds no more work asks for it, and may
        // do so after the last job, when the caller may have destroyed the
        // graph already.)
        bool single_level() const noexcept
        {
            if constexpr (one_node_per_worker)
            {
                return true;
            }
            else
            {
                return single_level_;
            }
        }

        // The entry a worker takes jobs from next, and whether it is its own:
        // the ready entry of the lowest level, its own on a tie (see
        // lowest_level_first). A worker sees only its own entries unless it
        // may steal. self is no_entry for a thread that isn't a worker.
        hpx::optional<std::pair<std::uint32_t, bool>> find_entry(
            std::uint32_t self, bool steal) noexcept;

        // Make the given entry the current one of a position, which has none
        // (or has left it). It takes from the left of its own entries and
        // from the right of others, or the other way around if reverse.
        static void enter(position& p,
            std::pair<std::uint32_t, bool> const found,
            bool const reverse = false) noexcept
        {
            HPX_ASSERT(p.taken == 0);
            p.entry = found.first;
            p.from_left = found.second != reverse;
        }

        // Take the next job of the current entry of a position, if any.
        hpx::optional<std::uint32_t> pop(position& p) noexcept
        {
            if (p.entry == no_entry)
            {
                return {};
            }

            auto& range = entries_[p.entry].range;
            auto job = p.from_left ? range.pop_left() : range.pop_right();
            if (job)
            {
                ++p.taken;
            }
            return job;
        }

        // Take the rest of the current entry of a position at once (after an
        // exception).
        void take_rest(position& p) noexcept
        {
            auto& range = entries_[p.entry].range;
            if (auto rest = p.from_left ? range.pop_left_chunk(1) :
                                          range.pop_right_chunk(1))
            {
                p.taken += rest->second - rest->first;
            }
        }

        // Leave the current entry of a position, once the worker has run the
        // jobs it took: release them (see release). Returns their number.
        template <typename Wake>
        std::uint32_t leave(position& p, Wake&& wake) noexcept
        {
            std::uint32_t const taken = p.taken;
            if (taken != 0)
            {
                release(entries_[p.entry].node, taken, wake);
            }
            p.entry = no_entry;
            p.taken = 0;
            return taken;
        }

        // Count finished jobs of a node. If they were the node's last jobs,
        // count down the predecessors of its successors, and call
        // wake(worker) for each worker that owns an entry of a successor
        // that waited only for this node. (The graph's queries don't throw,
        // see static_job_graph.)
        template <typename Wake>
        void release(std::uint32_t const node, std::uint32_t const count,
            Wake&& wake) noexcept
        {
            // the nodes of a graph of one level have no successors
            if (single_level())
            {
                return;
            }

            if (counters_[node].jobs_left.fetch_sub(
                    count, std::memory_order_acq_rel) != count)
            {
                return;
            }

            for (std::uint32_t const successor : graph_.successors(node))
            {
                // seq_cst, see ready
                if (counters_[successor].predecessors_left.fetch_sub(
                        1, std::memory_order_seq_cst) != 1)
                {
                    continue;
                }

                std::uint32_t const owner = owners_[successor];
                if (owner != all_workers)
                {
                    wake(owner);
                    continue;
                }
                for (std::uint32_t w = 0; w != workers_; ++w)
                {
                    wake(w);
                }
            }
        }

    private:
        // (only the graph of bulk_*_execute_dependent's chunks: another
        // graph with one node per worker still needs its dependencies)
        static constexpr bool one_node_per_worker =
            std::is_same_v<std::remove_cv_t<Graph>, per_worker_graph>;

        // the counters of a node: its jobs not released yet, and its
        // predecessors not finished yet
        struct node_counters
        {
            std::atomic<std::uint32_t> jobs_left;
            std::atomic<std::uint32_t> predecessors_left;
        };

        // the data of a worker: its first entry that may still have jobs,
        // and the flag of the executor
        struct worker_data
        {
            std::atomic<std::uint32_t> cursor;
            std::atomic<bool> active;
        };
        using padded_worker_data = hpx::util::cache_aligned_data<worker_data>;

        // An entry of a root is always ready: it doesn't need to read the
        // counters, which other workers update.
        bool entry_ready(entry const& e) const noexcept
        {
            return e.level == 0 || ready(e.node);
        }

        std::uint32_t jobs_of(std::uint32_t const node) const noexcept
        {
            HPX_ASSERT_MSG(graph_.last_job(node) > graph_.first_job(node),
                "every node of a static_job_graph needs at least one job");
            return graph_.last_job(node) - graph_.first_job(node);
        }

        // whether a node has a part on every worker
        bool is_wide(std::uint32_t const node) const noexcept
        {
            if constexpr (one_node_per_worker)
            {
                return false;
            }
            else
            {
                return workers_ > 1 && jobs_of(node) >= workers_;
            }
        }

        // The first entry of a worker that may still have jobs; moves its
        // cursor past the empty ones. Searches use forward links to skip
        // further exhausted entries. An entry never gets jobs back, so any
        // thread may move a cursor or link forward.
        std::uint32_t first_entry(std::uint32_t worker) noexcept;

        // Advance past an entry, linking over it only if it is exhausted.
        HPX_FORCEINLINE std::uint32_t next_after(std::uint32_t worker,
            std::uint32_t i, std::uint32_t& anchor, bool empty,
            std::uint32_t block_start, std::size_t block_link) noexcept;

        // The owners of the nodes (see the class comment), given the nodes
        // in level order (nullptr for a graph of one level).
        void find_owners(
            std::uint32_t const* order, std::uint32_t const* level_start);

        // Allocate the arrays: the entries of the workers, given the number
        // of entries of each worker in entry_end_ (which the arrays don't
        // exist for yet: in counts).
        void allocate(std::uint32_t const* counts);

        Graph const& graph_;
        std::uint32_t workers_ = 0;
        bool single_level_ = false;

        // all arrays below
        std::unique_ptr<std::byte[]> buffer_;

        entry* entries_ = nullptr;
        // Forward links may bypass entries whose ranges have become empty.
        std::atomic<std::uint32_t>* next_entry_ = nullptr;
        std::size_t* link_start_ = nullptr;
        padded_worker_data* workers_data_ = nullptr;
        node_counters* counters_ = nullptr;

        // the owner of each node, or all_workers
        std::uint32_t* owners_ = nullptr;

        // where the entries of each worker start and end
        std::uint32_t* entry_start_ = nullptr;
        std::uint32_t* entry_end_ = nullptr;
    };

    template <typename Graph>
    hpx::optional<std::pair<std::uint32_t, bool>>
    dependent_jobs_layout<Graph>::find_entry(
        std::uint32_t const self, bool const steal) noexcept
    {
        std::uint32_t best = no_entry;
        std::uint32_t best_level = no_entry;

        if (self != no_entry)
        {
            std::uint32_t const end = entry_end_[self];
            std::uint32_t anchor = no_entry;
            std::uint32_t const block_start = entry_start_[self];
            std::size_t const block_link = next_entry_ ? link_start_[self] : 0;
            for (std::uint32_t i = first_entry(self); i != end;)
            {
                entry const& e = entries_[i];
                bool const empty = e.range.empty();
                if (!empty && entry_ready(e))
                {
                    best = i;
                    best_level = e.level;
                    break;
                }
                i = next_after(self, i, anchor, empty, block_start, block_link);
            }
        }
        bool own = best != no_entry;

        // nothing beats a ready root
        if (steal && best_level != 0 && (lowest_level_first || !own))
        {
            std::uint32_t const start = self == no_entry ? 0 : self;
            for (std::uint32_t offset = 1; offset <= workers_; ++offset)
            {
                std::uint32_t worker = start + offset;
                if (worker >= workers_)
                    worker -= workers_;
                if (worker == self)
                    continue;

                // Entries are ordered by level, so nothing at or beyond
                // the best level can improve the current result.
                std::uint32_t const end = entry_end_[worker];
                std::uint32_t anchor = no_entry;
                std::uint32_t const block_start = entry_start_[worker];
                std::size_t const block_link =
                    next_entry_ ? link_start_[worker] : 0;
                for (std::uint32_t i = first_entry(worker);
                    i != end && entries_[i].level < best_level;)
                {
                    entry const& e = entries_[i];
                    bool const empty = e.range.empty();
                    if (!empty && entry_ready(e))
                    {
                        best = i;
                        best_level = e.level;
                        own = false;
                        break;
                    }
                    i = next_after(
                        worker, i, anchor, empty, block_start, block_link);
                }
                if (best_level == 0)
                    break;
            }
        }

        if (best == no_entry)
            return {};
        return std::pair<std::uint32_t, bool>(best, own);
    }

    template <typename Graph>
    std::uint32_t dependent_jobs_layout<Graph>::next_after(
        [[maybe_unused]] std::uint32_t const worker, std::uint32_t const i,
        std::uint32_t& anchor, bool const empty,
        std::uint32_t const block_start, std::size_t const block_link) noexcept
    {
        if constexpr (one_node_per_worker)
        {
            return i + 1;
        }
        else
        {
            HPX_ASSERT(worker < workers_);
            HPX_ASSERT(i >= entry_start_[worker] && i < entry_end_[worker]);
            if (anchor != no_entry)
            {
                HPX_ASSERT(anchor >= entry_start_[worker] && anchor < i);
            }
            if (single_level_)
                return i + 1;

            std::size_t const worker_link = block_link + (i - block_start);
            std::uint32_t const next =
                next_entry_[worker_link].load(std::memory_order_relaxed);
            HPX_ASSERT(next > i && next <= entry_end_[worker]);
            if (!empty)
            {
                anchor = i;
                return next;
            }
            if (anchor == no_entry)
                return next;

            std::size_t const anchor_link = block_link + (anchor - block_start);
            auto& link = next_entry_[anchor_link];
            std::uint32_t target = link.load(std::memory_order_relaxed);
            while (target <= i &&
                !link.compare_exchange_weak(
                    target, next, std::memory_order_relaxed))
            {
            }
            return next;
        }
    }

    template <typename Graph>
    std::uint32_t dependent_jobs_layout<Graph>::first_entry(
        std::uint32_t const worker) noexcept
    {
        // a worker has a single entry: the cursor would only cost a load of
        // another cache line
        if constexpr (one_node_per_worker)
        {
            return entry_start_[worker];
        }

        auto& cursor = workers_data_[worker].data_.cursor;
        std::uint32_t expected = cursor.load(std::memory_order_relaxed);
        std::uint32_t const end = entry_end_[worker];

        std::uint32_t first = expected;
        while (first != end && entries_[first].range.empty())
        {
            ++first;
        }

        while (expected < first &&
            !cursor.compare_exchange_weak(
                expected, first, std::memory_order_relaxed))
        {
        }
        return first;
    }

    template <typename Graph>
    void dependent_jobs_layout<Graph>::find_owners(
        std::uint32_t const* const order,
        std::uint32_t const* const level_start)
    {
        std::uint32_t const workers = workers_;
        std::uint32_t* const owners = owners_;

        if constexpr (one_node_per_worker)
        {
            HPX_ASSERT(graph_.nodes() == workers);
            for (std::uint32_t node = 0; node != workers; ++node)
            {
                owners[node] = node;
            }
            return;
        }

        // the roots, by their position among the jobs of the roots
        std::uint64_t root_jobs = 0;
        for (std::uint32_t const node : graph_.roots())
        {
            root_jobs += jobs_of(node);
        }

        std::uint64_t position = 0;
        for (std::uint32_t const node : graph_.roots())
        {
            owners[node] = is_wide(node) ?
                all_workers :
                static_cast<std::uint32_t>(position * workers / root_jobs);
            position += jobs_of(node);
        }

        // the other nodes
        for (std::uint32_t level = 1; level < graph_.levels(); ++level)
        {
            std::uint32_t const first = level_start[level];
            std::uint32_t const size = level_start[level + 1] - first;
            for (std::uint32_t i = 0; i != size; ++i)
            {
                std::uint32_t const node = order[first + i];
                if (is_wide(node))
                {
                    owners[node] = all_workers;
                    continue;
                }

                // (not const: a view may not be iterable as const; not a
                // copy: the range may not be copyable; begin is called once,
                // the range may be single-pass)
                auto&& predecessors = graph_.predecessors(node);
                auto const first = std::ranges::begin(predecessors);
                HPX_ASSERT(first != std::ranges::end(predecessors));
                std::uint32_t const owner = owners[*first];
                owners[node] = owner != all_workers ?
                    owner :
                    static_cast<std::uint32_t>(
                        std::uint64_t(i) * workers / size);
            }
        }
    }

    template <typename Graph>
    void dependent_jobs_layout<Graph>::allocate(std::uint32_t const* counts)
    {
        static_assert(std::is_trivially_destructible_v<entry> &&
            std::is_trivially_destructible_v<padded_worker_data> &&
            std::is_trivially_destructible_v<node_counters> &&
            std::is_trivially_destructible_v<std::atomic<std::uint32_t>>);

        constexpr std::size_t line = threads::get_cache_line_size();
        static_assert(line % sizeof(entry) == 0 &&
            sizeof(padded_worker_data) % line == 0);
        static_assert(line % sizeof(std::atomic<std::uint32_t>) == 0);
        constexpr std::size_t entries_per_line = line / sizeof(entry);
        constexpr std::size_t links_per_line =
            line / sizeof(std::atomic<std::uint32_t>);

        std::uint32_t const nodes = graph_.nodes();
        std::uint32_t const workers = workers_;

        // the block of each worker starts on a cache line of its own
        // (counted in std::uint64_t, the padding may overflow a 32-bit
        // std::size_t)
        std::uint64_t entries = 0;
        std::uint64_t links = 0;
        for (std::uint32_t w = 0; w != workers; ++w)
        {
            entries += (std::uint64_t(counts[w]) + entries_per_line - 1) /
                entries_per_line * entries_per_line;
            if constexpr (!one_node_per_worker)
            {
                if (!single_level_)
                {
                    links += (std::uint64_t(counts[w]) + links_per_line - 1) /
                        links_per_line * links_per_line;
                }
            }
        }

        // the entries are numbered with std::uint32_t, no_entry excluded
        if (entries >= no_entry)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "dependent_jobs_layout::allocate",
                "the graph needs more entries than the layout can number");
        }

        // the arrays, the first two on cache lines of their own (the
        // allocation is aligned for std::max_align_t only); counted in
        // std::uint64_t, the total may not fit a 32-bit size_t
        std::uint64_t total = 0;
        auto const place = [&total](std::uint64_t const align,
                               std::uint64_t const bytes) {
            total = (total + align - 1) / align * align;
            std::uint64_t const offset = total;
            total += bytes;
            return offset;
        };
        std::uint64_t const entries_at =
            place(line, std::uint64_t(sizeof(entry)) * entries);
        std::uint64_t const links_at = links == 0 ?
            0 :
            place(line,
                std::uint64_t(sizeof(std::atomic<std::uint32_t>)) * links);
        std::uint64_t const workers_at =
            place(line, std::uint64_t(sizeof(padded_worker_data)) * workers);
        std::uint64_t const counters_at = place(alignof(node_counters),
            std::uint64_t(sizeof(node_counters)) * nodes);
        std::uint64_t const owners_at = place(alignof(std::uint32_t),
            std::uint64_t(sizeof(std::uint32_t)) * nodes);
        std::uint64_t const starts_at = place(alignof(std::size_t),
            2 * std::uint64_t(sizeof(std::uint32_t)) * workers +
                (links == 0 ? 0 :
                              std::uint64_t(sizeof(std::size_t)) * workers));
        if (total > (std::numeric_limits<std::size_t>::max)() - (line - 1))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "dependent_jobs_layout::allocate",
                "the graph is too large for the layout");
        }
        std::size_t const size = static_cast<std::size_t>(total);

        buffer_.reset(new std::byte[size + line - 1]);
        void* base = buffer_.get();
        std::size_t space = size + line - 1;
        auto* const p =
            static_cast<std::byte*>(std::align(line, size, base, space));
        HPX_ASSERT(p != nullptr);

        entries_ =
            reinterpret_cast<entry*>(p + static_cast<std::size_t>(entries_at));
        for (std::size_t i = 0; i != entries; ++i)
        {
            ::new (static_cast<void*>(entries_ + i)) entry();
        }

        if (links != 0)
        {
            next_entry_ = reinterpret_cast<std::atomic<std::uint32_t>*>(
                p + static_cast<std::size_t>(links_at));
            HPX_ASSERT(
                reinterpret_cast<std::uintptr_t>(next_entry_) % line == 0);
        }

        workers_data_ = reinterpret_cast<padded_worker_data*>(
            p + static_cast<std::size_t>(workers_at));
        for (std::uint32_t w = 0; w != workers; ++w)
        {
            ::new (static_cast<void*>(workers_data_ + w)) padded_worker_data();
        }

        counters_ = reinterpret_cast<node_counters*>(
            p + static_cast<std::size_t>(counters_at));
        for (std::uint32_t node = 0; node != nodes; ++node)
        {
            ::new (static_cast<void*>(counters_ + node))
                node_counters{jobs_of(node),
                    static_cast<std::uint32_t>(
                        std::ranges::distance(graph_.predecessors(node)))};
        }

        // arrays of std::uint32_t need no construction
        owners_ = reinterpret_cast<std::uint32_t*>(
            p + static_cast<std::size_t>(owners_at));
        entry_start_ = reinterpret_cast<std::uint32_t*>(
            p + static_cast<std::size_t>(starts_at));
        entry_end_ = entry_start_ + workers;
        if (links != 0)
        {
            link_start_ = reinterpret_cast<std::size_t*>(entry_end_ + workers);
        }

        // Each worker's entry and link blocks start on cache lines of their
        // own. Entry and link padding differ because their element sizes do.
        std::uint32_t start = 0;
        std::size_t link_start = 0;
        for (std::uint32_t w = 0; w != workers; ++w)
        {
            entry_start_[w] = start;
            entry_end_[w] = start;
            std::uint64_t const entry_count =
                (std::uint64_t(counts[w]) + entries_per_line - 1) /
                entries_per_line * entries_per_line;
            start += static_cast<std::uint32_t>(entry_count);

            if (links != 0)
            {
                link_start_[w] = link_start;
                HPX_ASSERT(
                    reinterpret_cast<std::uintptr_t>(next_entry_ + link_start) %
                        line ==
                    0);
                std::uint64_t const link_count =
                    (std::uint64_t(counts[w]) + links_per_line - 1) /
                    links_per_line * links_per_line;
                for (std::uint64_t i = 0; i != link_count; ++i)
                {
                    std::uint32_t const target = i < entry_count ?
                        entry_start_[w] + static_cast<std::uint32_t>(i) + 1 :
                        no_entry;
                    ::new (static_cast<void*>(next_entry_ + link_start + i))
                        std::atomic<std::uint32_t>(target);
                }
                link_start += static_cast<std::size_t>(link_count);
            }
        }
    }

    template <typename Graph>
    void dependent_jobs_layout<Graph>::lay_out(std::uint32_t const workers)
    {
        HPX_ASSERT(workers != 0);
        workers_ = workers;

        std::uint32_t const nodes = graph_.nodes();
        std::uint32_t const levels = graph_.levels();
        single_level_ = levels == 1;

        // the nodes in level order, the start of each level among them (a
        // graph of one level needs no order), and the owners of the nodes,
        // which go to the buffer once it exists
        // (counted in std::uint64_t: the sum may not fit a 32-bit size_t)
        std::uint64_t const scratch_size = std::uint64_t(nodes) +
            (levels > 1 ? std::uint64_t(nodes) + 2 * std::uint64_t(levels) + 1 :
                          0);
        if (scratch_size >
            (std::numeric_limits<std::size_t>::max)() / sizeof(std::uint32_t))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "dependent_jobs_layout::lay_out",
                "the graph is too large for the layout");
        }
        std::vector<std::uint32_t> scratch(
            static_cast<std::size_t>(scratch_size), 0);
        std::uint32_t* const owners = scratch.data();
        std::uint32_t* order = nullptr;
        std::uint32_t* level_start = nullptr;
        if (levels > 1)
        {
            order = owners + nodes;
            level_start = order + nodes;
            std::uint32_t* const next = level_start + levels + 1;
            for (std::uint32_t node = 0; node != nodes; ++node)
            {
                ++level_start[graph_.level(node) + 1];
            }
            for (std::uint32_t level = 0; level != levels; ++level)
            {
                level_start[level + 1] += level_start[level];
                next[level] = level_start[level];
            }
            for (std::uint32_t node = 0; node != nodes; ++node)
            {
                order[next[graph_.level(node)]++] = node;
            }
        }

        owners_ = owners;
        find_owners(order, level_start);

        // the entries of each worker: one for a node it owns, one for each
        // wide node
        std::uint32_t wide_nodes = 0;
        std::vector<std::uint32_t> counts(workers, 0);
        for (std::uint32_t node = 0; node != nodes; ++node)
        {
            if (owners[node] == all_workers)
                ++wide_nodes;
            else
                ++counts[owners[node]];
        }
        for (std::uint32_t& count : counts)
        {
            count += wide_nodes;
        }

        allocate(counts.data());
        std::copy_n(owners, nodes, owners_);

        // the entries, in level order
        auto const add_entries = [&](std::uint32_t const node) {
            std::uint32_t const first = graph_.first_job(node);
            std::uint32_t const level = graph_.level(node);
            if (owners_[node] != all_workers)
            {
                entry& e = entries_[entry_end_[owners_[node]]++];
                e.range.reset(first, graph_.last_job(node));
                e.node = node;
                e.level = level;
                return;
            }

            std::uint64_t const size = jobs_of(node);
            for (std::uint32_t w = 0; w != workers; ++w)
            {
                entry& e = entries_[entry_end_[w]++];
                e.range.reset(
                    static_cast<std::uint32_t>(first + w * size / workers),
                    static_cast<std::uint32_t>(
                        first + (w + 1) * size / workers));
                e.node = node;
                e.level = level;
            }
        };
        for (std::uint32_t i = 0; i != nodes; ++i)
        {
            add_entries(order ? order[i] : i);
        }

        for (std::uint32_t w = 0; w != workers; ++w)
        {
            workers_data_[w].data_.cursor.store(
                entry_start_[w], std::memory_order_relaxed);
        }
    }
}    // namespace hpx::parallel::execution::detail
