//  Copyright (c) 2026 TheHPXProject
//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/executors/detail/index_queue_dependent_state.hpp>
#include <hpx/executors/suspending_fork_join_executor.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace hpx::execution::experimental::detail {

    using shared_data = suspending_fork_join_shared_data;
    using loop_schedule = fork_join_executor::loop_schedule;

    namespace {

        // The number of spin rounds per nanosecond, measured once. A round
        // is one look at an atomic and one pause, as in the wait loops below.
        // The clock is read only here, never while spinning.
        double measure_spin_rounds_per_ns() noexcept
        {
            constexpr std::uint64_t rounds = 4096;
            std::atomic<std::uint64_t> word(0);

            double best = (std::numeric_limits<double>::max)();
            for (int repetition = 0; repetition != 5; ++repetition)
            {
                auto const start = std::chrono::steady_clock::now();
                for (std::uint64_t k = 0; k != rounds; ++k)
                {
                    if (word.load(std::memory_order_acquire) != 0)
                        break;
                    HPX_SMT_PAUSE;
                }
                auto const elapsed = std::chrono::duration<double, std::nano>(
                    std::chrono::steady_clock::now() - start)
                                         .count();
                best = (std::min) (best, elapsed);
            }
            return best > 0 ? static_cast<double>(rounds) / best : 1.0;
        }

        std::uint64_t spin_rounds_for(std::chrono::nanoseconds const duration)
        {
            if (duration.count() <= 0)
                return 0;

            static double const rounds_per_ns = measure_spin_rounds_per_ns();
            return static_cast<std::uint64_t>(std::llround(
                static_cast<double>(duration.count()) * rounds_per_ns));
        }

        // the bit of a slot in its word of free_masks_
        constexpr std::uint64_t slot_bit(std::size_t const slot) noexcept
        {
            return std::uint64_t(1)
                << (slot % suspending_fork_join_shared_data::slots_per_mask);
        }

        // The calling thread takes the priority of the worker threads while
        // it takes part in a region as one of them (see run_claimed_region),
        // and its own priority again after: with bound priority (the
        // worker threads' with the default priority) it can't be stolen,
        // and it is resumed on its own worker if it suspends meanwhile.
        class worker_priority_scope
        {
        public:
            explicit worker_priority_scope(
                threads::thread_priority const priority) noexcept
              : self_(threads::get_self_id_data())
            {
                if (self_ != nullptr)
                {
                    own_ = self_->get_priority();
                    if (own_ != priority)
                    {
                        self_->set_priority(priority);
                    }
                    else
                    {
                        self_ = nullptr;
                    }
                }
            }

            worker_priority_scope(worker_priority_scope const&) = delete;
            worker_priority_scope(worker_priority_scope&&) = delete;
            worker_priority_scope& operator=(
                worker_priority_scope const&) = delete;
            worker_priority_scope& operator=(worker_priority_scope&&) = delete;

            ~worker_priority_scope()
            {
                if (self_ != nullptr)
                {
                    self_->set_priority(own_);
                }
            }

        private:
            threads::thread_data* self_;
            threads::thread_priority own_ = threads::thread_priority::default_;
        };

        hpx::threads::mask_type full_pu_mask(
            threads::thread_pool_base const* pool)
        {
            auto const& rp = hpx::resource::get_partitioner();

            hpx::threads::mask_type mask = hpx::threads::mask_type();
            hpx::threads::resize(mask, hpx::threads::hardware_concurrency());

            std::size_t const offset = pool->get_thread_offset();
            std::size_t const count = pool->get_os_thread_count();
            for (std::size_t i = 0; i != count; ++i)
            {
                hpx::threads::set(mask, rp.get_pu_num(offset + i));
            }
            return mask;
        }
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    hpx::threads::mask_type suspending_fork_join_default_pu_mask()
    {
        return full_pu_mask(threads::detail::get_self_or_default_pool());
    }

    bool suspending_fork_join_caller_on(
        hpx::threads::mask_cref_type mask) noexcept
    {
        if (threads::get_self_id_data() == nullptr)
        {
            return false;
        }
        std::size_t const worker = hpx::get_worker_thread_num();
        if (worker == static_cast<std::size_t>(-1))
        {
            return false;
        }
        return hpx::threads::test(
            mask, hpx::resource::get_partitioner().get_pu_num(worker));
    }

    ///////////////////////////////////////////////////////////////////////////
    suspending_fork_join_shared_data::suspending_fork_join_shared_data(
        threads::thread_priority const priority,
        threads::thread_stacksize const stacksize, loop_schedule const sched,
        std::chrono::nanoseconds const spin_duration,
        hpx::threads::mask_type const* pu_mask)
      : priority_(priority)
      , stacksize_(stacksize)
      , schedule_(sched)
      , spin_duration_(spin_duration)
      , pu_mask_(pu_mask ? *pu_mask : hpx::threads::mask_type())
      , has_pu_mask_(pu_mask != nullptr)
    {
    }

    bool suspending_fork_join_shared_data::start(char const* annotation)
    {
        std::exception_ptr error;
        {
            std::lock_guard<std::mutex> l(start_mtx_);
            if (started_.load(std::memory_order_relaxed))
            {
                return false;
            }

            if (stacksize_ == threads::thread_stacksize::nostack)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "suspending_fork_join_shared_data::start",
                    "the worker threads of a suspending_fork_join_executor "
                    "suspend, they can't be stackless");
            }

            pool_ = threads::detail::get_self_or_default_pool();
            spin_rounds_ = spin_rounds_for(spin_duration_);
            if (!has_pu_mask_)
            {
                pu_mask_ = full_pu_mask(pool_);
            }

            try
            {
                init_threads(annotation);
            }
            catch (...)
            {
                // Nothing was created: a later call may try again.
                if (!slots_)
                {
                    throw;
                }

                // Some worker threads were created: they use the slots, so
                // the data is never started again (which would replace them).
                // No region may start on them: stopped_ is set before
                // started_ is published, and the threads are stopped below.
                error = std::current_exception();
                stopped_.store(true, std::memory_order_relaxed);
            }
            started_.store(true, std::memory_order_release);
        }

        // Stop the worker threads that were created, without holding the
        // lock: they have to run to exit. Using the data afterwards throws
        // invalid_status.
        if (error)
        {
            drain_workers();
            std::rethrow_exception(HPX_MOVE(error));
        }
        return true;
    }

    void suspending_fork_join_shared_data::init_threads(char const* annotation)
    {
        auto const& rp = hpx::resource::get_partitioner();

        // The slots are the PUs of the pool that are in the PU mask, in the
        // order of the pool's worker threads.
        std::size_t const offset = pool_->get_thread_offset();
        std::size_t const count = pool_->get_os_thread_count();

        std::vector<std::size_t> slot_workers;
        slot_workers.reserve(count);
        for (std::size_t i = 0; i != count; ++i)
        {
            if (hpx::threads::test(pu_mask_, rp.get_pu_num(offset + i)))
            {
                slot_workers.push_back(i);
            }
        }

        num_threads_ = slot_workers.size();
        if (num_threads_ == 0 || num_threads_ != hpx::threads::count(pu_mask_))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "suspending_fork_join_shared_data::init_threads",
                "the PU mask has to name PUs of the pool only, PU mask: {}, "
                "PUs of the pool in the mask: {}",
                pu_mask_, num_threads_);
        }

        // each worker thread is bound to the worker of its slot through a
        // schedule hint, which holds a signed 16 bit worker index
        if (slot_workers.back() >
            static_cast<std::size_t>(
                (std::numeric_limits<std::int16_t>::max)()))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "suspending_fork_join_shared_data::init_threads",
                "the worker threads of a suspending_fork_join_executor are "
                "bound through schedule hints, which can't name the pool's "
                "worker {}",
                slot_workers.back());
        }

        // The worker threads of the pool whose PUs are in the mask, by
        // their slots; the calling thread of a region runs the share of its
        // slot in place of its worker thread.
        worker_slots_.assign(count, no_slot);
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            worker_slots_[slot_workers[slot]] =
                static_cast<std::uint32_t>(slot);
        }

        std::vector<std::size_t> slot_pus(num_threads_);
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            slot_pus[slot] = rp.get_pu_num(offset + slot_workers[slot]);
        }
        init_domains(slot_pus);

        if (schedule_ == loop_schedule::dynamic && num_threads_ > 1)
        {
            queues_.resize(num_threads_);
        }

        // Create a worker thread for every slot, on the worker of its slot,
        // with the priority it keeps (priority_: bound with the default
        // priority, so that it stays on its core).
        // free_masks_ first: slots_ stays null (no worker thread to stop)
        // until both exist
        num_masks_ = (num_threads_ + slots_per_mask - 1) / slots_per_mask;
        free_masks_ = std::make_unique<
            hpx::util::cache_aligned_data<std::atomic<std::uint64_t>>[]>(
            num_masks_);
        slots_ = std::make_unique<hpx::util::cache_aligned_data<slot_state>[]>(
            num_threads_);
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            free_masks_[slot / slots_per_mask].data_.fetch_or(
                slot_bit(slot), std::memory_order_relaxed);
        }
        alive_.store(num_threads_, std::memory_order_relaxed);
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            try
            {
                std::size_t const worker = slot_workers[slot];
                threads::thread_init_data data(
                    threads::make_thread_function_nullary(
                        [this, slot]() noexcept { worker_main(slot); }),
                    threads::thread_description(
                        hpx::util::format("{}: thread ({})",
                            annotation ? annotation :
                                         "suspending_fork_join_executor",
                            rp.get_pu_num(offset + worker))),
                    priority_,
                    threads::thread_schedule_hint(
                        static_cast<std::int16_t>(worker)),
                    stacksize_, threads::thread_schedule_state::pending, false,
                    pool_->get_scheduler());

                threads::register_work(data, pool_);
            }
            catch (...)
            {
                // The slots from this one on have no worker thread: no
                // region may claim them, and stop_workers doesn't wait for
                // them.
                for (std::size_t empty = slot; empty != num_threads_; ++empty)
                {
                    slots_[empty].data_.word.store(
                        stop_word, std::memory_order_relaxed);
                    free_masks_[empty / slots_per_mask].data_.fetch_and(
                        ~slot_bit(empty), std::memory_order_relaxed);
                }
                alive_.fetch_sub(
                    num_threads_ - slot, std::memory_order_release);
                throw;
            }
        }
    }

    suspending_fork_join_shared_data::~suspending_fork_join_shared_data()
    {
        stop_workers();
    }

    namespace {

        // Wait while pred() returns true, for something the calling thread
        // must not leave before (another thread uses memory it owns). The
        // thread that has to make progress may have a lower priority than
        // this thread and run on the same core: yield_while suspends this
        // thread after a few rounds, which lets it run. If this thread is
        // aborted while it is suspended (at shutdown), it still has to wait,
        // by yielding only. An error other than an aborted suspension (a
        // detected deadlock) can't be passed on.
        template <typename Pred>
        void wait_to_completion(Pred const& pred, char const* name) noexcept
        {
            try
            {
                hpx::util::yield_while(pred, name);
            }
            catch (hpx::exception const& e)
            {
                if (e.get_error() != hpx::error::yield_aborted)
                {
                    std::terminate();
                }
                hpx::util::yield_while<true>(pred, name);
            }
        }
    }    // namespace

    void suspending_fork_join_shared_data::stop_workers() noexcept
    {
        if (!stopped_.exchange(true, std::memory_order_acq_rel))
        {
            drain_workers();
        }
    }

    // Let the running regions finish and stop the worker threads, once
    // stopped_ was set (by the caller).
    void suspending_fork_join_shared_data::drain_workers() noexcept
    {
        if (!slots_)
        {
            return;
        }

        // Let the running regions finish, and keep new ones from starting:
        // claim each slot that has a worker thread once it is free (a slot
        // without one has the stop word already, see init_threads, and is
        // never free).
        for (std::size_t w = 0; w != num_masks_; ++w)
        {
            std::uint64_t own = 0;
            std::size_t const end =
                (std::min) ((w + 1) * slots_per_mask, num_threads_);
            for (std::size_t slot = w * slots_per_mask; slot != end; ++slot)
            {
                if (slots_[slot].data_.word.load(std::memory_order_relaxed) !=
                    stop_word)
                {
                    own |= slot_bit(slot);
                }
            }

            std::atomic<std::uint64_t>& mask = free_masks_[w].data_;
            hpx::util::yield_while(
                [&] {
                    std::uint64_t current =
                        mask.load(std::memory_order_relaxed);
                    return (current & own) != own ||
                        !mask.compare_exchange_strong(
                            current, current & ~own, std::memory_order_acq_rel);
                },
                "suspending_fork_join_executor::stop_workers");
        }

        // The worker threads may be suspended: give them the stop word and
        // wake them, they see it and exit.
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            std::atomic<offer_word>& word = slots_[slot].data_.word;
            if (word.load(std::memory_order_relaxed) != stop_word)
            {
                word.store(stop_word, std::memory_order_seq_cst);
                wake(static_cast<std::uint32_t>(slot));
            }
        }

        // A worker thread leaves its last notification before it exits, so
        // the members it uses have to stay alive until it did. Its exit is
        // only a short time after it saw the stop request.
        wait_to_completion(
            [&] { return alive_.load(std::memory_order_acquire) != 0; },
            "suspending_fork_join_executor::stop_workers");
    }

    ///////////////////////////////////////////////////////////////////////////
    // The shared data of all executors whose worker threads may still run.
    // A single pre-shutdown function of the runtime (see
    // hpx::register_pre_shutdown_function) stops them all.
    struct suspending_fork_join_shared_data::shutdown_registry
    {
        // a shared instance, see shared_suspending_fork_join_executor
        struct shared_entry
        {
            threads::thread_pool_base* pool;
            threads::thread_priority priority;
            threads::thread_stacksize stacksize;
            loop_schedule schedule;
            std::chrono::nanoseconds spin_duration;
            std::shared_ptr<shared_data> data;
        };

        std::mutex mtx;
        std::vector<std::weak_ptr<shared_data>> entries;
        std::vector<shared_entry> shared;
        bool registered = false;

        static shutdown_registry& get()
        {
            static shutdown_registry registry;
            return registry;
        }

        // register data, with mtx locked
        void add(std::weak_ptr<shared_data> data)
        {
            std::erase_if(entries, [](std::weak_ptr<shared_data> const& entry) {
                return entry.expired();
            });
            entries.push_back(HPX_MOVE(data));

            if (!registered)
            {
                // throws if it is too late to register a pre-shutdown
                // function
                registered = threads::detail::register_pre_shutdown(
                    &shutdown_registry::stop_all);
            }
        }

        static void stop_all() noexcept
        {
            std::vector<std::weak_ptr<shared_data>> stopping;

            // released after the worker threads were stopped
            std::vector<shared_entry> shared_stopping;
            {
                auto& registry = get();
                std::lock_guard<std::mutex> l(registry.mtx);
                stopping.swap(registry.entries);
                shared_stopping.swap(registry.shared);

                // a later runtime needs its own registration
                registry.registered = false;
            }

            for (auto const& entry : stopping)
            {
                if (auto const data = entry.lock())
                {
                    data->stop_workers();
                }
            }
        }
    };

    void suspending_fork_join_shared_data::stop_on_shutdown(
        std::weak_ptr<shared_data> data)
    {
        auto& registry = shutdown_registry::get();
        std::lock_guard<std::mutex> l(registry.mtx);
        registry.add(HPX_MOVE(data));
    }

    std::shared_ptr<suspending_fork_join_shared_data>
    suspending_fork_join_shared_instance(
        threads::thread_priority const priority,
        threads::thread_stacksize const stacksize, loop_schedule const schedule,
        std::chrono::nanoseconds const spin_duration,
        char const* annotation) noexcept
    {
        if (threads::get_self_id_data() == nullptr)
        {
            return {};
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() -> std::shared_ptr<shared_data> {
                auto* pool = threads::detail::get_self_or_default_pool();

                auto& registry = shared_data::shutdown_registry::get();
                std::lock_guard<std::mutex> l(registry.mtx);
                for (auto const& entry : registry.shared)
                {
                    if (entry.pool == pool && entry.priority == priority &&
                        entry.stacksize == stacksize &&
                        entry.schedule == schedule &&
                        entry.spin_duration == spin_duration)
                    {
                        return entry.data;
                    }
                }

                // The first use creates the instance. The lock keeps others
                // from creating one at the same time.
                auto data = std::make_shared<shared_data>(
                    priority, stacksize, schedule, spin_duration, nullptr);
                data->start(annotation);
                registry.add(data);
                registry.shared.push_back(
                    {pool, priority, stacksize, schedule, spin_duration, data});
                return data;
            },
            [](std::exception_ptr&&) -> std::shared_ptr<shared_data> {
                return {};
            });
    }

    ///////////////////////////////////////////////////////////////////////////
    std::uint32_t suspending_fork_join_shared_data::caller_slot() const noexcept
    {
        if (threads::get_self_id_data() == nullptr ||
            hpx::get_thread_pool_num() != pool_->get_pool_index())
        {
            return no_slot;
        }
        std::size_t const worker = hpx::get_local_worker_thread_num();
        return worker < worker_slots_.size() ? worker_slots_[worker] : no_slot;
    }

    namespace {

        // the bits of a set of slots, one word per word of free_masks_
        using slot_bits = hpx::detail::small_vector<std::uint64_t, 4>;

        // the bits of the slots [lo, hi) that lie in the word starting at
        // slot base
        constexpr std::uint64_t span_bits(std::size_t const base,
            std::size_t const lo, std::size_t const hi) noexcept
        {
            std::size_t const from = lo > base ? lo - base : 0;
            std::size_t const to = hi - base < 64 ? hi - base : 64;
            if (hi <= base || from >= to)
            {
                return 0;
            }
            std::uint64_t const below_to =
                to == 64 ? ~std::uint64_t(0) : (std::uint64_t(1) << to) - 1;
            return below_to & ~((std::uint64_t(1) << from) - 1);
        }
    }    // namespace

    std::uint64_t suspending_fork_join_shared_data::range_bits(
        std::size_t const w, std::size_t const start,
        std::size_t const count) const noexcept
    {
        static_assert(slots_per_mask == 64);
        std::size_t const base = w * slots_per_mask;
        std::size_t const end = start + count;
        if (end <= num_threads_)
        {
            return span_bits(base, start, end);
        }
        return span_bits(base, start, num_threads_) |
            span_bits(base, 0, end - num_threads_);
    }

    namespace {

        // Without the domains of the slots (see region_start): the first of
        // the count slots of the block of bit_ceil(count) slots, aligned to
        // its size, that holds the caller's slot, moved inside that block
        // as little as needed to hold it, and not past the last slot.
        constexpr std::size_t aligned_start(std::size_t const caller,
            std::size_t const count, std::size_t const num_slots) noexcept
        {
            if (count == 0 || count >= num_slots)
            {
                return 0;
            }
            std::size_t const block = std::bit_ceil(count);
            std::size_t start = caller - caller % block;
            if (caller - start >= count)
            {
                start = caller + 1 - count;
            }
            return (std::min) (start, num_slots - count);
        }

        static_assert(aligned_start(62, 4, 128) == 60);
        static_assert(aligned_start(63, 2, 128) == 62);
        static_assert(aligned_start(54, 64, 128) == 0);
        static_assert(aligned_start(70, 64, 128) == 64);
        static_assert(aligned_start(14, 6, 128) == 9);
        static_assert(aligned_start(35, 16, 40) == 24);
        static_assert(aligned_start(5, 40, 40) == 0);
    }    // namespace

    // A region that starts at the calling thread's slot spans more caches
    // and sockets than one from slot 0 where the caller's slot is not at
    // the start of a domain, and runs slower (2 or 4 slots across two L3s up
    // to 3.6 times on kamand); a region from slot 0 leaves the caller out if
    // its slot is further on. So a region holds the caller's slot and spans
    // the fewest domains it can.
    void suspending_fork_join_shared_data::init_domains(
        std::vector<std::size_t> const& slot_pus)
    {
        auto const& topo = hpx::threads::get_topology();
        std::size_t const n = slot_pus.size();

        std::vector<std::vector<std::size_t>> levels;
        std::vector<std::size_t> ids(n);
        for (std::size_t slot = 0; slot != n; ++slot)
        {
            ids[slot] = topo.get_socket_number(slot_pus[slot]);
        }
        levels.push_back(ids);
        for (std::size_t slot = 0; slot != n; ++slot)
        {
            ids[slot] = topo.get_numa_node_number(slot_pus[slot]);
        }
        levels.push_back(ids);
        numa_nodes_ = ids;
        for (int level = hpx::threads::topology::max_cache_level; level >= 2;
            --level)
        {
            for (std::size_t slot = 0; slot != n; ++slot)
            {
                std::size_t const cache =
                    topo.get_cache_number(slot_pus[slot], level);
                // a PU without a cache of the level shares none
                ids[slot] = cache != hpx::threads::topology::no_cache ?
                    cache :
                    hpx::threads::topology::no_cache - 1 - slot;
            }
            levels.push_back(ids);
        }
        domains_.init(HPX_MOVE(levels), n);
    }

    void slot_domains::init(
        std::vector<std::vector<std::size_t>> levels, std::size_t const n)
    {
        n_ = n;

        // the levels with more than one domain but fewer than the slots,
        // with their number of domains, coarsest first
        std::vector<std::pair<std::size_t, std::vector<std::size_t>>> kept;
        for (std::vector<std::size_t>& ids : levels)
        {
            std::vector<std::size_t> distinct = ids;
            std::sort(distinct.begin(), distinct.end());
            std::size_t const domains = static_cast<std::size_t>(
                std::unique(distinct.begin(), distinct.end()) -
                distinct.begin());
            if (domains > 1 && domains < n)
            {
                kept.emplace_back(domains, HPX_MOVE(ids));
            }
        }
        std::stable_sort(kept.begin(), kept.end(),
            [](auto const& a, auto const& b) { return a.first < b.first; });
        if (kept.size() > max_levels)
        {
            kept.resize(max_levels);
        }

        num_levels_ = kept.size();
        coarsest_.clear();
        if (num_levels_ != 0)
        {
            coarsest_ = kept.front().second;
        }
        contiguous_.assign(num_levels_, 0);
        all_contiguous_ = true;
        per_slot_.assign(num_levels_ * n, 0);
        next_slot_.assign(num_levels_ * n, no_next);
        next_boundary_.assign(n + 2, static_cast<std::uint32_t>(n));
        next_boundary_[n + 1] = static_cast<std::uint32_t>(n + 1);
        std::vector<bool> boundary(n, false);
        if (n != 0)
        {
            boundary[0] = true;
        }
        for (std::size_t l = 0; l != num_levels_; ++l)
        {
            auto const& [domains, id] = kept[l];
            std::uint32_t* const slots = &per_slot_[l * n];

            // its domains are next to each other in slot order if the
            // domain changes once less often than there are domains
            std::size_t runs = n != 0 ? 1 : 0;
            for (std::size_t slot = 1; slot < n; ++slot)
            {
                if (id[slot] != id[slot - 1])
                {
                    ++runs;
                    // a region that starts or ends here may span fewer
                    // domains (see region_start), on any level
                    boundary[slot] = true;
                }
            }
            contiguous_[l] = runs == domains ? 1 : 0;
            all_contiguous_ = all_contiguous_ && contiguous_[l] != 0;

            if (contiguous_[l])
            {
                for (std::size_t slot = 1; slot < n; ++slot)
                {
                    slots[slot] =
                        slots[slot - 1] + (id[slot] != id[slot - 1] ? 1 : 0);
                }
            }
            else
            {
                std::uint32_t* const next = &next_slot_[l * n];
                std::map<std::size_t, std::uint32_t> last;
                for (std::size_t slot = 0; slot != n; ++slot)
                {
                    auto const it = last.find(id[slot]);
                    slots[slot] = it != last.end() ? it->second : no_previous;
                    if (it != last.end())
                    {
                        next[it->second] = static_cast<std::uint32_t>(slot);
                    }
                    last[id[slot]] = static_cast<std::uint32_t>(slot);
                }
            }
        }
        for (std::size_t slot = n; slot-- != 0;)
        {
            next_boundary_[slot] = boundary[slot] ?
                static_cast<std::uint32_t>(slot) :
                next_boundary_[slot + 1];
        }
    }

    std::size_t slot_domains::domains(std::size_t const level,
        std::size_t const start, std::size_t const count) const noexcept
    {
        if (count == 0)
        {
            return 0;
        }
        std::uint32_t const* const slots = &per_slot_[level * n_];
        if (contiguous_[level])
        {
            return 1 + slots[start + count - 1] - slots[start];
        }

        // the slots whose domain doesn't occur earlier in the region
        std::size_t result = 0;
        for (std::size_t slot = start; slot != start + count; ++slot)
        {
            if (slots[slot] == no_previous || slots[slot] < start)
            {
                ++result;
            }
        }
        return result;
    }

    // The domains a region spans don't grow, on any level, if its start
    // moves one slot down where no level's domain changes at its start, or
    // one slot up where none changes after its end: the slot it takes in
    // is of a domain it already spans. So the fewest are spanned by a
    // region that starts or ends at a change of domain of some level, or by
    // one of the extremes.
    std::size_t slot_domains::region_start(
        std::size_t const caller, std::size_t const count) const noexcept
    {
        std::size_t const n = n_;
        if (count == 0 || count >= n)
        {
            return 0;
        }
        if (num_levels_ == 0)
        {
            return aligned_start(caller, count, n);
        }

        // the starts whose regions hold the caller's slot and don't wrap
        std::size_t const lo = caller + 1 >= count ? caller + 1 - count : 0;
        std::size_t const hi = (std::min) (caller, n - count);

        // Where the slot order comes back to a domain on some level, a
        // region at a change of domain may span as many domains as any
        // other: every start is considered, the first that spans the fewest
        // taken. The domains of each level are carried from one start to
        // the next (the slot that leaves and the one that comes in), so the
        // cost grows with the slots of the region, not their square.
        if (!all_contiguous_)
        {
            std::array<std::size_t, max_levels> current{};
            std::array<std::size_t, max_levels> fewest{};
            for (std::size_t l = 0; l != num_levels_; ++l)
            {
                current[l] = domains(l, lo, count);
            }
            fewest = current;
            std::size_t best = lo;
            for (std::size_t start = lo; start != hi; ++start)
            {
                std::size_t const in = start + count;
                for (std::size_t l = 0; l != num_levels_; ++l)
                {
                    if (contiguous_[l])
                    {
                        current[l] = domains(l, start + 1, count);
                        continue;
                    }
                    std::uint32_t const* const prev = &per_slot_[l * n];
                    std::uint32_t const* const next = &next_slot_[l * n];
                    // the slot that leaves was the first of its domain; the
                    // next one of that domain, if in the region, is now
                    --current[l];
                    if (next[start] != no_next && next[start] < in)
                    {
                        ++current[l];
                    }
                    // the slot that comes in is the first of its domain
                    // unless an earlier one is in the region
                    if (prev[in] == no_previous || prev[in] <= start)
                    {
                        ++current[l];
                    }
                }
                if (std::lexicographical_compare(current.begin(),
                        current.begin() + num_levels_, fewest.begin(),
                        fewest.begin() + num_levels_))
                {
                    fewest = current;
                    best = start + 1;
                }
            }
            return best;
        }

        // whether the region from a spans fewer domains than the one from
        // b, level by level from the coarsest
        auto const fewer = [&](std::size_t const a, std::size_t const b) {
            for (std::size_t l = 0; l != num_levels_; ++l)
            {
                std::size_t const da = domains(l, a, count);
                std::size_t const db = domains(l, b, count);
                if (da != db)
                {
                    return da < db;
                }
            }
            return false;
        };

        std::size_t best = lo;
        auto const consider = [&](std::size_t const start) {
            if (fewer(start, best))
            {
                best = start;
            }
        };
        for (std::size_t b = next_boundary_[lo]; b <= hi;
            b = next_boundary_[b + 1])
        {
            consider(b);
        }
        for (std::size_t b = next_boundary_[lo + count]; b <= hi + count;
            b = next_boundary_[b + 1])
        {
            consider(b - count);
        }
        consider(hi);
        return best;
    }

    bool suspending_fork_join_shared_data::claim_range(region& r,
        std::size_t const start, std::size_t const count,
        std::uint32_t const caller) noexcept
    {
        // the slots of the region are computed from its first one (see
        // region::slot), no list is kept; the bits of each word too, so
        // nothing is allocated
        HPX_ASSERT(start < num_threads_ && count <= num_threads_);

        // On multiword pools, another claim must not observe provisional
        // reservations. A release can only make more slots available.
        auto const claim_words = [&]() noexcept {
            for (std::size_t w = 0; w != num_masks_; ++w)
            {
                std::uint64_t const bits = range_bits(w, start, count);
                if (bits == 0)
                {
                    continue;
                }

                std::atomic<std::uint64_t>& mask = free_masks_[w].data_;
                std::uint64_t current = mask.load(std::memory_order_relaxed);
                do
                {
                    if ((current & bits) != bits)
                    {
                        // give back what was claimed already
                        for (std::size_t claimed = 0; claimed != w; ++claimed)
                        {
                            std::uint64_t const back =
                                range_bits(claimed, start, count);
                            if (back != 0)
                            {
                                free_masks_[claimed].data_.fetch_or(
                                    back, std::memory_order_release);
                            }
                        }
                        return false;
                    }
                } while (!mask.compare_exchange_weak(current, current & ~bits,
                    std::memory_order_acq_rel, std::memory_order_relaxed));
            }
            return true;
        };

        {
            std::unique_lock lock(slot_claim_mtx_, std::defer_lock);
            if (num_masks_ > 1)
                lock.lock();
            if (!claim_words())
            {
                return false;
            }
        }

        r.num_shares = count;
        r.first_slot = static_cast<std::uint32_t>(start);
        r.num_slots = static_cast<std::uint32_t>(num_threads_);
        if (caller != no_slot)
        {
            std::size_t const share = caller >= start ?
                caller - start :
                caller + num_threads_ - start;
            if (share < count)
            {
                r.caller_share = share;
            }
        }
        return true;
    }

    bool suspending_fork_join_shared_data::claim_any(region& r,
        std::size_t const start, std::size_t const count,
        std::uint32_t const caller)
    {
        // allocates (above 256 slots) before anything is claimed; r.slots
        // was reserved by the caller
        slot_bits bits;
        bits.resize(num_masks_, 0);
        std::size_t claimed = 0;

        // claim up to count - claimed of the free slots in allowed of
        // word w
        auto const take = [&](std::size_t const w,
                              std::uint64_t const allowed) {
            std::atomic<std::uint64_t>& mask = free_masks_[w].data_;
            std::uint64_t current = mask.load(std::memory_order_relaxed);
            std::uint64_t taken = 0;
            do
            {
                std::uint64_t available = current & allowed;
                taken = 0;
                for (std::size_t k = claimed; available != 0 && k != count; ++k)
                {
                    std::uint64_t const lowest = available & (~available + 1);
                    taken |= lowest;
                    available ^= lowest;
                }
                if (taken == 0)
                {
                    return;
                }
            } while (!mask.compare_exchange_weak(current, current & ~taken,
                std::memory_order_acq_rel, std::memory_order_relaxed));
            bits[w] |= taken;
            claimed += static_cast<std::size_t>(std::popcount(taken));
        };

        std::unique_lock lock(slot_claim_mtx_, std::defer_lock);
        if (num_masks_ > 1)
            lock.lock();

        // the slot of the calling thread first
        std::size_t caller_word = static_cast<std::size_t>(-1);
        std::uint64_t caller_bit = 0;
        if (caller != no_slot)
        {
            caller_word = caller / slots_per_mask;
            caller_bit = slot_bit(caller);
            take(caller_word, caller_bit);
        }
        bool const caller_claimed = claimed != 0;

        // then the others, from slot start on: the part of its word from
        // it on, the other words, and the part of its word before it
        std::size_t const start_word = start / slots_per_mask;
        std::uint64_t const before_start = slot_bit(start) - 1;
        auto const visit = [&](auto&& f) {
            f(start_word, ~before_start);
            for (std::size_t k = 1; k != num_masks_; ++k)
            {
                f((start_word + k) % num_masks_, ~std::uint64_t(0));
            }
            f(start_word, before_start);
        };
        visit([&](std::size_t const w, std::uint64_t const allowed) {
            if (claimed != count)
            {
                take(w, w == caller_word ? allowed & ~caller_bit : allowed);
            }
        });

        if (claimed != count)
        {
            for (std::size_t w = 0; w != num_masks_; ++w)
            {
                if (bits[w] != 0)
                {
                    free_masks_[w].data_.fetch_or(
                        bits[w], std::memory_order_release);
                }
            }
            return false;
        }

        if (lock.owns_lock())
            lock.unlock();

        // the slots in the same order, the calling thread's in its place:
        // the shares of a dynamic region take the items of the next shares
        // after their own (see take_chunks), so neighbouring shares are best
        // on neighbouring slots, as those of claim_range are
        if (caller_claimed)
        {
            r.slots.push_back(caller);
        }
        visit([&](std::size_t const w, std::uint64_t const allowed) {
            std::uint64_t own =
                bits[w] & (w == caller_word ? allowed & ~caller_bit : allowed);
            while (own != 0)
            {
                auto const bit =
                    static_cast<std::size_t>(std::countr_zero(own));
                r.slots.push_back(
                    static_cast<std::uint32_t>(w * slots_per_mask + bit));
                own &= own - 1;
            }
        });
        if (caller_claimed)
        {
            // the others are listed in the order from slot start on
            auto const rank = [&](std::uint32_t const slot) {
                return slot >= start ? slot - start :
                                       slot + num_threads_ - start;
            };
            std::size_t const caller_rank = rank(caller);
            auto const first = r.slots.begin();
            auto const place = std::partition_point(
                first + 1, r.slots.end(), [&](std::uint32_t const slot) {
                    return rank(slot) < caller_rank;
                });
            std::rotate(first, first + 1, place);
            r.caller_share = static_cast<std::size_t>(place - first) - 1;
        }
        r.num_shares = r.slots.size();

        // consecutive slots (cyclically, as region_start gives them when
        // they are free) become a range, as claim_range's: the shares find
        // their slots from first_slot and num_slots, on the region's line
        // they read anyway, instead of all reading the list the calling
        // thread just wrote
        if (std::adjacent_find(r.slots.begin(), r.slots.end(),
                [n = num_threads_](
                    std::uint32_t const a, std::uint32_t const b) {
                    return b != (a + 1 == n ? 0 : a + 1);
                }) == r.slots.end())
        {
            r.first_slot = r.slots[0];
            r.num_slots = static_cast<std::uint32_t>(num_threads_);
            r.slots.clear();
        }
        return true;
    }

    // Free the slots of a region, with one atomic change per word of
    // free_masks_.
    void suspending_fork_join_shared_data::release(region const& r) noexcept
    {
        // nothing is allocated here: the bits of a range are computed per
        // word, those of a list are collected while its slots stay in one
        // word (claim_any lists them word by word from its start on)
        if (r.slots.empty())
        {
            for (std::size_t w = 0; w != num_masks_; ++w)
            {
                std::uint64_t const bits =
                    range_bits(w, r.first_slot, r.num_shares);
                if (bits != 0)
                {
                    free_masks_[w].data_.fetch_or(
                        bits, std::memory_order_release);
                }
            }
            return;
        }

        std::size_t word = r.slots[0] / slots_per_mask;
        std::uint64_t bits = 0;
        for (std::uint32_t const slot : r.slots)
        {
            if (slot / slots_per_mask != word)
            {
                free_masks_[word].data_.fetch_or(
                    bits, std::memory_order_release);
                word = slot / slots_per_mask;
                bits = 0;
            }
            bits |= slot_bit(slot);
        }
        free_masks_[word].data_.fetch_or(bits, std::memory_order_release);
    }

    std::uint32_t suspending_fork_join_shared_data::worker_slot(
        region const& r, std::size_t const place) noexcept
    {
        // skip the share of the calling thread
        return r.slot(r.caller_share <= place ? place + 1 : place);
    }

    std::size_t suspending_fork_join_shared_data::worker_place(
        region const& r, std::size_t const share) noexcept
    {
        return r.caller_share < share ? share - 1 : share;
    }

    // Wake the worker thread of a slot, if it is suspended. This pairs with
    // wait_for_word: the waking thread has changed the word (see
    // offer_workers and stop_workers), so either the worker thread sees the
    // change, or this sees it parked.
    void suspending_fork_join_shared_data::wake(
        std::uint32_t const slot) noexcept
    {
        slot_state& s = slots_[slot].data_;
        if (s.parked.load(std::memory_order_seq_cst))
        {
            std::unique_lock<hpx::spinlock> l(s.mtx);
            s.cv.notify_all(HPX_MOVE(l));
        }
    }

    // The region is offered to its worker threads, and they are woken, in a
    // tree of width k (wake_tree_width): the calling thread offers it to the
    // first k of them (in the order of their shares) and wakes them, and the
    // i-th one does the same for those at k (i + 1) to k (i + 2) - 1 as soon
    // as it takes part in the region. All of them get the region after a
    // number of steps that is logarithmic in their number, and no thread
    // writes more than k slots: writing the slot of a worker thread that
    // spins waits for its cache line, so writing all of them from the
    // calling thread would take as long as the steps of the tree. The worker
    // threads of other slots are not woken.
    //
    // The offers are release stores. The fence orders them before the loads
    // of parked: a worker thread that suspended without seeing its offer
    // (its store of parked and its load of the word are sequentially
    // consistent) precedes the fence in the single total order, so the load
    // of parked after the fence sees it parked.
    void suspending_fork_join_shared_data::offer_workers(
        region const& r, std::size_t const first) noexcept
    {
        // A dynamic offer can be declined and revoked (see worker_main),
        // except those of the calling thread if it doesn't take part: it
        // takes no items, so it doesn't know when they are all taken.
        bool const revocable = r.dynamic &&
            (first != 0 || r.caller_share != static_cast<std::size_t>(-1));
        auto const word =
            reinterpret_cast<offer_word>(&r) | (revocable ? dynamic_tag : 0);
        std::size_t const workers = r.workers();
        std::size_t const last = (std::min) (first + wake_tree_width, workers);
        for (std::size_t place = first; place < last; ++place)
        {
            // skip the share of the calling thread
            std::size_t const share =
                r.caller_share <= place ? place + 1 : place;
            slot_state& s = slots_[r.slot(share)].data_;
            s.share.store(
                static_cast<std::uint32_t>(share), std::memory_order_relaxed);

            // its own share and its child subtrees (see finish_subtree)
            std::size_t const children_first = wake_tree_width * (place + 1);
            std::size_t const children = children_first < workers ?
                (std::min) (wake_tree_width, workers - children_first) :
                0;
            s.pending.store(static_cast<std::uint32_t>(1 + children),
                std::memory_order_relaxed);

            s.word.store(word, std::memory_order_release);
        }

        std::atomic_thread_fence(std::memory_order_seq_cst);

        // Once all items were taken (the region's drained mark), a revocable
        // offer is not worth a wake: the waking thread pays several
        // microseconds for the wakes, before its own share, and the region
        // waits for them. The offer is revoked after the share of this
        // thread (see worker_main and run_claimed_region).
        for (std::size_t place = first; place < last; ++place)
        {
            if (revocable &&
                drained_mark(word).load(std::memory_order_acquire) == word)
            {
                break;
            }
            wake(worker_slot(r, place));
        }
    }

    namespace {

        // A spinning thread of the executor gives way to other work: while
        // it spins, no other thread runs on its core, so every
        // give_way_rounds rounds it looks at the queues of its core, and
        // stops spinning (to suspend) if a thread waits there. A long spin
        // then delays other work by a few rounds only.
        class give_way
        {
        public:
            give_way() noexcept
            {
                if (threads::thread_data const* const self =
                        threads::get_self_id_data())
                {
                    scheduler_ = self->get_scheduler_base();
                    worker_ = hpx::get_local_worker_thread_num();
                }
            }

            bool operator()(std::uint64_t const round) const noexcept
            {
                return round % give_way_rounds == give_way_rounds - 1 &&
                    scheduler_ != nullptr &&
                    worker_ != static_cast<std::size_t>(-1) &&
                    scheduler_->get_queue_length(worker_) != 0;
            }

        private:
            static constexpr std::uint64_t give_way_rounds = 32;

            threads::policies::scheduler_base const* scheduler_ = nullptr;
            std::size_t worker_ = static_cast<std::size_t>(-1);
        };
        // Lock without yielding: a yield could throw an interruption out of the
        // noexcept functions below. Nobody suspends or yields while it holds
        // the lock of a parking place.
        void lock_spinning(std::unique_lock<hpx::spinlock>& l) noexcept
        {
            while (!l.try_lock())
            {
                HPX_SMT_PAUSE;
            }
        }
    }    // namespace

    struct dependent_shares_parking::parking_place
    {
        // the shares that the woken share has to wake
        std::uint32_t wake_first = 0;
        std::uint32_t wake_last = 0;

        hpx::spinlock mtx;
        hpx::lcos::local::detail::condition_variable cv;
        std::atomic<bool> parked = false;
    };

    struct dependent_shares_parking::parking_places
    {
        explicit parking_places(std::uint32_t const size)
          : size(size)
          , places(new hpx::util::cache_aligned_data<parking_place>[size])
        {
        }

        std::uint32_t size;
        std::unique_ptr<hpx::util::cache_aligned_data<parking_place>[]> places;
    };

    // The places that no region uses. A few are enough: regions that run at the
    // same time and find none allocate theirs.
    struct dependent_shares_parking::kept_places
    {
        kept_places() = default;
        kept_places(kept_places const&) = delete;
        kept_places(kept_places&&) = delete;
        kept_places& operator=(kept_places const&) = delete;
        kept_places& operator=(kept_places&&) = delete;

        ~kept_places()
        {
            std::ranges::for_each(places,
                [](auto& p) { delete p.load(std::memory_order_acquire); });
        }

        static kept_places& get() noexcept
        {
            static kept_places kept;
            return kept;
        }

        std::array<std::atomic<parking_places*>, 4> places{};
    };

    dependent_shares_parking::parking_places*
    dependent_shares_parking::take_places(std::uint32_t const shares)
    {
        parking_places* found = nullptr;
        bool const any =
            std::ranges::any_of(kept_places::get().places, [&](auto& p) {
                found = p.exchange(nullptr, std::memory_order_acq_rel);
                return found != nullptr;
            });
        if (any && found->size >= shares)
        {
            return found;
        }
        delete found;

        // enough for the regions of all executors
        return new parking_places(
            (std::max) (shares, hpx::threads::hardware_concurrency()));
    }

    void dependent_shares_parking::keep_places(
        parking_places* const places) noexcept
    {
        if (std::ranges::none_of(kept_places::get().places, [&](auto& p) {
                parking_places* expected = nullptr;
                return p.compare_exchange_strong(
                    expected, places, std::memory_order_acq_rel);
            }))
        {
            delete places;
        }
    }

    dependent_shares_parking::~dependent_shares_parking()
    {
        // all shares have left their places
        if (auto* const places = places_.load(std::memory_order_acquire))
        {
            keep_places(places);
        }
    }

    dependent_shares_parking::parking_place& dependent_shares_parking::place(
        std::uint32_t const share) const noexcept
    {
        return places_.load(std::memory_order_acquire)->places[share].data_;
    }

    void dependent_shares_parking::wait(
        std::uint32_t const self, hpx::function_ref<bool()> done)
    {
        // spin first, giving way to other work (a round takes longer than one
        // of the other waits, as done searches for jobs: this reads the clock)
        if (spin_duration_.count() > 0)
        {
            constexpr std::uint64_t clock_rounds = 8;
            give_way const other_work;
            auto const end = std::chrono::steady_clock::now() + spin_duration_;
            for (std::uint64_t k = 0; /**/; ++k)
            {
                if (done())
                {
                    return;
                }
                if (other_work(k) ||
                    (k % clock_rounds == clock_rounds - 1 &&
                        std::chrono::steady_clock::now() >= end))
                {
                    break;
                }
                HPX_SMT_PAUSE;
            }
        }

        // then suspend
        if (places_.load(std::memory_order_acquire) == nullptr)
        {
            if (done())
            {
                return;
            }
            parking_places* const places = take_places(shares_);
            parking_places* expected = nullptr;
            if (!places_.compare_exchange_strong(
                    expected, places, std::memory_order_acq_rel))
            {
                keep_places(places);
            }
        }
        if (!park(place(self), done))
        {
            HPX_THROW_EXCEPTION(hpx::error::yield_aborted,
                "suspending_fork_join_executor::bulk_sync_execute_dependent",
                "the waiting thread was aborted while suspended");
        }
    }

    // Suspend until done returns true. Returns false if the thread was aborted.
    bool dependent_shares_parking::park(
        parking_place& place, hpx::function_ref<bool()> done)
    {
        std::unique_lock<hpx::spinlock> l(place.mtx, std::defer_lock);
        lock_spinning(l);

        // Pass a wake on to the shares this one has to wake, if any. This
        // releases the lock meanwhile: a share locks one place at a time.
        auto const pass_on = [&]() noexcept {
            std::uint32_t const first = std::exchange(place.wake_first, 0);
            std::uint32_t const last = std::exchange(place.wake_last, 0);
            if (first != last)
            {
                l.unlock();
                wake_range(first, last);
                lock_spinning(l);
            }
        };

        // Not parked any more, unless a share that woke this one has done that
        // already. (The lock is held whenever this runs.)
        auto const unpark = hpx::experimental::scope_exit([&] {
            if (place.parked.load(std::memory_order_relaxed))
            {
                place.parked.store(false, std::memory_order_relaxed);
                num_parked_.fetch_sub(1, std::memory_order_relaxed);
            }
            pass_on();
        });

        while (true)
        {
            if (!place.parked.load(std::memory_order_relaxed))
            {
                place.parked.store(true, std::memory_order_seq_cst);
                num_parked_.fetch_add(1, std::memory_order_seq_cst);
            }
            if (done())
            {
                return true;
            }
            if (place.cv.wait(l,
                    "suspending_fork_join_executor::"
                    "bulk_sync_execute_dependent") ==
                threads::thread_restart_state::abort)
            {
                return false;
            }
            pass_on();
        }
    }

    // Wake a share if it is parked, and have it wake the given range of others.
    // It doesn't count as parked from here on, so that the next jobs wake
    // another one.
    bool dependent_shares_parking::try_wake(parking_place& place,
        std::uint32_t const wake_first, std::uint32_t const wake_last) noexcept
    {
        if (!place.parked.load(std::memory_order_seq_cst))
        {
            return false;
        }

        std::unique_lock<hpx::spinlock> l(place.mtx, std::defer_lock);
        lock_spinning(l);
        if (!place.parked.load(std::memory_order_relaxed))
        {
            return false;
        }
        place.parked.store(false, std::memory_order_relaxed);
        num_parked_.fetch_sub(1, std::memory_order_relaxed);
        place.wake_first = wake_first;
        place.wake_last = wake_last;
        place.cv.notify_all(HPX_MOVE(l));
        return true;
    }

    void dependent_shares_parking::wake_parked(
        std::uint32_t const share) noexcept
    {
        if (share < shares_ && try_wake(place(share)))
        {
            return;
        }
        auto const shares = std::views::iota(std::uint32_t(0), shares_);
        [[maybe_unused]] bool const woken =
            std::ranges::any_of(shares, [this](std::uint32_t const other) {
                return try_wake(place(other));
            });
    }

    // Wake the parked shares of a range: split it into wake_tree_width parts,
    // and wake the first parked share of each part, which wakes the rest of
    // the part.
    void dependent_shares_parking::wake_range(
        std::uint32_t const first, std::uint32_t const last) noexcept
    {
        std::uint32_t const size = last - first;
        for (std::uint32_t part = 0; part != wake_tree_width; ++part)
        {
            std::uint32_t const part_last = first +
                static_cast<std::uint32_t>(
                    share_begin(part + 1, size, wake_tree_width));
            std::uint32_t share = first +
                static_cast<std::uint32_t>(
                    share_begin(part, size, wake_tree_width));
            while (share != part_last &&
                !try_wake(place(share), share + 1, part_last))
            {
                ++share;
            }
        }
    }

    // Wait until the word of a slot differs from seen, and store the new one
    // in seen; suspended tells whether the thread suspended until then.
    // Returns false if the runtime aborted the waiting thread. If
    // the thread declined the offer it saw (see worker_main), it also stops
    // waiting once the region's drained mark is cleared: the next region of
    // the slot may be offered with the same word (it may use the same
    // address), but its calling thread clears the mark first.
    bool suspending_fork_join_shared_data::wait_for_word(
        std::uint32_t const slot, offer_word& seen, bool const declined,
        bool& suspended) noexcept
    {
        slot_state& s = slots_[slot].data_;
        suspended = false;
        auto const changed = [&](offer_word const word) noexcept {
            return word != seen ||
                (declined &&
                    drained_mark(seen).load(std::memory_order_acquire) != seen);
        };

        // spin first, giving way to other work
        if (spin_rounds_ != 0)
        {
            give_way const other_work;
            for (std::uint64_t k = 0; k != spin_rounds_; ++k)
            {
                if (offer_word const word =
                        s.word.load(std::memory_order_acquire);
                    changed(word))
                {
                    seen = word;
                    return true;
                }
                if (other_work(k))
                {
                    break;
                }
                HPX_SMT_PAUSE;
            }
        }

        // then suspend
        suspended = true;

        std::unique_lock<hpx::spinlock> l(s.mtx);
        s.parked.store(true, std::memory_order_seq_cst);

        bool aborted = false;
        offer_word word = 0;
        while (!changed(word = s.word.load(std::memory_order_seq_cst)))
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            if (s.cv.wait(l, "suspending_fork_join_executor::wait_for_word",
                    ec) == threads::thread_restart_state::abort ||
                ec)
            {
                // the runtime aborts the suspended threads at shutdown
                aborted = true;
                break;
            }
        }
        s.parked.store(false, std::memory_order_relaxed);

        seen = word;
        return !aborted;
    }

    // A child subtree of the calling thread in the offer tree has finished
    // (see finish_subtree). This is the last time a thread touches the
    // region, unless it finishes the region and the calling thread
    // suspended: then it wakes the calling
    // thread and tells it when it is done with the region
    // (caller_released). The parked bit and the count are in one word, so
    // either the calling thread sees the count at 0, or this sees it
    // parked.
    void suspending_fork_join_shared_data::finish_share(region& r) noexcept
    {
        std::uint64_t const before =
            r.remaining.fetch_sub(1, std::memory_order_acq_rel);
        HPX_ASSERT((before & region::count_mask) >= 1);
        if ((before & region::count_mask) == 1 &&
            (before & region::caller_parked_bit) != 0)
        {
            {
                std::unique_lock<hpx::spinlock> l(r.caller_mtx);
                r.caller_notified = true;
                r.caller_cv.notify_all(HPX_MOVE(l));
            }
            r.caller_released.store(true, std::memory_order_release);
        }
    }

    // A region finishes in the offer tree: a share
    // that has finished counts down the pending shares of its slot's subtree
    // (see slot_state::pending), and the thread that finishes a subtree
    // counts it down in the subtree of the parent slot, up to the calling
    // thread, which counts its child subtrees in region::remaining. The
    // finish of a region then takes at most wake_tree_width + 1 atomic
    // changes of one cache line instead of one per worker thread, and the
    // changes of all levels but the last overlap. Only the thread that
    // finishes the last child subtree of the calling thread touches the
    // region after its own share (see finish_share); the slots of the
    // subtrees stay claimed until then.
    void suspending_fork_join_shared_data::finish_subtree(
        region& r, std::size_t place) noexcept
    {
        while (true)
        {
            slot_state& s = slots_[worker_slot(r, place)].data_;
            if (s.pending.fetch_sub(1, std::memory_order_acq_rel) != 1)
            {
                // other shares of the subtree still run
                return;
            }
            if (place < wake_tree_width)
            {
                // a child subtree of the calling thread
                finish_share(r);
                return;
            }
            place = place / wake_tree_width - 1;
        }
    }

    // Whether the queue of the given share still holds items. A worker
    // thread with dynamic scheduling takes part in its region only if so:
    // a thread that took the items of a queue takes those of all other
    // queues as well (see take_chunks), so they are taken in any case, and
    // this thread would only look at all queues and take their cache lines
    // from the threads that drain them. It doesn't offer the region to its
    // children then either, and finishes its subtree at once.
    bool suspending_fork_join_shared_data::items_left(
        region const& r, std::size_t const share) const noexcept
    {
        return !queues_[r.slot(share)].data_.empty();
    }

    // Fill the queue of the given share of a region with dynamic scheduling
    // with the share's indices.
    void suspending_fork_join_shared_data::fill_queue(
        region const& r, std::size_t const share) noexcept
    {
        queues_[r.slot(share)].data_.reset(
            static_cast<std::uint32_t>(r.share_begin(share)),
            static_cast<std::uint32_t>(r.share_begin(share + 1)));
    }

    // Revoke the dynamic offers of a region to the worker threads at the
    // places first to first + wake_tree_width - 1 that didn't take them yet
    // (see worker_main). Returns their number: their subtrees never start.
    std::size_t suspending_fork_join_shared_data::revoke_children(
        region const& r, std::size_t const first) noexcept
    {
        auto const word = reinterpret_cast<offer_word>(&r) | dynamic_tag;
        std::size_t const last =
            (std::min) (first + wake_tree_width, r.workers());
        std::size_t revoked = 0;
        for (std::size_t place = first; place < last; ++place)
        {
            // an offer that was taken can't be revoked: don't take the
            // cache line of the slot for a change that fails
            std::atomic<offer_word>& slot_word =
                slots_[worker_slot(r, place)].data_.word;
            offer_word expected = word;
            if (slot_word.load(std::memory_order_relaxed) == word &&
                slot_word.compare_exchange_strong(
                    expected, reserved_word, std::memory_order_acq_rel))
            {
                ++revoked;
            }
        }
        return revoked;
    }

    void suspending_fork_join_shared_data::wait_for_workers(region& r)
    {
        // spin first, giving way to other work
        if (spin_rounds_ != 0)
        {
            give_way const other_work;
            for (std::uint64_t k = 0; k != spin_rounds_; ++k)
            {
                if ((r.remaining.load(std::memory_order_acquire) &
                        region::count_mask) == 0)
                {
                    return;
                }
                if (other_work(k))
                {
                    break;
                }
                HPX_SMT_PAUSE;
            }
        }

        // then suspend

        {
            std::unique_lock<hpx::spinlock> l(r.caller_mtx);
            if ((r.remaining.fetch_or(
                     region::caller_parked_bit, std::memory_order_acq_rel) &
                    region::count_mask) == 0)
            {
                // done before this was parked: nobody wakes it
                return;
            }
            while (!r.caller_notified)
            {
                // The worker threads use data on the stack of this thread, so
                // it can't leave before they are done, even if it was
                // interrupted.
                hpx::error_code ec(hpx::throwmode::lightweight);
                r.caller_cv.wait(
                    l, "suspending_fork_join_executor::wait_for_workers", ec);
            }
        }

        // the thread that woke this one may still use caller_mtx and
        // caller_cv, for a short time
        if (!r.caller_released.load(std::memory_order_acquire))
        {
            hpx::util::yield_while(
                [&] {
                    return !r.caller_released.load(std::memory_order_acquire);
                },
                "suspending_fork_join_executor::wait_for_workers");
        }
    }

    region_ranges::region_ranges(suspending_fork_join_shared_data& data,
        suspending_fork_join_shared_data::region& r,
        std::size_t const index) noexcept
      : data(data)
      , r(r)
      , index(index)
      , shares(r.shares())
      , queue(&data.queues_[r.slot(index)].data_)
      , all_filled(r.filled.load(std::memory_order_acquire))
    {
    }

    bool region_ranges::next_queue() noexcept
    {
        // The work of the body is done (see region_body::work_done): the
        // items that are left have nothing to do. The first share that sees
        // it marks the region drained, as if it had found all queues empty,
        // so that the others stop at their next queue as well.
        if (std::atomic<bool> const* const done = r.body.work_done();
            done != nullptr && done->load(std::memory_order_acquire))
        {
            if (!r.drained.load(std::memory_order_relaxed))
            {
                data.mark_drained(r);
            }
            return false;
        }

        if (++offset >= shares)
        {
            // all queues were filled before they were looked at, and found
            // empty: all items were taken
            if (all_filled)
            {
                data.mark_drained(r);
            }
            return false;
        }

        // another thread has found all queues empty (no items are added after
        // that)
        if (r.drained.load(std::memory_order_relaxed))
        {
            return false;
        }
        queue = &data.queues_[r.slot((index + offset) % shares)].data_;
        return true;
    }

    void suspending_fork_join_shared_data::mark_drained(region& r) noexcept
    {
        r.drained.store(true, std::memory_order_release);
        offer_word const word = reinterpret_cast<offer_word>(&r) | dynamic_tag;
        drained_mark(word).store(word, std::memory_order_release);
    }

    void suspending_fork_join_shared_data::run_share(
        region& r, std::size_t const index) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            [&] {
                if (!r.dynamic)
                {
                    r.body(r.share_begin(index), r.share_begin(index + 1));
                    return;
                }

                // Items are taken in chunks of 1/shares of the items left in
                // a queue (but at least one), one atomic operation per chunk.
                // The chunks shrink as a queue drains, so the other shares
                // can still take a part of an unevenly loaded queue.
                region_ranges ranges(*this, r, index);
                r.body(ranges);
            },
            [&](std::exception_ptr&& ep) {
                r.store_exception(HPX_MOVE(ep));

                // after an exception the share goes on taking chunks without
                // running them
                if (r.dynamic)
                {
                    region_ranges ranges(*this, r, index);
                    std::size_t first = 0;
                    std::size_t last = 0;
                    while (ranges.next(first, last))
                    {
                    }
                }
            });
    }

    // Run a share of a region on a worker thread. With an annotation the
    // thread takes it as its description meanwhile, as the calling thread
    // does (the executor's scoped_annotation), so that the elements of a
    // region show the same name in debuggers and traces wherever they run.
    void suspending_fork_join_shared_data::run_annotated(
        region& r, std::size_t const share) noexcept
    {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        if (r.annotation != nullptr)
        {
            hpx::scoped_annotation const annotate(r.annotation);
            run_share(r, share);
            return;
        }
#endif
        run_share(r, share);
    }

    void suspending_fork_join_shared_data::worker_main(
        std::size_t const slot) noexcept
    {
        // The worker threads are background threads of their pool: while
        // they wait for the next region the pool counts as idle. Otherwise
        // a pool with an idle executor is never idle, and the termination
        // detection of the distributed runtime, which runs before the
        // pre-shutdown function that stops the worker threads, never ends.
        // A suspended background thread is not kept alive by the suspension
        // (whoever creates it has to), so the thread keeps itself alive
        // until it ends.
        hpx::threads::keep_alive_thread_id const keep_alive(
            hpx::threads::get_self_id(), true);
        hpx::threads::thread_data* const self =
            hpx::threads::get_self_id_data();
        hpx::threads::policies::scheduler_base* const scheduler =
            self->get_scheduler_base();
        self->set_is_background();
        scheduler->increment_background_thread_count();
        auto on_exit = hpx::experimental::scope_exit(
            [scheduler] { scheduler->decrement_background_thread_count(); });

        auto const this_slot = static_cast<std::uint32_t>(slot);
        slot_state& s = slots_[this_slot].data_;

        // A word seen by a failed attempt to join a region is handled
        // without waiting for it to change.
        offer_word seen = free_word;
        bool unhandled = false;
        bool declined = false;
        bool suspended = false;
        while ((std::exchange(unhandled, false) ||
                   wait_for_word(this_slot, seen,
                       std::exchange(declined, false), suspended)) &&
            seen != stop_word)
        {
            // wait for a region to be offered to this slot
            if (seen == free_word || seen == reserved_word)
            {
                continue;
            }

            // A dynamic offer can be revoked (see revoke_children) until this
            // thread takes it; then the region is not touched. If all items
            // of the region were taken (its drained mark, in executor
            // memory), a thread that suspended declines the offer: it doesn't
            // touch the region, which doesn't wait for it to run after its
            // wake-up, and the thread that offered it revokes it. A thread
            // that spun takes the offer and leaves at once (below): that is
            // quicker than a revocation, which takes the cache line of its
            // slot from it.
            if ((seen & dynamic_tag) != 0)
            {
                if (suspended &&
                    drained_mark(seen).load(std::memory_order_acquire) == seen)
                {
                    declined = true;
                    continue;
                }
                if (!s.word.compare_exchange_strong(
                        seen, seen | taken_bit, std::memory_order_acq_rel))
                {
                    unhandled = true;
                    continue;
                }
            }

            // All worker threads of a region that take their offer take part
            // in it, and the region ends only after they did (see
            // finish_subtree): pass the offer and the wake-up on, run the
            // share (with dynamic scheduling only if its queue still holds
            // items, see items_left), and leave the slot before the subtree
            // of the slot finishes, as the calling thread may offer the slot
            // the next region then. With dynamic scheduling, once all items
            // were taken the children are left out: they are not offered the
            // region, or their offers are revoked if they didn't take them
            // yet, and their subtrees count as finished.
            region& r = *reinterpret_cast<region*>(
                static_cast<std::uintptr_t>(seen & ~dynamic_tag));
            std::size_t const share = s.share.load(std::memory_order_relaxed);
            std::size_t const place = worker_place(r, share);
            std::size_t const first = wake_tree_width * (place + 1);
            std::size_t left_out = 0;
            if (r.dynamic &&
                (r.drained.load(std::memory_order_acquire) ||
                    !items_left(r, share)))
            {
                // No work is left for this subtree: the queues were filled
                // before the region was offered, so the thread that took the
                // items of this share takes those of all others too (see
                // take_chunks). The children are neither offered the region
                // nor woken.
                std::size_t const workers = r.workers();
                left_out = first < workers ?
                    (std::min) (wake_tree_width, workers - first) :
                    0;
            }
            else
            {
                offer_workers(r, first);
                if (r.dynamic)
                {
                    // Taking the items ends with all queues empty (see
                    // take_chunks), so the offers the children declined or
                    // didn't see yet can be revoked.
                    run_annotated(r, share);
                    HPX_ASSERT(r.drained.load(std::memory_order_acquire));
                    left_out = revoke_children(r, first);
                }
            }
            if (!r.dynamic)
            {
                run_annotated(r, share);
            }
            s.word.store(reserved_word, std::memory_order_release);
            seen = reserved_word;
            for (std::size_t i = 0; i != left_out; ++i)
            {
                finish_subtree(r, place);
            }
            finish_subtree(r, place);
        }

        // nothing may touch this object after this
        alive_.fetch_sub(1, std::memory_order_release);
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace {

        // the number of slots of a region: all of them if count is 0, at most
        // one per index (the executor parameters, e.g. task_size_chunk_size,
        // decide how many chunks, and with that how many cores, a loop gets)
        std::size_t region_shares(std::size_t const num_threads,
            std::size_t const size, std::size_t const count) noexcept
        {
            return (std::max) (std::size_t(1),
                (std::min) (count == 0 ? num_threads :
                                         (std::min) (count, num_threads),
                    size));
        }
    }    // namespace

    void run_region_independent(parallel_executor const& exec,
        region_body const body, std::size_t const size)
    {
        // the tasks use the body, which the calling thread owns
        hpx::future<void> f = hpx::parallel::execution::bulk_async_execute(
            hpx::execution::to_hierarchical_spawning(exec),
            [body](std::size_t const i) { body(i, i + 1); },
            hpx::util::counting_shape(size));
        hpx::parallel::execution::detail::wait_for_workers(f);
        f.get();
    }

    void run_region_on_cores(parallel_executor const& exec,
        region_body const body, std::size_t const size,
        region_placement* const placement)
    {
        if (size == 0)
        {
            return;
        }

        std::size_t const num_chunks =
            (std::min) (size, processing_units_count(exec));
        if (placement != nullptr)
        {
            // the parallel_executor chooses the cores, they may be on any NUMA
            // node
            placement->lay_out(size, num_chunks,
                hpx::threads::get_topology().get_number_of_numa_nodes() <= 1);
        }
        hpx::parallel::execution::bulk_sync_execute(
            exec,
            [body, placement, size, num_chunks](std::size_t const chunk) {
                if (placement != nullptr)
                {
                    body(placement->share_begin(chunk),
                        placement->share_begin(chunk + 1));
                    return;
                }
                body((chunk * size) / num_chunks,
                    ((chunk + 1) * size) / num_chunks);
            },
            hpx::util::counting_shape(num_chunks));
    }

    void suspending_fork_join_shared_data::execute_region(
        region_body const body, std::size_t const size, std::size_t const first,
        std::size_t const count, char const* const annotation,
        region_placement* const placement)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "suspending_fork_join_executor::execute_region",
                "the worker threads of this suspending_fork_join_executor "
                "have exited, the runtime is shutting down");
        }

        region r(body, placement);
        r.size = size;
        r.annotation = annotation;

        std::size_t const n = region_shares(num_threads_, size, count);

        // claim the slots of the region: from the given first slot on, or
        // if none was given, the slots that hold the slot of the calling
        // thread and span the fewest domains (see region_start), so that
        // the calling thread takes part wherever it runs
        std::uint32_t const caller = caller_slot();
        std::size_t const start = first != caller_first ?
            first % num_threads_ :
            (caller != no_slot ? region_start(caller, n) : 0);
        if (!claim_range(r, start, n, caller))
        {
            if (stopped_.load(std::memory_order_relaxed))
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "suspending_fork_join_executor::execute_region",
                    "the worker threads of this "
                    "suspending_fork_join_executor have exited, the "
                    "runtime is shutting down");
            }

            // protect against nested (or concurrent) use of the same PUs of
            // this executor instance
            HPX_THROW_EXCEPTION(hpx::error::bad_request,
                "suspending_fork_join_executor::execute_region",
                "this instance of suspending_fork_join_executor is used "
                "in nested ways: the PUs of the region run another one");
        }

        run_claimed_region(r);
    }

    bool suspending_fork_join_shared_data::try_execute_region(
        region_body const body, std::size_t const size, std::size_t const first,
        std::size_t const count, char const* const annotation,
        region_placement* const placement)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            return false;
        }

        std::size_t const n = region_shares(num_threads_, size, count);
        {
            // Check capacity before allocating, without observing provisional
            // reservations from another multiword claim.
            std::unique_lock lock(slot_claim_mtx_, std::defer_lock);
            if (num_masks_ > 1)
                lock.lock();
            if (free_slot_count() < n)
            {
                return false;
            }
        }

        region r(body, placement);
        r.size = size;
        r.annotation = annotation;
        r.slots.reserve(n);

        // the slot of the calling thread first, then any free ones: from
        // the start of the slots that hold the caller's slot and span the
        // fewest domains on (see region_start), or from the first slot on
        // for a calling thread that has no slot
        std::uint32_t const caller = caller_slot();
        std::size_t const start =
            caller != no_slot ? region_start(caller, n) : first % num_threads_;
        if (!claim_any(r, start, n, caller))
        {
            return false;
        }

        run_claimed_region(r);
        return true;
    }

    bool suspending_fork_join_shared_data::spans_domains(
        region const& r) const noexcept
    {
        if (domains_.num_levels() == 0)
        {
            return false;
        }

        // the slots of a region claimed by claim_range that doesn't wrap
        // around
        if (r.slots.empty() && r.first_slot + r.shares() <= r.num_slots)
        {
            return domains_.domains(0, r.first_slot, r.shares()) > 1;
        }

        std::size_t const first = domains_.coarsest_domain(r.slot(0));
        return std::ranges::any_of(std::views::iota(std::size_t(1), r.shares()),
            [&](std::size_t const share) {
                return domains_.coarsest_domain(r.slot(share)) != first;
            });
    }

    bool suspending_fork_join_shared_data::on_one_numa_node(
        region const& r) const noexcept
    {
        std::size_t const first = numa_nodes_[r.slot(0)];
        return std::ranges::all_of(std::views::iota(std::size_t(1), r.shares()),
            [&](std::size_t const share) {
                return numa_nodes_[r.slot(share)] == first;
            });
    }

    // Run a region whose slots were claimed.
    void suspending_fork_join_shared_data::run_claimed_region(region& r)
    {
        std::size_t const n = r.shares();
        std::size_t const size = r.size;
        if (r.placed)
        {
            r.placement->lay_out(
                size, n, r.placement->breadth_first() && on_one_numa_node(r));
        }

        // the queues hold 32 bit indices: larger regions are split
        // statically
        r.dynamic = !queues_.empty() && n > 1 &&
            size <= (std::numeric_limits<std::uint32_t>::max)();

        // With dynamic scheduling the calling thread fills the queues, one
        // per share. The queue of a share was last changed by the threads
        // that took its items in the previous region, so filling them waits
        // for one remote cache line after the other. It fills them all before
        // it offers the region: a spinning worker thread that took its offer
        // would poll its queue (see worker_main), and each write of the
        // calling thread would have to take the cache line back from it.
        bool const caller_takes_part =
            r.caller_share != static_cast<std::size_t>(-1);

        // the calling thread is one of the region's workers until the
        // region is done (see worker_priority_scope)
        std::optional<worker_priority_scope> caller_priority;
        if (caller_takes_part)
        {
            caller_priority.emplace(priority_);
        }

        if (r.dynamic)
        {
            for (std::size_t share = 0; share != n; ++share)
            {
                fill_queue(r, share);
            }
            // With at most one item per queue the first pop of each share
            // empties its queue: all would change the counter at once.
            r.count_emptied = size > n && spans_domains(r);
            r.filled.store(true, std::memory_order_release);
            drained_mark(reinterpret_cast<offer_word>(&r) | dynamic_tag)
                .store(0, std::memory_order_relaxed);
        }

        // Offer the region to the first worker threads of its slots, which
        // offer it to the others (see offer_workers). It is done once the
        // child subtrees of the calling thread in the offer tree are (see
        // finish_subtree): all worker threads take part.
        std::size_t const workers = r.workers();
        r.remaining.store(
            (std::min) (workers, wake_tree_width), std::memory_order_relaxed);
        HPX_ASSERT(
            (reinterpret_cast<std::uintptr_t>(&r) &
                (taken_bit | reserved_word | stop_word | dynamic_tag)) == 0);
        offer_workers(r, 0);

        if (caller_takes_part)
        {
            run_share(r, r.caller_share);
        }

        // the worker threads that didn't take their offer yet are left out
        // once all items were taken
        if (r.dynamic && workers != 0 &&
            r.drained.load(std::memory_order_acquire))
        {
            for (std::size_t i = revoke_children(r, 0); i != 0; --i)
            {
                finish_share(r);
            }
        }

        std::exception_ptr wait_error;
        if (workers != 0)
        {
            // A calling thread that takes no share is bound while it waits:
            // a woken thread that isn't bound runs on the worker of the
            // thread that woke it, a worker thread of the region, so the
            // calling thread would take part in the next regions there
            // (and run outside the executor's PU mask if it ran outside).
            if (!caller_priority)
            {
                caller_priority.emplace(threads::thread_priority::bound);
            }
            hpx::detail::try_catch_exception_ptr([&] { wait_for_workers(r); },
                [&](std::exception_ptr error) {
                    // An aborted suspension was ignored before this fix.
                    // Preserve that behavior after the region has finished.
                    try
                    {
                        std::rethrow_exception(error);
                    }
                    catch (hpx::exception const& e)
                    {
                        if (e.get_error() != hpx::error::yield_aborted)
                        {
                            wait_error = error;
                        }
                    }
                    catch (...)
                    {
                        wait_error = error;
                    }
                    hpx::this_thread::disable_interruption disable;

                    // An aborted condition-variable wait can miss its one
                    // notification. Observe the atomic completion instead;
                    // the region and its slots must remain alive until all
                    // worker and notifier accesses have finished.
                    wait_to_completion(
                        [&] {
                            return (r.remaining.load(
                                        std::memory_order_acquire) &
                                       region::count_mask) != 0;
                        },
                        "suspending_fork_join_executor::wait_for_workers");
                    if ((r.remaining.load(std::memory_order_acquire) &
                            region::caller_parked_bit) != 0)
                    {
                        wait_to_completion(
                            [&] {
                                return !r.caller_released.load(
                                    std::memory_order_acquire);
                            },
                            "suspending_fork_join_executor::wait_for_workers");
                    }
                });
        }

        // Once the region is done, no worker thread uses it anymore: all of
        // them took part and finished. The slots are freed only now, as the
        // shares take items from the queues of the other slots until the
        // region is done.
        release(r);

        if (wait_error)
        {
            // A wait failure takes precedence if the body also failed.
            std::rethrow_exception(wait_error);
        }

        if (r.exception)
        {
            std::rethrow_exception(std::exchange(r.exception, {}));
        }
    }
}    // namespace hpx::execution::experimental::detail
