//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file suspending_fork_join_executor.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/executors/detail/dependent_jobs_layout.hpp>
#include <hpx/executors/detail/index_queue_dependent_state.hpp>
#include <hpx/executors/executor_scheduler.hpp>
#include <hpx/executors/fork_join_executor.hpp>
#include <hpx/executors/parallel_executor.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <concepts>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::execution::experimental {

    namespace detail {

        // The first index of the given share of size indices split into n
        // shares: (share * size) / n, without overflowing size_t.
        HPX_CXX_CORE_EXPORT constexpr std::size_t share_begin(
            std::size_t const share, std::size_t const size,
            std::size_t const n) noexcept
        {
            return share * (size / n) + (share * (size % n)) / n;
        }

        // The domains of the slots of an executor, for the slots of a
        // region that holds the calling thread's slot (see region_start).
        // A level is the domain of each slot at one level of the topology
        // (sockets, NUMA nodes, caches shared by cores); a level whose
        // domains hold more than one slot but not all of them is kept,
        // coarsest first. Where the slots of each domain of a level are
        // next to each other in slot order, the domains a region spans are
        // counted by the changes of domain between neighbouring slots;
        // where the slot order comes back to a domain, by the slots whose
        // domain doesn't occur earlier in the region. At most max_levels
        // levels are kept, the coarsest.
        HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT slot_domains
        {
        public:
            slot_domains() = default;

            // levels: per level, the domain of each of the n slots
            void init(
                std::vector<std::vector<std::size_t>> levels, std::size_t n);

            // The first of the count slots of a region that holds the slot
            // caller: of the starts whose regions hold it and don't wrap
            // around, one whose region spans the fewest domains, level by
            // level from the coarsest. Without levels, the block of
            // bit_ceil(count) slots that holds the caller's slot.
            std::size_t region_start(
                std::size_t caller, std::size_t count) const noexcept;

            // the domains the count slots from start span at the given
            // level (as kept by init, coarsest first)
            std::size_t domains(std::size_t level, std::size_t start,
                std::size_t count) const noexcept;

            std::size_t num_levels() const noexcept
            {
                return num_levels_;
            }

            // The domain of the given slot at the coarsest level kept, 0
            // without levels.
            std::size_t coarsest_domain(std::size_t const slot) const noexcept
            {
                return coarsest_.empty() ? 0 : coarsest_[slot];
            }

            // sockets, NUMA nodes and the levels of shared caches
            static constexpr std::size_t max_levels = 8;

        private:
            std::size_t n_ = 0;
            std::size_t num_levels_ = 0;
            // per slot: its domain at the coarsest level kept
            std::vector<std::size_t> coarsest_;
            // per level: whether its domains are next to each other in slot
            // order; and whether all are
            std::vector<char> contiguous_;
            bool all_contiguous_ = true;
            // per level and slot: for a contiguous level, the changes of
            // domain from slot 0 up to the slot; else the last slot before
            // it of the same domain, no_previous if none
            std::vector<std::uint32_t> per_slot_;
            // per level and slot, for a level that isn't contiguous: the
            // next slot after it of the same domain, no_next if none
            std::vector<std::uint32_t> next_slot_;
            // for each slot, the first slot at or after it where the domain
            // of any level changes (n + 2 entries, n for none, the last one
            // past all slots)
            std::vector<std::uint32_t> next_boundary_;

            static constexpr std::uint32_t no_previous =
                static_cast<std::uint32_t>(-1);
            static constexpr std::uint32_t no_next =
                static_cast<std::uint32_t>(-1);
        };

        struct region_ranges;

        // How the indices of a region are split into shares, and the order in
        // which the shares run them, for the placement modes other than the
        // default. Each share has a range of positions, share_begin(share) to
        // share_begin(share + 1); for_each_index gives the indices they stand
        // for.
        //
        // Depth-first, a position is its index: each share has neighboring
        // indices. Breadth-first, the indices are dealt out to the n shares in
        // turn: share, share + n, share + 2 * n, .... A region whose shares
        // run on several NUMA nodes is always split depth-first: each share
        // stays with the memory that a region without a placement mode
        // touches there. Breadth-first over two sockets, searches of large
        // arrays without a match took about twice as long.
        //
        // The reverse modes mirror the positions of each share: its first
        // position stands for its last index. So a thread always runs its
        // positions from the first one on, and others steal them from the
        // last one on, whatever the mode is.
        //
        // It is read by all threads of a region: it has its own cache lines.
        HPX_CXX_CORE_EXPORT class alignas(threads::get_cache_line_size())
            region_placement
        {
        public:
            // One share of all size indices: regions that run on the calling
            // thread, or as independent tasks, are not split any further (see
            // lay_out).
            region_placement(hpx::threads::thread_placement_hint const mode,
                std::size_t const size) noexcept
              : size_(size)
              , reverse_(mode ==
                        hpx::threads::thread_placement_hint::
                            depth_first_reverse ||
                    mode ==
                        hpx::threads::thread_placement_hint::
                            breadth_first_reverse)
              , breadth_first_(mode ==
                        hpx::threads::thread_placement_hint::breadth_first ||
                    mode ==
                        hpx::threads::thread_placement_hint::
                            breadth_first_reverse)
            {
            }

            bool breadth_first() const noexcept
            {
                return breadth_first_;
            }

            // Split size indices into shares, which run on one NUMA node or
            // on several. (Regions too large for 32 bit indices are split
            // depth-first.)
            void lay_out(std::size_t const size, std::size_t const shares,
                bool const one_numa_node) noexcept
            {
                HPX_ASSERT(shares != 0 && shares <= size);
                size_ = size;
                shares_ = shares;
                spread_ = breadth_first_ && one_numa_node &&
                    size <= (std::numeric_limits<std::uint32_t>::max)();
                if (spread_)
                {
                    indices_ =
                        hpx::parallel::execution::detail::per_worker_graph(
                            static_cast<std::uint32_t>(size),
                            static_cast<std::uint32_t>(shares), true);
                }
            }

            std::size_t share_begin(std::size_t const share) const noexcept
            {
                return spread_ ?
                    indices_.first_job(static_cast<std::uint32_t>(share)) :
                    detail::share_begin(share, size_, shares_);
            }

            // Call f with the index of each of the positions first to last,
            // which belong to one share.
            template <typename F>
            void for_each_index(
                std::size_t const first, std::size_t const last, F&& f) const
            {
                if (first == last)
                {
                    return;
                }

                // mirrored, a position is as far from the end of the share as
                // it is from its begin otherwise
                std::size_t position = first;
                if (reverse_)
                {
                    std::size_t const share = share_of(first);
                    position = share_begin(share) +
                        (share_begin(share + 1) - 1 - first);
                }

                std::size_t const index = index_of(position);
                std::size_t const step = spread_ ? shares_ : 1;
                std::ranges::for_each(
                    std::views::iota(std::size_t(0), last - first),
                    [&](std::size_t const i) {
                        f(reverse_ ? index - i * step : index + i * step);
                    });
            }

        private:
            // the index of a position if it isn't mirrored
            std::size_t index_of(std::size_t const position) const noexcept
            {
                return spread_ ?
                    indices_.chunk_of(static_cast<std::uint32_t>(position)) :
                    position;
            }

            // The share a position belongs to: the last one that starts at or
            // before it. (With 64 bits the product overflows only for regions
            // that are too large to ever finish.)
            std::size_t share_of(std::size_t const position) const noexcept
            {
                return spread_ ?
                    index_of(position) % shares_ :
                    static_cast<std::size_t>(
                        ((std::uint64_t(position) + 1) * shares_ - 1) / size_);
            }

            std::size_t size_;
            std::size_t shares_ = 1;
            hpx::parallel::execution::detail::per_worker_graph indices_;
            bool reverse_;
            bool breadth_first_;
            bool spread_ = false;
        };

        // The body of a region with a placement: maps the positions it is
        // called for to their indices. Each share works on its own copy of
        // it, and so of the body (see region_body).
        HPX_CXX_CORE_EXPORT template <typename Body>
        struct placed_body
        {
            region_placement const* placement;
            Body body;

            void operator()(std::size_t const first, std::size_t const last)
            {
                placement->for_each_index(
                    first, last, [this](std::size_t const index) {
                        body(index, index + 1);
                    });
            }
        };

        // Gives the iterator to the i-th element of a shape. Regions run most
        // indices one by one. If the iterators of the shape have no random
        // access, walking to each index anew takes quadratic time: this keeps
        // the iterators to all elements then, unless the shape can be read only
        // once.
        HPX_CXX_CORE_EXPORT template <typename Iter>
        class shape_iterators
        {
            using traits = std::iterator_traits<Iter>;

            template <typename Tag>
            static constexpr bool has_category =
                std::is_base_of_v<Tag, typename traits::iterator_category>;

            // (the iterators of std::views::iota have random access, their
            // iterator_category doesn't say so)
            static constexpr bool random_access =
                std::random_access_iterator<Iter> ||
                has_category<std::random_access_iterator_tag>;

        public:
            // Whether the elements can be read more than once, and so in any
            // order.
            static constexpr bool multi_pass = random_access ||
                std::forward_iterator<Iter> ||
                has_category<std::forward_iterator_tag>;

            shape_iterators(Iter const& first, std::size_t const size)
              : first_(first)
            {
                if constexpr (multi_pass && !random_access)
                {
                    // (it++ gives a proxy for some iterators)
                    iterators_.reserve(size);
                    std::generate_n(std::back_inserter(iterators_), size,
                        [it = first]() mutable {
                            Iter const current = it;
                            ++it;
                            return current;
                        });
                }
            }

            // i is less than the size of the shape
            Iter operator[](std::size_t const i) const
            {
                auto const n = static_cast<typename traits::difference_type>(i);
                if constexpr (random_access)
                {
                    Iter it = first_;
                    it += n;
                    return it;
                }
                else if constexpr (multi_pass)
                {
                    return iterators_[i];
                }
                else
                {
                    return std::next(first_, n);
                }
            }

        private:
            Iter first_;
            std::vector<Iter> iterators_;
        };

        // Refers to the body of a parallel region, body(first, last) for
        // ranges of its indices, without depending on its type: what runs
        // the region is compiled once, not for each call of an algorithm.
        // The body has to outlive the region.
        //
        // Each call works on its own copy of the body (and of the function
        // it calls), as each task of a parallel_executor does: functions
        // with state, such as the ones of a for_loop with inductions, can't
        // be called by several threads at the same time. So a share calls
        // this once and gets its further ranges from within the call.
        HPX_CXX_CORE_EXPORT class region_body
        {
        public:
            template <typename Body>
                requires(!std::is_same_v<Body, region_body>)
            explicit region_body(Body const& body,
                std::atomic<bool> const* work_done = nullptr) noexcept
              : body_(std::addressof(body))
              , run_(&run<Body>)
              , work_done_(work_done)
            {
            }

            // A flag that the body sets once its work is done, if that can
            // happen before all indices have run (nullptr: the work is done
            // once they have): the indices left have nothing to do then.
            std::atomic<bool> const* work_done() const noexcept
            {
                return work_done_;
            }

            // Run one range of indices (of positions with a placement).
            void operator()(
                std::size_t const first, std::size_t const last) const
            {
                run_(body_, first, last, nullptr);
            }

            // Run all ranges that ranges gives.
            void operator()(region_ranges& ranges) const
            {
                run_(body_, 0, 0, &ranges);
            }

        private:
            template <typename Body>
            static void run(void const* body, std::size_t first,
                std::size_t last, region_ranges* ranges);

            void const* body_;
            void (*run_)(void const*, std::size_t, std::size_t, region_ranges*);
            std::atomic<bool> const* work_done_ = nullptr;
        };

        // Run a region of a suspending_fork_join_executor through its
        // parallel_executor: one task for each index, or one task for each
        // of the executor's cores, each with a contiguous range of indices.
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void run_region_independent(
            parallel_executor const& exec, region_body body, std::size_t size);
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void run_region_on_cores(
            parallel_executor const& exec, region_body body, std::size_t size,
            region_placement* placement = nullptr);

        // The state shared by all copies of an executor and by its worker
        // threads: the PU mask, if one was given, and the worker threads. It
        // is created by the constructor that takes a PU mask, or on first
        // use. The worker threads are created on first use (see start).
        HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT
            suspending_fork_join_shared_data
        {
            using loop_schedule = fork_join_executor::loop_schedule;
            using queue_type =
                hpx::concurrency::detail::contiguous_index_queue<std::uint32_t>;

            // One parallel region. It lives on the stack of the thread that
            // runs it, and its slots refer to it while it runs (see
            // slot_state). Its address is a slot word: the low four bits are
            // free for the other words. It is aligned to cache lines and
            // padded on both sides: on the stack it would otherwise share
            // lines with the frames of the calling thread, which keeps
            // writing them while the worker threads read the region.
            struct alignas(threads::get_cache_line_size()) region
            {
                region(region_body const body,
                    region_placement* const placement) noexcept
                  : placement(placement)
                  , body(body)
                  , placed(placement != nullptr)
                {
                }

                // How the indices are split into shares, if not in the default
                // way. Threads look at it only if placed is set, which is next
                // to what they read anyway.
                region_placement* const placement;

                char head_padding[threads::get_cache_line_size() -
                    sizeof(region_placement*)];

                region_body body;
                std::size_t size = 0;

                // The annotation of the executor that runs the region, if it
                // has one: the worker threads take it as their description
                // while they run their shares (see worker_main), as the
                // calling thread does, for debugging and tracing.
                char const* annotation = nullptr;

                // The slots of the shares (see slot): num_shares of them
                // from first_slot on, wrapping around at num_slots (a region
                // claimed by claim_range, or by claim_any if its slots are
                // consecutive), or those in slots (claim_any otherwise).
                // The share of the calling thread (or none), and whether the
                // indices are taken from queues.
                std::size_t num_shares = 0;
                std::uint32_t first_slot = 0;
                std::uint32_t num_slots = 0;
                hpx::detail::small_vector<std::uint32_t, 64> slots;
                std::size_t caller_share = static_cast<std::size_t>(-1);
                bool dynamic = false;
                // with dynamic scheduling: whether the queues whose last
                // items were taken are counted (see queues_emptied)
                bool count_emptied = false;
                // whether the region has a placement
                bool const placed;

                // The fields above are only read while the region runs, by
                // all of its threads, and the two below are changed by all of
                // them: they get a cache line of their own, so that the reads
                // don't wait for the changes.
                char remaining_padding[threads::get_cache_line_size()];

                // What is left of a region. Its count (count_mask): the
                // child subtrees of the calling thread in the offer tree that
                // have not finished yet (see finish_subtree); the region is
                // done once it is 0. Its caller_parked_bit: set by the
                // calling thread before it suspends on caller_cv. The thread
                // that brings the count to 0 sees in the same atomic change
                // whether it has to wake the calling thread, and doesn't
                // touch the region otherwise.
                std::atomic<std::uint64_t> remaining = 0;

                static constexpr std::uint64_t count_mask =
                    (std::uint64_t(1) << 34) - 1;
                static constexpr std::uint64_t caller_parked_bit =
                    std::uint64_t(1) << 63;

                // With dynamic scheduling, for a region whose slots span more
                // than one domain at the coarsest level (sockets, say) and
                // that has more items than shares (see run_claimed_region): the
                // queues whose last items were taken, counted by the share
                // that took them (see region_ranges). The share that counts
                // the last queue marks the region drained, so that the others
                // don't look at all queues, most of them remote, before they
                // stop. Within one domain that costs less than the counter.
                // On the cache line of remaining, which is also changed as
                // the region ends; the shares read the fields below whenever
                // they go on to the next queue.
                std::atomic<std::size_t> queues_emptied = 0;

                char remaining_end_padding[threads::get_cache_line_size() -
                    sizeof(std::atomic<std::size_t>)];

                // With dynamic scheduling: filled once the calling thread
                // filled all queues of the region, drained once a share
                // found all queues empty after that, or took the last items
                // of the last queue if they are counted (see queues_emptied),
                // or once the work is done (see region_ranges), so that no
                // items are left to run. Then the worker threads that have
                // not taken their offer yet are left out (see
                // revoke_children).
                std::atomic<bool> filled = false;
                std::atomic<bool> drained = false;

                hpx::spinlock exception_mtx;
                std::exception_ptr exception;

                // The calling thread suspends on this condition variable
                // when it waits for the worker threads to finish the region,
                // until caller_notified is set (with caller_mtx held). The
                // thread that woke it sets caller_released once it doesn't
                // use the region anymore.
                hpx::spinlock caller_mtx;
                hpx::lcos::local::detail::condition_variable caller_cv;
                bool caller_notified = false;
                std::atomic<bool> caller_released = false;

                char tail_padding[threads::get_cache_line_size()];

                std::size_t shares() const noexcept
                {
                    return num_shares;
                }

                // the slot of the given share
                std::uint32_t slot(std::size_t const share) const noexcept
                {
                    if (slots.empty())
                    {
                        std::size_t const s = first_slot + share;
                        return static_cast<std::uint32_t>(
                            s >= num_slots ? s - num_slots : s);
                    }
                    return slots[share];
                }

                // The indices (positions with a placement) of a share start
                // here, and end where those of the next one start.
                std::size_t share_begin(std::size_t const share) const noexcept
                {
                    return placed ?
                        placement->share_begin(share) :
                        detail::share_begin(share, size, num_shares);
                }

                // the number of shares that run on worker threads
                std::size_t workers() const noexcept
                {
                    return caller_share == static_cast<std::size_t>(-1) ?
                        num_shares :
                        num_shares - 1;
                }

                void store_exception(std::exception_ptr&& ep) noexcept
                {
                    std::lock_guard<hpx::spinlock> l(exception_mtx);
                    if (!exception)
                    {
                        exception = HPX_MOVE(ep);
                    }
                }
            };

            // pu_mask: the PUs to use, all PUs of the pool if nullptr
            suspending_fork_join_shared_data(threads::thread_priority priority,
                threads::thread_stacksize stacksize, loop_schedule sched,
                std::chrono::nanoseconds spin_duration,
                hpx::threads::mask_type const* pu_mask);

            suspending_fork_join_shared_data(
                suspending_fork_join_shared_data const&) = delete;
            suspending_fork_join_shared_data(
                suspending_fork_join_shared_data&&) = delete;
            suspending_fork_join_shared_data& operator=(
                suspending_fork_join_shared_data const&) = delete;
            suspending_fork_join_shared_data& operator=(
                suspending_fork_join_shared_data&&) = delete;

            ~suspending_fork_join_shared_data();

            // Create the worker threads, on the pool of the calling thread
            // (or the default pool), if that wasn't done yet. Returns true if
            // this call created them.
            bool start(char const* annotation);

            bool started() const noexcept
            {
                return started_.load(std::memory_order_acquire);
            }

            // Whether a region of the given number of slots (all of them if
            // count is 0) can run now: enough slots are free, i.e. not taken
            // by other regions, and the worker threads were not stopped.
            bool has_free_slots(std::size_t const count) const noexcept
            {
                std::size_t const needed =
                    count == 0 || count > num_threads_ ? num_threads_ : count;
                return !stopped_.load(std::memory_order_relaxed) &&
                    free_slot_count() >= needed;
            }

            // the number of free slots, a snapshot (see free_masks_)
            std::size_t free_slot_count() const noexcept
            {
                std::size_t count = 0;
                for (std::size_t w = 0; w != num_masks_; ++w)
                {
                    count += static_cast<std::size_t>(std::popcount(
                        free_masks_[w].data_.load(std::memory_order_relaxed)));
                }
                return count;
            }

            // Run one parallel region of size indices on count slots,
            // starting at slot first (wrapping around, count == 0 means all
            // slots), or, if first is caller_first, on the count slots that
            // hold the slot of the calling thread and span the fewest
            // sockets, NUMA nodes and shared caches (see region_start; from
            // slot 0 if it has none), so that it takes part in the region
            // wherever it runs and the region stays within as few caches as
            // it can. The worker threads of the other slots are not
            // woken, and other regions may run on them meanwhile. Throws if
            // one of these slots runs another region (or the one this is
            // called from).
            void execute_region(region_body body, std::size_t size,
                std::size_t first, std::size_t count,
                char const* annotation = nullptr,
                region_placement* placement = nullptr);
            static constexpr std::size_t caller_first =
                static_cast<std::size_t>(-1);

            // Run one parallel region as execute_region does, but on any
            // count free slots: the slot of the calling thread first, then
            // from the start region_start gives for it on (from slot first
            // on if the calling thread has no slot), the shares in the order
            // of their slots from there (the calling thread's share in its
            // place). Returns false, and does nothing, if fewer slots are
            // free, or if the worker threads have exited.
            bool try_execute_region(region_body body, std::size_t size,
                std::size_t first, std::size_t count,
                char const* annotation = nullptr,
                region_placement* placement = nullptr);

            // Run the share with the given index of a region, calling its
            // body for ranges of its indices.
            void run_share(region& r, std::size_t index) noexcept;

            // All items of a region were taken: its worker threads that have
            // not taken their offer yet are left out.
            void mark_drained(region& r) noexcept;

            // the main loop of the worker thread of the given slot
            void worker_main(std::size_t slot) noexcept;

            // Wake the worker threads and wait until they have exited. The
            // executor can't be used afterwards. This is done by the
            // destructor, and when the runtime starts to shut down: it can't
            // stop while the worker threads are suspended. Running regions
            // finish first.
            void stop_workers() noexcept;
            void drain_workers() noexcept;

            // Stop the worker threads of the given shared data when the
            // runtime starts to shut down, if it still exists then.
            static void stop_on_shutdown(
                std::weak_ptr<suspending_fork_join_shared_data> data);

            // the shared data registered with stop_on_shutdown, and the
            // shared instances (see suspending_fork_join_shared_instance)
            struct shutdown_registry;

            // Members that are fixed once the worker threads were created
            // (see start).
            threads::thread_pool_base* pool_ = nullptr;

            // the priority of the worker threads, from their creation on,
            // and of the calling thread while it takes part in a region
            threads::thread_priority priority_;
            threads::thread_stacksize stacksize_;
            loop_schedule schedule_;
            std::chrono::nanoseconds spin_duration_;
            std::uint64_t spin_rounds_ = 0;
            std::size_t num_threads_ = 0;

            // the slot of each worker thread of the pool (by its number in
            // the pool), or no_slot if its PU is not in the PU mask
            std::vector<std::uint32_t> worker_slots_;

            // The domains of the slots (sockets, NUMA nodes, caches shared
            // by cores), for the slots of a region that holds the calling
            // thread's slot (see slot_domains::region_start).
            slot_domains domains_;

            // whether all shares of a region run on one NUMA node
            bool on_one_numa_node(region const& r) const noexcept;

            // whether the slots of a region span more than one domain at
            // the coarsest level
            bool spans_domains(region const& r) const noexcept;

            // fills domains_ and numa_nodes_ from the PUs of the slots
            void init_domains(std::vector<std::size_t> const& slot_pus);

            std::size_t region_start(std::size_t const caller,
                std::size_t const count) const noexcept
            {
                return domains_.region_start(caller, count);
            }

            // the given PU mask, or all PUs of the pool once the worker
            // threads were created
            hpx::threads::mask_type pu_mask_;
            bool has_pu_mask_ = false;

            // the costs of the executor once its PU mask is fixed (see
            // query(get_chunking_costs_t))
            experimental::detail::chunking_costs_cache costs_cache_;

            // set once the worker threads were created
            std::mutex start_mtx_;
            std::atomic<bool> started_ = false;

            // the queues for dynamic scheduling, one per slot
            std::vector<hpx::util::cache_aligned_data<queue_type>> queues_;

            // The word offering a region to a slot: the address of the
            // region or one of the words below.
            using offer_word = std::uintptr_t;

            // The state of a slot (one per PU) and where its worker thread
            // suspends while it waits for a region. A region owns the slots
            // it claimed in free_masks_. The word of a slot is free_word
            // before its first region and stop_word once the worker thread
            // is asked to exit. It is the address of the region once that is
            // offered to the worker thread, and reserved_word once the worker
            // thread is done with it. Each slot
            // has its own place to suspend, so that the suspended worker
            // threads are woken in a tree (see offer_workers) instead of all
            // by the calling thread.
            struct slot_state
            {
                std::atomic<offer_word> word = 0;

                // The index of the share of the slot in its region, written
                // before the region is offered.
                std::atomic<std::uint32_t> share = 0;

                hpx::spinlock mtx;
                hpx::lcos::local::detail::condition_variable cv;
                std::atomic<bool> parked = false;

                // The shares of the subtree of the slot in the offer tree
                // (see offer_workers) that have not finished yet: its own and
                // one for each child subtree. Written before the region is
                // offered. It has a cache line of its own: the worker threads
                // of the child slots change it while the worker thread of the
                // slot may spin on word.
                char pending_padding[threads::get_cache_line_size()];
                std::atomic<std::uint32_t> pending = 0;
            };
            std::unique_ptr<hpx::util::cache_aligned_data<slot_state>[]> slots_;

            // The free slots, one bit per slot, 64 slots per word: a region
            // claims its slots here with one atomic change per word, not
            // one per slot. A slot without a worker thread is never free.
            static constexpr std::size_t slots_per_mask = 64;
            std::unique_ptr<
                hpx::util::cache_aligned_data<std::atomic<std::uint64_t>>[]>
                free_masks_;
            std::size_t num_masks_ = 0;
            hpx::util::spinlock slot_claim_mtx_;

            // set once the worker threads were asked to stop
            std::atomic<bool> stopped_ = false;

            // the number of worker threads that have not exited yet
            std::atomic<std::size_t> alive_ = 0;

        private:
            static constexpr offer_word free_word = 0;
            static constexpr offer_word reserved_word = 2;
            static constexpr offer_word stop_word = 4;

            // The offer of a region with dynamic scheduling has dynamic_tag
            // set: the worker thread takes it by setting taken_bit, and the
            // thread that offered it can revoke it before that (see
            // revoke_children). (A region's address has these bits clear.)
            static constexpr offer_word taken_bit = 1;
            static constexpr offer_word dynamic_tag = 8;

            // Marks of the dynamic regions whose items were all taken (see
            // take_chunks), by the address of the region: a worker thread
            // that suspended declines the offer of such a region without
            // touching it (see worker_main). A mark is written once per
            // region, and read by the worker threads woken late for it,
            // unlike the queues, which the threads that take the items
            // write. Regions whose addresses share a mark only lose the
            // hint. The calling thread clears the mark of a region before it
            // offers it, so that a mark left by an earlier region at the
            // same address is not taken for its own.
            static constexpr std::size_t drained_marks = 8;
            std::array<hpx::util::cache_aligned_data<std::atomic<offer_word>>,
                drained_marks>
                drained_marks_ = {};

            std::atomic<offer_word>& drained_mark(
                offer_word const word) noexcept
            {
                return drained_marks_[((word >> 4) ^ (word >> 13)) %
                    drained_marks]
                    .data_;
            }

            static constexpr std::uint32_t no_slot =
                static_cast<std::uint32_t>(-1);

            // The width of the tree in which the worker threads are woken
            // (see offer_workers). Waking k suspended worker threads takes
            // about L + k n, with L the time until a woken thread runs and n
            // the cost of one more notification for the waking thread, so
            // waking N of them in a tree of width k takes about
            // (L + k n) ln N / ln k, which is smallest where
            // k (ln k - 1) = L / n. Measured, L / n is between about 0.3 and
            // 6, and a width of 4 is the fastest one, or within a few percent
            // of it, for 8 to 128 worker threads on x86 and ARM machines. A
            // binary tree takes up to 45 percent longer (most often 5 to 15
            // percent), and waking all of them from the calling thread up to
            // several times as long. The exception is 8 worker threads whose
            // cores share an L3 cache in groups of 4, where a binary tree is
            // about 15 percent faster.
            static constexpr std::size_t wake_tree_width = 4;

            // the NUMA node of each slot (see region_placement)
            std::vector<std::size_t> numa_nodes_;

            // the slot of the calling thread, or no_slot if it doesn't run
            // on one of the PUs of this executor
            std::uint32_t caller_slot() const noexcept;

            // Claim the slots of a region in free_masks_ and fill in its slots
            // and caller_share: claim_range the count slots from slot start on
            // (wrapping around), all of them or none; claim_any the slot of the
            // calling thread first, if it is free, and then any free slots from
            // slot start on, and lists them in the order from slot start on
            // (the calling thread's in its place). Both return false, and claim
            // nothing, if they can't claim count slots; claim_any may throw
            // (bad_alloc) before it claims anything. release frees the slots of
            // a region again. range_bits gives the bits in word w of the count
            // slots from slot start on (wrapping around).
            bool claim_range(region& r, std::size_t start, std::size_t count,
                std::uint32_t caller) noexcept;
            bool claim_any(region& r, std::size_t start, std::size_t count,
                std::uint32_t caller);
            void release(region const& r) noexcept;

            std::uint64_t range_bits(std::size_t w, std::size_t start,
                std::size_t count) const noexcept;

            // the slot of the worker thread at the given place among the
            // worker threads of a region, in the order of their shares
            static std::uint32_t worker_slot(
                region const& r, std::size_t place) noexcept;

            // the place of the share with the given index among the shares
            // that run on worker threads
            static std::size_t worker_place(
                region const& r, std::size_t share) noexcept;

            void wake(std::uint32_t slot) noexcept;
            void offer_workers(region const& r, std::size_t first) noexcept;
            bool wait_for_word(std::uint32_t slot, offer_word& seen,
                bool declined, bool& suspended) noexcept;
            void finish_share(region& r) noexcept;
            void finish_subtree(region& r, std::size_t place) noexcept;
            bool items_left(region const& r, std::size_t share) const noexcept;
            void fill_queue(region const& r, std::size_t share) noexcept;
            std::size_t revoke_children(
                region const& r, std::size_t first) noexcept;
            void wait_for_workers(region& r) noexcept;

            void init_threads(char const* annotation);

            // run a share of a region on a worker thread (see worker_main)
            void run_annotated(region& r, std::size_t share) noexcept;
            void run_claimed_region(region& r);
        };

        // The chunks of a share of a region with dynamic scheduling: the own
        // items of the share first, then those of the other shares.
        //
        // next is inlined into region_body::run and touches only this object
        // and the current queue: many chunks may be small. The region, which
        // all threads share, is only looked at to go on to another queue.
        HPX_CXX_CORE_EXPORT struct region_ranges
        {
            region_ranges(suspending_fork_join_shared_data& data,
                suspending_fork_join_shared_data::region& r,
                std::size_t index) noexcept;

            // Take the next chunk. Returns false if no items are left.
            bool next(std::size_t& first, std::size_t& last) noexcept;

        private:
            // Go on to the next queue, once the current one is empty.
            // Returns false if no items are left, or if the work is done.
            HPX_CORE_EXPORT bool next_queue() noexcept;

            suspending_fork_join_shared_data& data;
            suspending_fork_join_shared_data::region& r;
            std::size_t const index;
            std::size_t const shares;

            // the share whose items are taken, counted from index, and its
            // queue
            std::size_t offset = 0;
            suspending_fork_join_shared_data::queue_type* queue;
            bool const all_filled;
        };

        HPX_FORCEINLINE bool region_ranges::next(
            std::size_t& first, std::size_t& last) noexcept
        {
            auto const divisor = static_cast<std::uint32_t>(shares);
            do
            {
                // Process the own items first, then steal from the other
                // shares. The share that takes the last items of the last
                // queue marks the region drained (see queues_emptied): the
                // other shares stop at their next queue instead of looking at
                // all of them, which takes long over several sockets as they
                // all do it at the end.
                bool emptied = false;
                if (auto const chunk = offset == 0 ?
                        queue->pop_left_chunk(divisor, emptied) :
                        queue->pop_right_chunk(divisor, emptied))
                {
                    if (emptied && r.count_emptied &&
                        r.queues_emptied.fetch_add(
                            1, std::memory_order_acq_rel) +
                                1 ==
                            shares)
                    {
                        data.mark_drained(r);
                    }
                    first = chunk->first;
                    last = chunk->second;
                    return true;
                }
            } while (next_queue());
            return false;
        }

        template <typename Body>
        void region_body::run(void const* body, std::size_t first,
            std::size_t last, region_ranges* ranges)
        {
            Body share_body(*static_cast<Body const*>(body));
            if (ranges == nullptr)
            {
                share_body(first, last);
                return;
            }

            while (ranges->next(first, last))
            {
                share_body(first, last);
            }
        }

        // Where the shares of a dependent_region wait for jobs. A share spins
        // for a while, then it parks (suspends) until another share wakes it.
        //
        // Nothing is lost between the two: a share marks itself as parked
        // before it looks for jobs a last time, and a share that made jobs
        // available looks for parked shares after that. All of these
        // operations are sequentially consistent (the release of a node as
        // well, see dependent_jobs_layout::ready), so either the first one
        // sees the jobs or the second one sees it parked.
        //
        // Only shares that are running wake others, and the region waits for
        // them: the state is alive while they use it.
        //
        // The places are set up when the first share of a region parks, and
        // kept for other regions after that: most regions end before a share
        // parks, and an allocation for each region would show in the short
        // ones.
        HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT dependent_shares_parking
        {
        public:
            dependent_shares_parking(std::uint32_t const shares,
                std::chrono::nanoseconds const spin_duration) noexcept
              : shares_(shares)
              , spin_duration_(spin_duration)
            {
            }

            dependent_shares_parking(dependent_shares_parking const&) = delete;
            dependent_shares_parking(dependent_shares_parking&&) = delete;
            dependent_shares_parking& operator=(
                dependent_shares_parking const&) = delete;
            dependent_shares_parking& operator=(
                dependent_shares_parking&&) = delete;

            ~dependent_shares_parking();

            // Wait until done returns true. Throws if the calling thread was
            // interrupted or aborted while it was suspended.
            void wait(std::uint32_t self, hpx::function_ref<bool()> done);

            // Wake the given share, or another one if it isn't parked: it
            // may be busy for a long time.
            void wake(std::uint32_t const share) noexcept
            {
                if (num_parked_.load(std::memory_order_seq_cst) != 0)
                {
                    wake_parked(share);
                }
            }

            // Wake all parked shares, in a tree: a woken share wakes the ones
            // of its part before it goes on (see wake_range).
            void wake_all() noexcept
            {
                if (num_parked_.load(std::memory_order_seq_cst) != 0)
                {
                    wake_range(0, shares_);
                }
            }

        private:
            // As for the start of a region (see
            // suspending_fork_join_shared_data::wake_tree_width).
            static constexpr std::uint32_t wake_tree_width = 4;

            struct parking_place;
            struct parking_places;
            struct kept_places;

            static parking_places* take_places(std::uint32_t shares);
            static void keep_places(parking_places* places) noexcept;

            parking_place& place(std::uint32_t share) const noexcept;

            bool park(parking_place& place, hpx::function_ref<bool()> done);
            void wake_parked(std::uint32_t share) noexcept;
            void wake_range(std::uint32_t first, std::uint32_t last) noexcept;
            bool try_wake(parking_place& place, std::uint32_t wake_first = 0,
                std::uint32_t wake_last = 0) noexcept;

            // set before the first share counts as parked
            std::atomic<parking_places*> places_{nullptr};
            std::uint32_t shares_;
            std::chrono::nanoseconds spin_duration_;

            [[maybe_unused]] char padding_[threads::get_cache_line_size()];

            // The number of parked shares, read by every release: it changes
            // only when a share parks or is woken.
            std::atomic<std::uint32_t> num_parked_{0};

            [[maybe_unused]] char end_padding_[threads::get_cache_line_size()];
        };

        // The state of suspending_fork_join_executor's
        // bulk_sync_execute_dependent: the jobs of the graph laid out over
        // the shares of one region (see dependent_jobs_layout). Each share is
        // a worker of the layout: it takes jobs from its own entries and
        // steals from the others, and waits for more (see
        // dependent_shares_parking) until all jobs have run. A job that throws
        // doesn't end the region: the jobs that haven't started are counted as
        // done without running, and the first exception is rethrown on the
        // calling thread.
        //
        // It doesn't depend on the type of the function that runs the jobs,
        // which only the body knows (see graph_body).
        HPX_CXX_CORE_EXPORT template <typename Graph>
        struct dependent_region
        {
            using job_ranges = hpx::parallel::execution::detail::job_ranges;
            using layout_type =
                hpx::parallel::execution::detail::dependent_jobs_layout<Graph>;

            template <typename Body>
            dependent_region(Graph const& graph, Body& body_,
                std::uint32_t const shares,
                std::chrono::nanoseconds const spin_duration)
              : layout(graph)
              , finish(graph.jobs())
              , parking(shares, spin_duration)
            {
                body.set_body(body_);

                // A search looks at the first entry of a worker that may have
                // jobs before it looks at the ready mask. With at most two
                // entries per worker the mask could save it a look at one
                // entry only, which doesn't pay for setting up the mask.
                constexpr std::uint32_t min_mask_entries = 3;
                layout.lay_out(shares, min_mask_entries);
            }

            void run_share(std::uint32_t const self) noexcept
            {
                typename layout_type::position p;
                auto next_entry = [&](job_ranges& ranges, std::uint32_t& first,
                                      std::uint32_t& last) {
                    if (auto const job = next_job(p, self))
                    {
                        ranges.enter(layout, p);
                        ranges.get_elements(*job, first, last);
                        return true;
                    }
                    return false;
                };
                job_ranges ranges(next_entry, skip_jobs);

                // The body copies the function (object), as the tasks of
                // other executors do. After an exception the share goes on,
                // without running any jobs, until the region is done.
                std::uint32_t first = 0;
                std::uint32_t last = 0;
                while (ranges.next(first, last))
                {
                    try
                    {
                        body.run(first, last, ranges);
                        return;
                    }
                    catch (...)
                    {
                        store_exception(std::current_exception());
                    }
                }
            }

            // Rethrow the first exception, if any.
            void rethrow() const
            {
                if (exception)
                {
                    std::rethrow_exception(exception);
                }
            }

            // The flag that is set once all jobs were released (see
            // region_body::work_done).
            std::atomic<bool> const* done_flag() const noexcept
            {
                return &finish.done;
            }

        private:
            // The next job of a share, nothing if all jobs have run. Once an
            // exception was stored the jobs left are taken without running
            // them.
            hpx::optional<std::uint32_t> next_job(
                typename layout_type::position& p,
                std::uint32_t const self) noexcept
            {
                while (true)
                {
                    if (auto const job = layout.pop(p))
                    {
                        if (!skip_jobs.load(std::memory_order_relaxed))
                        {
                            return job;
                        }
                        layout.take_rest(p);
                    }

                    // A share that made a node ready goes on with it: with
                    // its own entry of the node if it has one (a node that has
                    // a part on every worker), with the entry of its owner
                    // otherwise. The other shares would only find it with
                    // their next search, which takes long with many workers.
                    // A share is woken for each of the other entries that got
                    // ready, once all of them are: the owners of the first few,
                    // or all shares if there are more.
                    constexpr std::uint32_t max_owners = 4;
                    std::uint32_t owners[max_owners] = {};
                    std::uint32_t num_ready = 0;
                    std::uint32_t ready_owner = layout_type::no_entry;
                    auto const wake_later = [&](std::uint32_t const owner) {
                        if (num_ready < max_owners)
                        {
                            owners[num_ready] = owner;
                        }
                        ++num_ready;
                    };
                    if (std::uint32_t const count = layout.leave(p,
                            [&](std::uint32_t const owner) {
                                if (ready_owner == layout_type::no_entry)
                                {
                                    ready_owner = owner;
                                }
                                else if (owner == self)
                                {
                                    wake_later(
                                        std::exchange(ready_owner, owner));
                                }
                                else
                                {
                                    wake_later(owner);
                                }
                            });
                        count != 0 &&
                        finish.remaining.fetch_sub(
                            count, std::memory_order_acq_rel) == count)
                    {
                        // seq_cst, see dependent_shares_parking
                        finish.done.store(true, std::memory_order_seq_cst);
                        parking.wake_all();
                    }

                    if (num_ready > max_owners)
                    {
                        parking.wake_all();
                    }
                    else
                    {
                        std::for_each_n(
                            owners, num_ready, [&](std::uint32_t const owner) {
                                parking.wake(owner);
                            });
                    }

                    if (ready_owner != layout_type::no_entry)
                    {
                        if (auto const next =
                                layout.find_entry_of(ready_owner, self))
                        {
                            enter(p, *next);
                            continue;
                        }
                    }

                    auto const found = wait_for_entry(self);
                    if (!found)
                    {
                        return {};
                    }
                    enter(p, *found);
                }
            }

            // Make an entry the current one of a share. If it has more jobs
            // than this share runs next, another share is woken to help, which
            // does the same: a node may have fewer jobs than there are shares,
            // all in one entry.
            void enter(typename layout_type::position& p,
                std::pair<std::uint32_t, bool> const found) noexcept
            {
                layout_type::enter(p, found);
                if (layout[found.first].range.has_several())
                {
                    parking.wake(layout_type::no_entry);
                }
            }

            // Wait for a ready entry. Returns nothing once all jobs have run.
            //
            // Nothing ready: wait for a release of another share, or for the
            // end. The other shares run on cores of their own, so a release
            // usually comes soon, while this spins. It may take long, though:
            // a job may even block (a remote read of a segmented iterator
            // waits for its reply), and wait for a thread that can only run on
            // this core. So this suspends after a while, until a share has
            // jobs for it. A suspension throws an interruption of the calling
            // thread: it becomes the region's exception (which skips the jobs
            // that haven't started), and the share goes on waiting until the
            // region is done.
            hpx::optional<std::pair<std::uint32_t, bool>> wait_for_entry(
                std::uint32_t const self) noexcept
            {
                hpx::optional<std::pair<std::uint32_t, bool>> found;
                while (true)
                {
                    try
                    {
                        // seq_cst, see dependent_shares_parking
                        parking.wait(self, [&] {
                            if (finish.done.load(std::memory_order_seq_cst))
                            {
                                return true;
                            }
                            found = layout.find_entry(self, true, &finish.done);
                            return found.has_value();
                        });
                        return found;
                    }
                    catch (...)
                    {
                        store_exception(std::current_exception());
                    }
                }
            }

            void store_exception(std::exception_ptr e) noexcept
            {
                {
                    std::lock_guard<hpx::spinlock_no_backoff> l(mtx);
                    if (!exception)
                    {
                        exception = HPX_MOVE(e);
                    }
                }
                skip_jobs.store(true, std::memory_order_relaxed);
            }

            // Read by every share for every job and search, changed only after
            // an exception (skip_jobs).
            layout_type layout;
            hpx::parallel::execution::detail::erased_body body;
            std::atomic<bool> skip_jobs{false};

            // The two fields that all shares change or poll, each on a cache
            // line of its own, so that the reads above don't wait for their
            // changes. (The state lives on the caller's stack: it is padded,
            // not aligned to cache lines. By two lines, as processors may
            // fetch the neighbor of a line with it.)
            struct padded_end
            {
                explicit padded_end(std::uint32_t const jobs) noexcept
                  : remaining(jobs)
                {
                }

                char remaining_padding[2 * threads::get_cache_line_size()];

                // The jobs that haven't been released yet (run or skipped),
                // changed by every share that leaves an entry.
                std::atomic<std::uint32_t> remaining;

                char done_padding[2 * threads::get_cache_line_size()];

                // Set by the release that brings remaining to 0: the waiting
                // shares (see wait_for_entry) and their searches (see
                // find_entry) stop, and so does the region (see
                // region_body::work_done). Written once, read by all shares.
                std::atomic<bool> done{false};

                char done_end_padding[2 * threads::get_cache_line_size()];
            };
            padded_end finish;

            dependent_shares_parking parking;

            // never yields: a yield could throw an interruption out of the
            // noexcept store_exception
            hpx::spinlock_no_backoff mtx;
            std::exception_ptr exception;
        };

        // The body of the parallel region that runs a dependent_region: an
        // index for each share.
        HPX_CXX_CORE_EXPORT template <typename Graph>
        struct dependent_region_shares
        {
            void operator()(std::size_t first, std::size_t const last) const
            {
                for (/**/; first != last; ++first)
                {
                    state->run_share(static_cast<std::uint32_t>(first));
                }
            }

            dependent_region<Graph>* state;
        };

        // The body of the parallel region that runs the jobs of one level of
        // a graph, if each of them needs a task of its own: an index for each
        // job.
        HPX_CXX_CORE_EXPORT template <typename Graph>
        struct dependent_level_jobs
        {
            void operator()(std::size_t first, std::size_t const last) const
            {
                auto const jobs = order->jobs_of_level(level);
                for (/**/; first != last; ++first)
                {
                    std::uint32_t const job =
                        jobs[static_cast<std::uint32_t>(first)];
                    body->run(job, job + 1);
                }
            }

            hpx::parallel::execution::detail::erased_body const* body;
            level_order<Graph> const* order;
            std::uint32_t level;
        };

        // The body of the parallel region that runs the jobs of one step of a
        // graph: an index for each job, starting with the given one.
        HPX_CXX_CORE_EXPORT struct dependent_step_jobs
        {
            void operator()(
                std::size_t const first, std::size_t const last) const
            {
                body->run(first_job + static_cast<std::uint32_t>(first),
                    first_job + static_cast<std::uint32_t>(last));
            }

            hpx::parallel::execution::detail::erased_body const* body;
            std::uint32_t first_job;
        };

        // The shared data of a shared_suspending_fork_join_executor: the one
        // instance for the pool of the calling thread and the given
        // configuration, created on first use. Returns nullptr if the
        // calling thread is not an HPX thread, or if it can't be created.
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT
            std::shared_ptr<suspending_fork_join_shared_data>
            suspending_fork_join_shared_instance(
                threads::thread_priority priority,
                threads::thread_stacksize stacksize,
                fork_join_executor::loop_schedule sched,
                std::chrono::nanoseconds spin_duration,
                char const* annotation) noexcept;

        // all PUs of the pool of the calling thread (or the default pool)
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT hpx::threads::mask_type
        suspending_fork_join_default_pu_mask();

        // whether the calling thread is an HPX worker thread running on one
        // of the PUs of the mask
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool suspending_fork_join_caller_on(
            hpx::threads::mask_cref_type mask) noexcept;
    }    // namespace detail

    /// \brief An executor with fork-join (blocking) semantics whose waiting
    ///        threads suspend instead of spinning.
    ///
    /// The suspending_fork_join_executor does the same job as the
    /// fork_join_executor: it runs each parallel region on a fixed set of
    /// worker threads, one per processing unit (PU), and the calling thread
    /// takes part in the region if it runs on one of these PUs. Its waiting
    /// threads (the workers between two regions and the caller at the end of
    /// a region) spin for a short time only (the spin duration), and then
    /// suspend until they are woken up. Other work can run on their cores
    /// meanwhile, and idle cores can go to sleep.
    ///
    /// The executor is constexpr default constructible. It creates its worker
    /// threads on first use, on the pool of the thread that uses it first (or
    /// the default pool). Copies have reference semantics: copying an
    /// executor on an HPX thread creates the worker threads first if needed,
    /// and the copy shares them. Copies of an executor constructed with a PU
    /// mask always share its worker threads. Copies of a default constructed
    /// executor made before the HPX runtime runs (or on a thread that is not
    /// an HPX thread) share nothing with the original until it is used; each
    /// of them creates its own worker threads on first use. Several HPX
    /// threads may copy the same executor at the same time: those copies
    /// share the same worker threads. The worker threads exit when the last
    /// copy that shares them is destroyed, or when the runtime starts to shut
    /// down (in hpx::finalize, see hpx::register_pre_shutdown_function),
    /// whichever comes first: suspended threads would keep the runtime from
    /// stopping.
    /// Using the executor after its worker threads exited throws
    /// invalid_status.
    ///
    /// Every PU gets a worker thread. The calling thread takes part in a
    /// parallel region, in place of the worker thread of its PU, if it is a
    /// worker thread of the same pool running on a PU of the region.
    /// Otherwise it suspends until the region has finished. Regions on
    /// different PUs may run at the same time, scheduled from different
    /// threads; scheduling a region on PUs that run another region (or the
    /// one it is scheduled from) throws bad_request. A region of a single
    /// index or on a single PU runs on the calling thread and claims no PU
    /// if the calling thread runs on one of the executor's PUs, so it never
    /// throws for that; from any other thread it claims a PU, and throws if
    /// that PU runs another region.
    /// shared_suspending_fork_join_executor runs a region on any free PUs
    /// instead, as many as it asks for, and through a parallel_executor if
    /// fewer are free.
    ///
    /// \tparam Shared true for a shared_suspending_fork_join_executor, false
    ///         for a suspending_fork_join_executor.
    HPX_CXX_CORE_EXPORT template <bool Shared>
    class basic_suspending_fork_join_executor
    {
    public:
        /// Type of loop schedule, see fork_join_executor::loop_schedule.
        using loop_schedule = fork_join_executor::loop_schedule;

        /// \cond NOINTERNAL
        using execution_category = hpx::execution::parallel_execution_tag;
        using executor_parameters_type =
            hpx::execution::experimental::default_parameters;
        /// \endcond

        /// The default time the waiting threads spin before they suspend.
        static constexpr std::chrono::nanoseconds default_spin_duration =
            std::chrono::microseconds(20);

    private:
        /// \cond NOINTERNAL

        using shared_data = detail::suspending_fork_join_shared_data;

        template <std::size_t... Is, typename F, typename A, typename Tuple>
        static decltype(auto) invoke_element(
            hpx::util::index_pack<Is...>, F& f, A&& a, Tuple& t)
        {
            return HPX_INVOKE(f, HPX_FORWARD(A, a), hpx::get<Is>(t)...);
        }

        // Create the shared data and the worker threads, if needed.
        shared_data& data() const
        {
            // Other threads may copy this executor at the same time: the
            // first data published is used by all of them.
            shared_data* data_ptr = shared_data_.get();
            if (!data_ptr)
            {
                data_ptr = shared_data_.publish(std::make_shared<shared_data>(
                    worker_priority(), worker_stacksize(), schedule_,
                    spin_duration_, nullptr));
            }

            shared_data& data = *data_ptr;
            if (!data.started() && data.start(annotation()))
            {
                // The worker threads would keep the runtime from stopping if
                // it doesn't stop them: it is too late to start them if this
                // fails.
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        shared_data::stop_on_shutdown(shared_data_.shared());
                    },
                    [&](std::exception_ptr&& ep) {
                        data.stop_workers();
                        std::rethrow_exception(HPX_MOVE(ep));
                    });
            }
            return data;
        }

        // The shared data a copy of this executor refers to. A shared
        // executor never holds any (see shared_instance).
        std::shared_ptr<shared_data> data_for_copy() const
        {
            if constexpr (!Shared)
            {
                // Another thread may have published the data without having
                // started the worker threads yet.
                if (threads::get_self_id_data() != nullptr)
                {
                    if (auto const* const data_ptr = shared_data_.get();
                        data_ptr == nullptr || !data_ptr->started())
                    {
                        (void) data();
                    }
                }
            }
            return shared_data_.shared();
        }

        // The shared data of a shared executor: the one instance for the
        // pool of the calling thread and the configuration of this executor.
        // Returns nullptr if the calling thread is not an HPX thread, or if
        // it can't be created.
        std::shared_ptr<shared_data> shared_instance() const noexcept
        {
            return detail::suspending_fork_join_shared_instance(
                worker_priority(), worker_stacksize(), schedule_,
                spin_duration_, annotation());
        }

        // any_order says whether the body can run its indices in any order
        template <typename Body>
        void run_region(Body const& body, std::size_t const size,
            bool const any_order = true) const
        {
            // The worker threads have fixed places, the placement mode says
            // which indices a share gets and in which order it runs them.
            using hint = hpx::threads::thread_placement_hint;
            hint const mode =
                experimental::get_hint(parallel_exec_).placement_mode();
            if (mode == hint::none || mode == hint::depth_first || !any_order)
            {
                run_erased_region(detail::region_body(body), size);
                return;
            }

            detail::region_placement placement(mode, size);
            detail::placed_body<Body> const placed{&placement, body};
            run_erased_region(detail::region_body(placed), size, &placement);
        }

        void run_erased_region(detail::region_body const erased,
            std::size_t const size,
            detail::region_placement* const placement = nullptr) const
        {
            if (!try_run_region(erased, size, placement))
            {
                detail::run_region_on_cores(
                    parallel_exec_, erased, size, placement);
            }
        }

        // Run a region. Returns false, and does nothing, if the shared
        // instance has too few free slots for it (only for a shared
        // executor).
        [[nodiscard]] bool try_run_region(detail::region_body const body,
            std::size_t const size,
            detail::region_placement* const placement = nullptr) const
        {
            if (size == 0)
            {
                return true;
            }

            // A hint that tasks must not be combined says that the iterations
            // depend on each other: each one needs a task of its own, which
            // the parallel_executor gives them.
            if (hpx::threads::do_not_combine_tasks(
                    experimental::get_hint(parallel_exec_).sharing_mode()))
            {
                detail::run_region_independent(parallel_exec_, body, size);
                return true;
            }

            // A region of a single index, or on a single core, runs on the
            // calling thread if that runs on one of the executor's PUs, as a
            // parallel_executor runs a single chunk: there is nothing to
            // share out. Otherwise it runs on one worker thread.
            if ((size <= 1 || region_num_cores() <= 1) &&
                detail::suspending_fork_join_caller_on(
                    query(experimental::get_processing_units_mask_t{})))
            {
                body(0, size);
                return true;
            }

            if constexpr (Shared)
            {
                // Use the shared instance if enough of its slots are free.
                auto const data = shared_instance();
                return data &&
                    data->try_execute_region(body, size, region_first_core(),
                        region_num_cores(), annotation(), placement);
            }
            else
            {
                // a first core that was given as a slot (wrapping around),
                // so that none of them is taken for caller_first
                shared_data& d = data();
                std::size_t const first = !first_core_given_ ?
                    shared_data::caller_first :
                    (d.num_threads_ == 0 ?
                            0 :
                            region_first_core() % d.num_threads_);
                d.execute_region(body, size, first, region_num_cores(),
                    annotation(), placement);
                return true;
            }
        }

        // the slots of the regions, see parallel_exec_
        std::size_t region_first_core() const
        {
            return experimental::get_first_core(parallel_exec_);
        }

        std::size_t region_num_cores() const
        {
            return experimental::processing_units_count(parallel_exec_);
        }

        template <typename... Fs>
        void sync_invoke_impl(Fs&&... fs) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            char const* const annotation = this->annotation();
            hpx::scoped_annotation annotate(annotation ?
                    annotation :
                    "suspending_fork_join_executor::sync_invoke");
#endif
            auto function_pack = hpx::forward_as_tuple(HPX_FORWARD(Fs, fs)...);
            auto body = [&](std::size_t first, std::size_t const last) {
                for (/**/; first != last; ++first)
                {
                    hpx::visit([](auto&& f) { HPX_INVOKE(f); },
                        hpx::detail::runtime_get(function_pack, first));
                }
            };
            run_region(body, sizeof...(Fs));
        }

        static hpx::threads::mask_type default_pu_mask()
        {
            return detail::suspending_fork_join_default_pu_mask();
        }
        /// \endcond

    public:
        /// \cond NOINTERNAL
        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_sync_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
            HPX_TRACING_MARK_EVENT(
                "suspending_fork_join_executor::bulk_sync_execute");

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            char const* const annotation = this->annotation();
            hpx::scoped_annotation annotate(annotation ?
                    annotation :
                    "suspending_fork_join_executor::bulk_sync_execute");
#endif
            using result_type =
                hpx::parallel::execution::detail::bulk_execute_result_t<F, S,
                    Ts...>;
            using index_pack_type = hpx::util::make_index_pack_t<sizeof...(Ts)>;

            auto argument_pack = hpx::forward_as_tuple(HPX_FORWARD(Ts, ts)...);
            std::size_t const size = hpx::util::size(shape);
            detail::shape_iterators const elements(
                hpx::util::begin(shape), size);
            if constexpr (std::is_void_v<result_type>)
            {
                auto body = [&, f = f](
                                std::size_t i, std::size_t const last) mutable {
                    for (auto it = elements[i]; i != last; ++i, ++it)
                    {
                        invoke_element(
                            index_pack_type{}, f, *it, argument_pack);
                    }
                };
                run_region(body, size, elements.multi_pass);
            }
            else
            {
                // The threads write their results concurrently, which the bits
                // of a vector<bool> don't allow.
                constexpr bool is_bool =
                    std::is_same_v<result_type, std::vector<bool>>;
                std::conditional_t<is_bool, std::vector<char>, result_type>
                    results(size);
                auto body = [&, f = f](
                                std::size_t i, std::size_t const last) mutable {
                    for (auto it = elements[i]; i != last; ++i, ++it)
                    {
                        results[i] = invoke_element(
                            index_pack_type{}, f, *it, argument_pack);
                    }
                };
                run_region(body, size, elements.multi_pass);
                if constexpr (is_bool)
                {
                    return result_type(results.begin(), results.end());
                }
                else
                {
                    return results;
                }
            }
        }

        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_async_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
            using result_type =
                hpx::parallel::execution::detail::bulk_execute_result_t<F, S,
                    Ts...>;

            // Forward to the synchronous version: this thread takes part in
            // the region, so the future can be made ready only at its end.
            return hpx::detail::try_catch_exception_ptr(
                [&]() {
                    if constexpr (std::is_void_v<result_type>)
                    {
                        bulk_sync_execute(
                            HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
                        return hpx::make_ready_future();
                    }
                    else
                    {
                        auto&& result = bulk_sync_execute(
                            HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
                        return hpx::make_ready_future(HPX_MOVE(result));
                    }
                },
                [&](std::exception_ptr&& ep) {
                    return hpx::make_exceptional_future<result_type>(
                        HPX_MOVE(ep));
                });
        }

        // Run f(job, ts...) for the jobs of a static job graph, a job after
        // the jobs of the nodes it waits for (see
        // hpx::parallel::execution::bulk_sync_execute_dependent). The graph
        // runs in one region of as many shares as its widest level has jobs
        // (at most the executor's processing units), so that the other
        // processing units stay free for other regions. A graph whose nodes
        // each wait for the one before runs as a region for each node instead.
        // The shared executor runs the graph on its parallel_executor if not
        // enough of them are free.
        template <typename F,
            hpx::execution::experimental::static_job_graph Graph,
            typename... Ts>
        void bulk_sync_execute_dependent(
            F&& f, Graph const& graph, Ts&&... ts) const
        {
            HPX_TRACING_MARK_EVENT(
                "suspending_fork_join_executor::bulk_sync_execute_dependent");

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            char const* const annotation = this->annotation();
            hpx::scoped_annotation annotate(annotation ?
                    annotation :
                    "suspending_fork_join_executor::"
                    "bulk_sync_execute_dependent");
#endif
            HPX_ASSERT(graph.finished());
            if (graph.jobs() == 0)
            {
                return;
            }

            // Jobs that must not be combined get a task each: the levels run
            // one after the other, with hierarchical spawning (as the bulk
            // operations do for this hint).
            if (hpx::threads::do_not_combine_tasks(
                    experimental::get_hint(parallel_exec_).sharing_mode()))
            {
                // each job gets its own copy of the function and the arguments
                hpx::parallel::execution::detail::graph_body<
                    std::remove_reference_t<F>&, std::decay_t<Ts>...>
                body(f, ts...);
                hpx::parallel::execution::detail::erased_body jobs;
                jobs.set_body(body);

                level_order<Graph> const order(graph);
                for (std::uint32_t level = 0; level != order.levels(); ++level)
                {
                    detail::dependent_level_jobs<Graph> const level_jobs{
                        &jobs, &order, level};
                    detail::run_region_independent(parallel_exec_,
                        detail::region_body(level_jobs),
                        order.jobs_of_level(level).size());
                }
                return;
            }

            // If each node waits for the one before it, no job can start before
            // all jobs of the node before have run. The nodes then run as one
            // region after the other: starting a region costs less than
            // handing the jobs of a node to shares that wait for them. An
            // exception ends the operation after the region that threw it.
            if (std::ranges::all_of(
                    std::views::iota(std::uint32_t(0), graph.nodes()),
                    [&](std::uint32_t const node) {
                        return graph.level(node) == node;
                    }))
            {
                hpx::parallel::execution::detail::graph_body<
                    std::remove_reference_t<F>&,
                    std::remove_reference_t<Ts>&...>
                body(f, ts...);
                hpx::parallel::execution::detail::erased_body jobs;
                jobs.set_body(body);

                for (std::uint32_t node = 0; node != graph.nodes(); ++node)
                {
                    std::uint32_t const first = graph.first_job(node);
                    detail::dependent_step_jobs const step{&jobs, first};
                    run_erased_region(detail::region_body(step),
                        graph.last_job(node) - first);
                }
                return;
            }

            using layout_type =
                hpx::parallel::execution::detail::dependent_jobs_layout<Graph>;
            std::uint32_t const width = (std::max) (std::uint32_t(1),
                (std::min) (layout_type::width(graph),
                    static_cast<std::uint32_t>(region_num_cores())));

            // the body uses the function and the arguments of the caller
            hpx::parallel::execution::detail::graph_body<
                std::remove_reference_t<F>&, std::remove_reference_t<Ts>&...>
            body(f, ts...);
            detail::dependent_region<Graph> state(
                graph, body, width, spin_duration_);
            detail::dependent_region_shares<Graph> const shares{&state};

            // The region ends with the release of the last job: shares that
            // didn't start yet have nothing left to do. A shared executor
            // whose shared instance has too few free slots runs the graph
            // through the parallel_executor (the shares wait for each other's
            // jobs: they can't run as independent tasks).
            if (!try_run_region(
                    detail::region_body(shares, state.done_flag()), width))
            {
                hpx::parallel::execution::bulk_sync_execute_dependent(
                    parallel_exec_, f, graph, ts...);
            }

            state.rethrow();
        }

        // The asynchronous form runs the synchronous one on a task of the
        // parallel_executor, so that the calling thread doesn't take part in
        // the region. The graph has to outlive the returned future.
        template <typename F,
            hpx::execution::experimental::static_job_graph Graph,
            typename... Ts>
        hpx::future<void> bulk_async_execute_dependent(
            F&& f, Graph const& graph, Ts&&... ts) const
        {
            return hpx::parallel::execution::async_execute(parallel_exec_,
                [exec = *this, f = HPX_FORWARD(F, f), &graph,
                    ts = hpx::make_tuple(HPX_FORWARD(Ts, ts)...)]() mutable {
                    hpx::invoke_fused(
                        [&](auto&... args) {
                            exec.bulk_sync_execute_dependent(f, graph, args...);
                        },
                        ts);
                });
        }

        template <typename F, typename... Fs>
            requires(std::invocable<F> && (std::invocable<Fs> && ...))
        void sync_invoke(F&& f, Fs&&... fs) const
        {
            sync_invoke_impl(HPX_FORWARD(F, f), HPX_FORWARD(Fs, fs)...);
        }

        template <typename F, typename... Fs>
            requires(std::invocable<F> && (std::invocable<Fs> && ...))
        hpx::future<void> async_invoke(F&& f, Fs&&... fs) const
        {
            return hpx::detail::try_catch_exception_ptr(
                [&]() {
                    sync_invoke_impl(HPX_FORWARD(F, f), HPX_FORWARD(Fs, fs)...);
                    return hpx::make_ready_future();
                },
                [&](std::exception_ptr&& ep) {
                    return hpx::make_exceptional_future<void>(HPX_MOVE(ep));
                });
        }

        bool operator==(
            basic_suspending_fork_join_executor const& rhs) const noexcept
        {
            if (schedule_ != rhs.schedule_ ||
                spin_duration_ != rhs.spin_duration_ ||
                parallel_exec_ != rhs.parallel_exec_ ||
                first_core_given_ != rhs.first_core_given_ ||
                experimental::get_first_core(parallel_exec_) !=
                    experimental::get_first_core(rhs.parallel_exec_) ||
                experimental::processing_units_count(parallel_exec_) !=
                    experimental::processing_units_count(rhs.parallel_exec_))
            {
                return false;
            }
            auto const* lhs_mask = given_pu_mask();
            auto const* rhs_mask = rhs.given_pu_mask();
            if (lhs_mask == rhs_mask)
            {
                return true;
            }
            return lhs_mask && rhs_mask && *lhs_mask == *rhs_mask;
        }

        bool operator!=(
            basic_suspending_fork_join_executor const& rhs) const noexcept
        {
            return !(*this == rhs);
        }

        [[nodiscard]] basic_suspending_fork_join_executor const& context()
            const noexcept
        {
            return *this;
        }
        /// \endcond

        /// \brief Construct an executor with the default configuration.
        constexpr basic_suspending_fork_join_executor() noexcept
          : basic_suspending_fork_join_executor(
                threads::thread_priority::default_)
        {
        }

        /// \brief Construct an executor that uses all PUs of the pool. The
        ///        worker threads are created on first use.
        ///
        /// \param priority  The priority of the worker threads and of the
        ///        tasks of the embedded parallel_executor. The worker threads
        ///        get thread_priority::bound if it is
        ///        thread_priority::default_, so that they stay on their
        ///        cores.
        /// \param stacksize The stacksize of the worker threads. It can't be
        ///        thread_stacksize::nostack, as the worker threads suspend.
        /// \param sched     The loop schedule of the parallel regions.
        /// \param spin_duration The time a waiting thread spins before it
        ///        suspends.
        explicit constexpr basic_suspending_fork_join_executor(
            threads::thread_priority priority,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::small_,
            loop_schedule sched = loop_schedule::dynamic,
            std::chrono::nanoseconds spin_duration =
                default_spin_duration) noexcept
          : spin_duration_(spin_duration)
          , schedule_(sched)
          , parallel_exec_(priority, stacksize)
        {
        }

        /// \brief Construct a suspending_fork_join_executor that uses the
        ///        given PUs. The worker threads are created on first use.
        ///
        /// \param pu_mask   The PUs to use for the worker threads.
        /// \param priority  The priority of the worker threads (see
        ///        above).
        /// \param stacksize The stacksize of the worker threads. It can't be
        ///        thread_stacksize::nostack, as the worker threads suspend.
        /// \param sched     The loop schedule of the parallel regions.
        /// \param spin_duration The time a waiting thread spins before it
        ///        suspends.
        explicit basic_suspending_fork_join_executor(
            hpx::threads::mask_cref_type pu_mask,
            threads::thread_priority priority =
                threads::thread_priority::default_,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::small_,
            loop_schedule sched = loop_schedule::dynamic,
            std::chrono::nanoseconds spin_duration = default_spin_duration)
            requires(!Shared)
          : spin_duration_(spin_duration)
          , schedule_(sched)
          , parallel_exec_(priority, stacksize)
        {
            shared_data_.assign(std::make_shared<shared_data>(
                worker_priority(), stacksize, sched, spin_duration, &pu_mask));
        }

        /// \brief Copy an executor. Copying on an HPX thread creates the
        ///        worker threads of \a rhs first, if needed, and the copy
        ///        shares them.
        constexpr basic_suspending_fork_join_executor(
            basic_suspending_fork_join_executor const& rhs)
          : spin_duration_(rhs.spin_duration_)
          , schedule_(rhs.schedule_)
          , parallel_exec_(rhs.parallel_exec_)
          , first_core_given_(rhs.first_core_given_)
        {
            if (!std::is_constant_evaluated())
            {
                copy_data_from(rhs);
            }
        }

        basic_suspending_fork_join_executor(
            basic_suspending_fork_join_executor&&) noexcept = default;

        constexpr basic_suspending_fork_join_executor& operator=(
            basic_suspending_fork_join_executor const& rhs)
        {
            if (this != &rhs)
            {
                if (std::is_constant_evaluated())
                {
                    shared_data_.reset();
                }
                else
                {
                    copy_data_from(rhs);
                }
                spin_duration_ = rhs.spin_duration_;
                schedule_ = rhs.schedule_;
                parallel_exec_ = rhs.parallel_exec_;
                first_core_given_ = rhs.first_core_given_;
            }
            return *this;
        }

        basic_suspending_fork_join_executor& operator=(
            basic_suspending_fork_join_executor&&) noexcept = default;

        constexpr ~basic_suspending_fork_join_executor() = default;

        /// \cond NOINTERNAL
        // The properties apply to the parallel_executor as well (see
        // parallel_exec_).
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_annotation_t, char const* annotation) const
        {
            auto exec_with_annotation = *this;
            exec_with_annotation.set_annotation(annotation);
            return exec_with_annotation;
        }

        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_annotation_t, std::string annotation) const
        {
            auto exec_with_annotation = *this;
            exec_with_annotation.set_annotation(
                hpx::detail::store_function_annotation(HPX_MOVE(annotation)));
            return exec_with_annotation;
        }

        [[nodiscard]] char const* query(
            experimental::get_annotation_t) const noexcept
        {
            return annotation();
        }

        [[nodiscard]] hpx::threads::mask_type query(
            experimental::get_processing_units_mask_t) const
        {
            if (auto const* data = shared_data_.get();
                data && (data->started() || data->has_pu_mask_))
            {
                return data->pu_mask_;
            }
            return default_pu_mask();
        }

        [[nodiscard]] hpx::threads::mask_type query(
            experimental::get_cores_mask_t) const
        {
            return query(experimental::get_processing_units_mask_t{});
        }

        // the PU of the first slot of the regions
        [[nodiscard]] std::size_t query(experimental::get_first_core_t) const
        {
            auto const mask =
                query(experimental::get_processing_units_mask_t{});
            std::size_t const count = hpx::threads::count(mask);
            if (count == 0)
            {
                return 0;
            }

            std::size_t slot = region_first_core() % count;
            auto const size = hpx::threads::mask_size(mask);
            for (std::size_t i = 0; i != size; ++i)
            {
                if (hpx::threads::test(mask, i) && slot-- == 0)
                    return i;
            }
            return 0;
        }

        // The smallest of the chunking costs this executor may get (see
        // has_configured_chunking_costs_v): for a shared executor also those
        // of the parallel_executor it runs its loops through while its
        // shared instance has too few free slots.
        [[nodiscard]] static experimental::detail::chunking_cost_bounds query(
            experimental::detail::get_chunking_cost_bounds_t) noexcept
        {
            auto const bounds =
                experimental::detail::get_chunking_cost_bounds(experimental::
                        detail::chunking_cost_executor::suspending_fork_join);
            if constexpr (Shared)
            {
                return experimental::detail::min_chunking_cost_bounds(bounds,
                    experimental::detail::get_chunking_cost_bounds(
                        experimental::detail::chunking_cost_executor::
                            parallel));
            }
            else
            {
                return bounds;
            }
        }

        // The minimal run time of a chunk and what more than one core costs
        // on this executor, for the number of its PUs
        // (hpx.task_size_chunk_size.suspending_fork_join, for the shared
        // executor too), or the defaults. A shared executor whose shared
        // instance has fewer free slots than a region on all its PUs needs
        // answers with the parallel_executor's values: an estimate, as a
        // smaller region may still find enough free slots and run on the
        // shared instance.
        [[nodiscard]] experimental::chunking_costs query(
            experimental::get_chunking_costs_t) const noexcept
        {
            if constexpr (Shared)
            {
                auto const data = shared_instance();
                if (!data || !data->has_free_slots(region_num_cores()))
                {
                    return experimental::get_chunking_costs(parallel_exec_);
                }

                // Cached by the shared instance (a shared executor holds no
                // data of its own), for its PUs: the full mask of the pool of
                // the caller, which the instance was found by.
                return data->costs_cache_.get(1, [&] {
                    return experimental::detail::lookup_executor_chunking_costs(
                        "suspending_fork_join", data->pu_mask_);
                });
            }
            else
            {
                try
                {
                    auto const compute = [&] {
                        return experimental::detail::
                            lookup_executor_chunking_costs(
                                "suspending_fork_join",
                                query(experimental::
                                        get_processing_units_mask_t{}));
                    };

                    // cached once the PU mask is fixed
                    if (auto const* data = shared_data_.get();
                        data && (data->started() || data->has_pu_mask_))
                    {
                        return data->costs_cache_.get(1, compute);
                    }
                    return compute().costs;
                }
                catch (...)
                {
                    // the runtime isn't running
                    return experimental::detail::get_default_chunking_costs();
                }
            }
        }

        // The regions run on num_cores worker threads (or on all of them if
        // num_cores is 0 or larger than their number), the others are not
        // woken.
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_processing_units_count_t tag,
            std::size_t const num_cores) const&
        {
            auto exec = *this;
            exec.parallel_exec_ = tag(parallel_exec_, num_cores);
            return exec;
        }

        // the same from an executor that isn't used anymore, without copying
        // it (and the shared data)
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_processing_units_count_t tag,
            std::size_t const num_cores) &&
        {
            basic_suspending_fork_join_executor exec(HPX_MOVE(*this));
            exec.parallel_exec_ = tag(exec.parallel_exec_, num_cores);
            return exec;
        }

        // The regions start at the given slot (wrapping around). The slots
        // are the PUs of the executor, in the order of the worker threads of
        // the pool: for an executor on all PUs of the pool, first_core is the
        // number of a worker thread of the pool.
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_first_core_t tag,
            std::size_t const first_core) const
        {
            auto exec = *this;
            exec.parallel_exec_ = tag(parallel_exec_, first_core);
            if constexpr (!Shared)
            {
                exec.first_core_given_ = true;
            }
            return exec;
        }

        // the parameters choose the number of cores of a loop (see
        // processing_units_count below), so they tell whether it runs on one
        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] constexpr bool query(experimental::runs_on_one_core_t,
            Parameters&& params, hpx::chrono::steady_duration const& iter_dur,
            std::size_t num_tasks) const noexcept
        {
            return experimental::detail::parameters_runs_on_one_core(
                params, *this, iter_dur, num_tasks);
        }

        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] std::size_t query(experimental::processing_units_count_t,
            Parameters&& params,
            hpx::chrono::steady_duration const& iter_dur =
                hpx::chrono::null_duration,
            std::size_t num_tasks = 0) const
        {
            using exec_type = std::decay_t<decltype(*this)>;
            if constexpr (requires(std::decay_t<Parameters> const& p,
                              exec_type const& e,
                              hpx::chrono::steady_duration const& d) {
                              p.processing_units_count(e, d, std::size_t{});
                          })
            {
                return HPX_FORWARD(Parameters, params)
                    .processing_units_count(*this, iter_dur, num_tasks);
            }
            else
            {
                std::size_t const num_threads = [&] {
                    if (auto const* data = shared_data_.get();
                        data && data->started())
                    {
                        return data->num_threads_;
                    }
                    return hpx::threads::count(
                        query(experimental::get_processing_units_mask_t{}));
                }();
                return (std::min) (region_num_cores(), num_threads);
            }
        }

        /// P2300 get_scheduler bridge
        hpx::execution::experimental::executor_scheduler<
            basic_suspending_fork_join_executor>
        query(hpx::execution::experimental::get_scheduler_t) const noexcept
        {
            // The scheduler shares the worker threads, unless they can't be
            // created now; it then creates its own on first use.
            hpx::detail::try_catch_exception_ptr(
                [&] { (void) data_for_copy(); }, [](std::exception_ptr&&) {});
            return hpx::execution::experimental::executor_scheduler<
                basic_suspending_fork_join_executor>(
                basic_suspending_fork_join_executor(*this, no_init));
        }
        /// \endcond

        [[nodiscard]] threads::thread_priority query(
            experimental::get_priority_t tag) const noexcept
        {
            return tag(parallel_exec_);
        }

        [[nodiscard]] threads::thread_stacksize query(
            experimental::get_stacksize_t tag) const noexcept
        {
            return tag(parallel_exec_);
        }

        /// \cond NOINTERNAL
        // Both executors run a single synchronous task on the calling thread,
        // through the parallel_executor of this executor (which has its
        // properties). The parallel algorithms use it for a loop that gets
        // one core and one chunk, instead of running a region.
        template <typename F, typename... Ts>
        decltype(auto) sync_execute(F&& f, Ts&&... ts) const
        {
            return embedded_parallel_executor().sync_execute(
                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        // suspending_fork_join_executor runs an asynchronous single task as a
        // parallel region of one index, i.e. on the calling thread, and
        // returns a ready future, as bulk_async_execute does.
        template <typename F, typename... Ts>
            requires(!Shared)
        decltype(auto) async_execute(F&& f, Ts&&... ts) const
        {
            using result_type =
                hpx::util::detail::invoke_deferred_result_t<F, Ts...>;

            // The if constexpr is outside of the lambdas: MSVC compiled the
            // discarded branch of an if constexpr inside the (non-template)
            // lambda, i.e. hpx::optional<void> for a function returning void.
            if constexpr (std::is_void_v<result_type>)
            {
                return hpx::detail::try_catch_exception_ptr(
                    [&]() {
                        auto body = [&](std::size_t, std::size_t) {
                            HPX_INVOKE(
                                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
                        };
                        run_region(body, 1);
                        return hpx::make_ready_future();
                    },
                    [&](std::exception_ptr&& ep) {
                        return hpx::make_exceptional_future<void>(HPX_MOVE(ep));
                    });
            }
            else
            {
                return hpx::detail::try_catch_exception_ptr(
                    [&]() {
                        hpx::optional<result_type> result;
                        auto body = [&](std::size_t, std::size_t) {
                            result.emplace(HPX_INVOKE(
                                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...));
                        };
                        run_region(body, 1);
                        return hpx::make_ready_future(HPX_MOVE(*result));
                    },
                    [&](std::exception_ptr&& ep) {
                        return hpx::make_exceptional_future<result_type>(
                            HPX_MOVE(ep));
                    });
            }
        }

        // A shared executor runs the other single tasks on the
        // parallel_executor of this executor as well.
        template <typename F, typename... Ts>
            requires(Shared)
        decltype(auto) async_execute(F&& f, Ts&&... ts) const
        {
            return embedded_parallel_executor().async_execute(
                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename Future, typename... Ts>
            requires(Shared)
        decltype(auto) then_execute(
            F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return embedded_parallel_executor().then_execute(HPX_FORWARD(F, f),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename... Ts>
            requires(Shared)
        void post(F&& f, Ts&&... ts) const
        {
            embedded_parallel_executor().post(
                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        // The executor of the task policy that to_task maps a policy with
        // this executor to: its parallel_executor. A task policy runs an
        // algorithm asynchronously, which the worker threads of this
        // executor can't do.
        hpx::execution::parallel_executor to_task() const
            requires(Shared)
        {
            return embedded_parallel_executor();
        }

        // The executor of the policy that to_non_par maps a policy with this
        // executor to: the one of its parallel_executor.
        decltype(auto) to_non_par() const
            requires(Shared)
        {
            return embedded_parallel_executor().to_non_par();
        }

        // A continuation runs its region once the predecessor is ready.
        template <typename F, typename S, typename Future, typename... Ts>
            requires(Shared && !std::is_integral_v<S>)
        decltype(auto) bulk_then_execute(
            F&& f, S const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return embedded_parallel_executor().bulk_then_execute(
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Future, predecessor),
                HPX_FORWARD(Ts, ts)...);
        }

        // The priority and the stacksize of the worker threads select the
        // shared instance, as the other parameters of the constructor do. A
        // suspending_fork_join_executor may have created its worker threads
        // already, so it doesn't support them.
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_priority_t,
            threads::thread_priority const priority) const
            requires(Shared)
        {
            auto exec = *this;
            exec.set_priority(priority);
            return exec;
        }

        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_stacksize_t,
            threads::thread_stacksize const stacksize) const
            requires(Shared)
        {
            auto exec = *this;
            exec.set_stacksize(stacksize);
            return exec;
        }

        // A hint applies to the parallel_executor: the worker threads have
        // fixed places. Its placement mode also applies to the regions, it
        // says how their indices are split into shares (see
        // region_placement).
        [[nodiscard]] basic_suspending_fork_join_executor query(
            experimental::with_hint_t,
            threads::thread_schedule_hint const hint) const
        {
            auto exec = *this;
            exec.set_hint(hint);
            return exec;
        }

        [[nodiscard]] threads::thread_schedule_hint query(
            experimental::get_hint_t tag) const
        {
            return tag(parallel_exec_);
        }

        // The parallel_executor that runs single tasks, continuations and the
        // regions that fall back, with the properties of this executor.
        [[nodiscard]] constexpr hpx::execution::parallel_executor const&
        embedded_parallel_executor() const noexcept
        {
            return parallel_exec_;
        }
        /// \endcond

    private:
        /// \cond NOINTERNAL
        // The configuration is kept in the parallel_executor (see
        // parallel_exec_). A shared executor holds no worker threads: its
        // configuration selects the shared instance (see shared_instance).
        void set_priority(threads::thread_priority const priority)
        {
            parallel_exec_ =
                experimental::with_priority(parallel_exec_, priority);
        }

        void set_stacksize(threads::thread_stacksize const stacksize)
        {
            parallel_exec_ =
                experimental::with_stacksize(parallel_exec_, stacksize);
        }

        // (the worker threads have fixed places, the regions use only the
        // placement mode of a hint, see run_region)
        void set_hint(threads::thread_schedule_hint const hint)
        {
            parallel_exec_ = experimental::with_hint(parallel_exec_, hint);
        }

        // The annotation is kept in the parallel_executor, it is used only
        // if HPX_HAVE_THREAD_DESCRIPTION is defined.
        void set_annotation([[maybe_unused]] char const* annotation)
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            parallel_exec_ =
                experimental::with_annotation(parallel_exec_, annotation);
#endif
        }

        [[nodiscard]] char const* annotation() const noexcept
        {
            return experimental::get_annotation(parallel_exec_);
        }

        // A shared executor can be sent to another locality (for instance as
        // the executor of a policy): its configuration selects a shared
        // instance there. It never holds worker threads.
        friend class hpx::serialization::access;

        template <typename Archive>
            requires(Shared)
        void serialize(Archive& ar, unsigned int const /* version */)
        {
            auto spin = static_cast<std::int64_t>(spin_duration_.count());
            ar & schedule_ & spin & parallel_exec_;
            spin_duration_ = std::chrono::nanoseconds(spin);
        }

        void copy_data_from(basic_suspending_fork_join_executor const& rhs)
        {
            if (auto data = rhs.data_for_copy())
            {
                shared_data_.assign(HPX_MOVE(data));
            }
            else
            {
                shared_data_.reset();
            }
        }

        // a copy that never creates the worker threads of the original
        enum class no_init_t : std::uint8_t
        {
            no_init
        };
        static constexpr no_init_t no_init = no_init_t::no_init;

        basic_suspending_fork_join_executor(
            basic_suspending_fork_join_executor const& rhs, no_init_t) noexcept
          : shared_data_(rhs.shared_data_)
          , spin_duration_(rhs.spin_duration_)
          , schedule_(rhs.schedule_)
          , parallel_exec_(rhs.parallel_exec_)
          , first_core_given_(rhs.first_core_given_)
        {
        }

        // The priority of the worker threads: bound if the priority is the
        // default one. Tasks with bound priority couldn't be stolen, the
        // worker threads have to stay on their cores.
        threads::thread_priority worker_priority() const noexcept
        {
            auto const priority = experimental::get_priority(parallel_exec_);
            return priority == threads::thread_priority::default_ ?
                threads::thread_priority::bound :
                priority;
        }

        threads::thread_stacksize worker_stacksize() const noexcept
        {
            return experimental::get_stacksize(parallel_exec_);
        }

        // the PU mask given to the constructor, if any
        hpx::threads::mask_type const* given_pu_mask() const noexcept
        {
            auto const* data = shared_data_.get();
            return data && data->has_pu_mask_ ? &data->pu_mask_ : nullptr;
        }

        // Created by the constructor that takes a PU mask, or on first use
        // (see data()), so that the executor can be constexpr default
        // constructed and destructed.
        mutable hpx::util::lazy_shared_ptr<shared_data> shared_data_;

        std::chrono::nanoseconds spin_duration_ = default_spin_duration;
        loop_schedule schedule_ = loop_schedule::dynamic;

        // The rest of the configuration: the priority and the stacksize of the
        // worker threads (see worker_priority), and the cores of the regions:
        // they run on processing_units_count(parallel_exec_) worker threads,
        // starting at slot get_first_core(parallel_exec_) (wrapping around) if
        // a first core was given (see first_core_given_), and otherwise on the
        // slots that hold the calling thread's slot. The slots are the PUs of
        // the mask, in the order of the pool's worker threads. A shared
        // executor runs single tasks, continuations and the regions its worker
        // threads can't run (see run_fallback_region) on this executor, and
        // maps a policy to a task policy with it.
        hpx::execution::parallel_executor parallel_exec_{
            threads::thread_priority::default_,
            threads::thread_stacksize::small_};

        // Whether the regions of a plain executor were given a first core
        // (with_first_core). Without one, a region starts at the slot of
        // the calling thread, so that it takes part wherever it runs. Never
        // set for a shared executor, which claims that slot first anyway
        // (and whose serialized configuration doesn't hold it).
        bool first_core_given_ = false;
    };

    /// A suspending_fork_join_executor: one user thread at a time (see
    /// shared_suspending_fork_join_executor in
    /// hpx/executors/shared_suspending_fork_join_executor.hpp for one that
    /// any number of threads can use).
    HPX_CXX_CORE_EXPORT using suspending_fork_join_executor =
        basic_suspending_fork_join_executor<false>;

    /// \cond NOINTERNAL
    template <bool Shared>
    struct is_one_way_executor<basic_suspending_fork_join_executor<Shared>>
      : std::true_type
    {
    };

    template <bool Shared>
    struct is_two_way_executor<basic_suspending_fork_join_executor<Shared>>
      : std::true_type
    {
    };

    // Only a shared executor has post(): a suspending_fork_join_executor
    // runs a single task synchronously (see async_execute), the
    // customization points emulate post() and then_execute() with that.
    template <bool Shared>
    struct is_never_blocking_one_way_executor<
        basic_suspending_fork_join_executor<Shared>>
      : std::bool_constant<Shared>
    {
    };

    template <bool Shared>
    struct is_bulk_one_way_executor<basic_suspending_fork_join_executor<Shared>>
      : std::true_type
    {
    };

    template <bool Shared>
    struct is_bulk_two_way_executor<basic_suspending_fork_join_executor<Shared>>
      : std::true_type
    {
    };
    /// \endcond
}    // namespace hpx::execution::experimental

#include <hpx/config/warnings_suffix.hpp>
