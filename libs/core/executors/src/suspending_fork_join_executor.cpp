//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/executors/suspending_fork_join_executor.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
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

        // A suspended thread that is woken up is scheduled on the worker of
        // the thread that wakes it, unless it has bound priority. The worker
        // threads and the calling thread are woken by threads that are
        // about to spin on their own cores, so they keep bound priority
        // while suspended: they are then resumed on the worker they ran on.
        class bind_while_suspended
        {
        public:
            bind_while_suspended() noexcept
              : self_(threads::get_self_id_data())
            {
                if (self_ != nullptr)
                {
                    priority_ = self_->get_priority();
                    if (priority_ != threads::thread_priority::bound)
                    {
                        self_->set_priority(threads::thread_priority::bound);
                    }
                }
            }

            bind_while_suspended(bind_while_suspended const&) = delete;
            bind_while_suspended(bind_while_suspended&&) = delete;
            bind_while_suspended& operator=(
                bind_while_suspended const&) = delete;
            bind_while_suspended& operator=(bind_while_suspended&&) = delete;

            ~bind_while_suspended()
            {
                if (self_ != nullptr &&
                    priority_ != threads::thread_priority::bound)
                {
                    self_->set_priority(priority_);
                }
            }

        private:
            threads::thread_data* self_;
            threads::thread_priority priority_ =
                threads::thread_priority::bound;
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
                error = std::current_exception();
            }
            started_.store(true, std::memory_order_release);
        }

        // Stop the worker threads that were created, without holding the
        // lock: they have to run to exit. Using the data afterwards throws
        // invalid_status.
        if (error)
        {
            stop_workers();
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

        // the leader slot of a region is stored in 20 bits of an offer word
        // (see dynamic_word)
        if (num_threads_ > leader_mask)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "suspending_fork_join_shared_data::init_threads",
                "a suspending_fork_join_executor supports at most {} PUs, "
                "PUs in the mask: {}",
                leader_mask, num_threads_);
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

        if (schedule_ == loop_schedule::dynamic && num_threads_ > 1)
        {
            queues_.resize(num_threads_);
        }

        // Create a worker thread for every slot. They start bound to the
        // worker of their slot, and take the given priority once they run
        // (see worker_main): the core of the calling thread, which has a
        // slot as well, is busy until the calling thread suspends, and a
        // thread with another priority that waits there would be stolen by
        // the next idle core, whose own worker thread it would then share
        // that core with.
        slots_ = std::make_unique<hpx::util::cache_aligned_data<slot_state>[]>(
            num_threads_);
        num_masks_ = (num_threads_ + slots_per_mask - 1) / slots_per_mask;
        free_masks_ = std::make_unique<
            hpx::util::cache_aligned_data<std::atomic<std::uint64_t>>[]>(
            num_masks_);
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
                    threads::thread_priority::bound,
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
        if (stopped_.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }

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
    }    // namespace

    bool suspending_fork_join_shared_data::claim_range(region& r,
        std::size_t const start, std::size_t const count,
        std::uint32_t const caller) noexcept
    {
        // the slots of the region are computed from its first one (see
        // region::slot), no list is kept
        HPX_ASSERT(start < num_threads_ && count <= num_threads_);
        slot_bits bits;
        bits.resize(num_masks_, 0);
        std::size_t slot = start;
        for (std::size_t share = 0; share != count; ++share)
        {
            bits[slot / slots_per_mask] |= slot_bit(slot);
            if (++slot == num_threads_)
            {
                slot = 0;
            }
        }

        for (std::size_t w = 0; w != num_masks_; ++w)
        {
            if (bits[w] == 0)
            {
                continue;
            }

            std::atomic<std::uint64_t>& mask = free_masks_[w].data_;
            std::uint64_t current = mask.load(std::memory_order_relaxed);
            do
            {
                if ((current & bits[w]) != bits[w])
                {
                    // give back what was claimed already
                    for (std::size_t claimed = 0; claimed != w; ++claimed)
                    {
                        if (bits[claimed] != 0)
                        {
                            free_masks_[claimed].data_.fetch_or(
                                bits[claimed], std::memory_order_release);
                        }
                    }
                    return false;
                }
            } while (!mask.compare_exchange_weak(current, current & ~bits[w],
                std::memory_order_acq_rel, std::memory_order_relaxed));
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
        std::uint32_t const caller) noexcept
    {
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

        // the slots in the same order
        if (caller_claimed)
        {
            r.caller_share = 0;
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
        r.num_shares = r.slots.size();
        return true;
    }

    // Free the slots of a region, with one atomic change per word of
    // free_masks_.
    void suspending_fork_join_shared_data::release(region const& r) noexcept
    {
        slot_bits bits;
        bits.resize(num_masks_, 0);
        for (std::size_t share = 0; share != r.shares(); ++share)
        {
            std::uint32_t const slot = r.slot(share);
            bits[slot / slots_per_mask] |= slot_bit(slot);
        }
        for (std::size_t w = 0; w != num_masks_; ++w)
        {
            if (bits[w] != 0)
            {
                free_masks_[w].data_.fetch_or(
                    bits[w], std::memory_order_release);
            }
        }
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
        auto const word =
            static_cast<offer_word>(reinterpret_cast<std::uintptr_t>(&r));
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

        for (std::size_t place = first; place < last; ++place)
        {
            wake(worker_slot(r, place));
        }
    }

    // With dynamic scheduling the region is offered in the same tree as
    // with static scheduling (see offer_workers), but the offer word names
    // the leader slot and the epoch of the region (see dynamic_word), so
    // that a worker thread that sees it after the region ended doesn't touch
    // the region (see worker_main). A worker thread offers the region to its
    // children only while it is counted in it (see enter_dynamic_region), and
    // the calling thread waits for those that are: the slots of the children
    // belong to the region until then.
    void suspending_fork_join_shared_data::offer_dynamic(region& r) noexcept
    {
        std::size_t const workers = r.workers();
        HPX_ASSERT(workers != 0);

        // The ticket is a release store: a worker thread that is counted
        // in the region through it (see enter_dynamic_region), or that sees
        // it running (see worker_main), reads the region after that, also
        // one that saw an offer word of an earlier region of the leader slot
        // whose epoch came around again.
        std::uint32_t const leader = worker_slot(r, 0);
        slot_state& ls = slots_[leader].data_;
        std::uint64_t const epoch =
            ls.epoch.load(std::memory_order_relaxed) + 1;
        ls.epoch.store(epoch, std::memory_order_relaxed);
        ls.current.store(&r, std::memory_order_relaxed);
        ls.ticket.store(
            ((epoch & region::epoch_mask) << region::epoch_shift) | r.size,
            std::memory_order_release);
        r.counter = &ls.ticket;

        offer_word const word = dynamic_word(leader, epoch);
        offer_dynamic_to(r, 0, word);

        std::atomic_thread_fence(std::memory_order_seq_cst);
        std::size_t const last = (std::min) (wake_tree_width, workers);
        for (std::size_t place = 0; place != last; ++place)
        {
            wake(worker_slot(r, place));
        }
    }

    // Offer a region with dynamic scheduling to the worker threads at the
    // places first to first + wake_tree_width - 1: their shares, then the
    // offer word.
    void suspending_fork_join_shared_data::offer_dynamic_to(region const& r,
        std::size_t const first, offer_word const word) noexcept
    {
        std::size_t const last =
            (std::min) (first + wake_tree_width, r.workers());
        for (std::size_t place = first; place < last; ++place)
        {
            std::size_t const share =
                r.caller_share <= place ? place + 1 : place;
            slot_state& s = slots_[r.slot(share)].data_;
            s.share.store(
                static_cast<std::uint32_t>(share), std::memory_order_relaxed);
            s.word.store(word, std::memory_order_release);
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
    }    // namespace

    // Wait until the word of a slot differs from seen, and store the new one
    // in seen. Returns false if the runtime aborted the waiting thread.
    bool suspending_fork_join_shared_data::wait_for_word(
        std::uint32_t const slot, offer_word& seen) noexcept
    {
        slot_state& s = slots_[slot].data_;

        // spin first, giving way to other work
        if (spin_rounds_ != 0)
        {
            give_way const other_work;
            for (std::uint64_t k = 0; k != spin_rounds_; ++k)
            {
                if (offer_word const word =
                        s.word.load(std::memory_order_acquire);
                    word != seen)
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
        bind_while_suspended bind;

        std::unique_lock<hpx::spinlock> l(s.mtx);
        s.parked.store(true, std::memory_order_seq_cst);

        bool aborted = false;
        offer_word word = 0;
        while ((word = s.word.load(std::memory_order_seq_cst)) == seen)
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

    namespace {

        // Count a worker thread in the region with dynamic scheduling that
        // the given ticket belongs to (see slot_state::ticket), if it is the
        // one of the given epoch and not done yet (its count is not 0): as
        // taking part (one is 1) or as a reader (one is region::reader_one).
        bool enter_dynamic_region(std::atomic<std::uint64_t>& ticket,
            std::uint64_t const epoch, std::uint64_t const one = 1) noexcept
        {
            using region = suspending_fork_join_shared_data::region;
            std::uint64_t state = ticket.load(std::memory_order_acquire);
            while (((state >> region::epoch_shift) & region::epoch_mask) ==
                    epoch &&
                (state & region::count_mask) != 0)
            {
                if (ticket.compare_exchange_weak(
                        state, state + one, std::memory_order_acq_rel))
                {
                    return true;
                }
            }
            return false;
        }

        // A reader of a region (see enter_dynamic_region) is done reading
        // it. If take_part, it then takes part, if the region is not done
        // yet, in the same atomic change; returns whether it does.
        bool leave_reading(
            std::atomic<std::uint64_t>& ticket, bool const take_part) noexcept
        {
            using region = suspending_fork_join_shared_data::region;
            if (!take_part)
            {
                ticket.fetch_sub(region::reader_one, std::memory_order_release);
                return false;
            }
            std::uint64_t state = ticket.load(std::memory_order_relaxed);
            while (true)
            {
                bool const runs = (state & region::count_mask) != 0;
                if (ticket.compare_exchange_weak(state,
                        state - region::reader_one + (runs ? 1 : 0),
                        std::memory_order_acq_rel))
                {
                    return runs;
                }
            }
        }
    }    // namespace

    // A share of a region has finished. amount is what it did of it in the
    // count of region::counter, and, for a worker thread with dynamic
    // scheduling, itself (one in the count, see enter_dynamic_region). This
    // is the last time a thread touches the region, unless it finishes the
    // region and the calling thread suspended: then it wakes the calling
    // thread and tells it when it is done with the region
    // (caller_released). The parked bit and the count are in one word, so
    // either the calling thread sees the count at 0, or this sees it
    // parked.
    void suspending_fork_join_shared_data::finish_share(
        region& r, std::uint64_t const amount) noexcept
    {
        if (amount == 0)
        {
            return;
        }

        std::uint64_t const before =
            r.counter->fetch_sub(amount, std::memory_order_acq_rel);
        HPX_ASSERT((before & region::count_mask) >= amount);
        if ((before & region::count_mask) == amount &&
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

    // With static scheduling a region finishes in the offer tree: a share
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
                finish_share(r, 1);
                return;
            }
            place = place / wake_tree_width - 1;
        }
    }

    // Whether the queue of the given share still holds items. A worker
    // thread that is offered a region with dynamic scheduling only offers it
    // on and takes part if so: once another share took the items of this
    // queue, that share goes on to take those of the other queues as well
    // (see take_chunks), and this thread could only look at all queues,
    // make the region end later (the calling thread waits for it), and
    // leave their cache lines with it, which the next region resets. Only
    // the own queue is read: the queues of the children are on other cache
    // lines, and each read of one written by another core costs as much as
    // the check saves. A share that finds its queue empty after it takes
    // part still steals from the others, so this only decides whether more
    // threads join, and as long as items are left, some thread takes them.
    bool suspending_fork_join_shared_data::items_left(
        region const& r, std::size_t const share) const noexcept
    {
        return !queues_[r.slot(share)].data_.empty();
    }

    void suspending_fork_join_shared_data::wait_for_workers(region& r) noexcept
    {
        // spin first, giving way to other work
        if (spin_rounds_ != 0)
        {
            give_way const other_work;
            for (std::uint64_t k = 0; k != spin_rounds_; ++k)
            {
                if ((r.counter->load(std::memory_order_acquire) &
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
        bind_while_suspended bind;

        {
            std::unique_lock<hpx::spinlock> l(r.caller_mtx);
            if ((r.counter->fetch_or(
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
            wait_to_completion(
                [&] {
                    return !r.caller_released.load(std::memory_order_acquire);
                },
                "suspending_fork_join_executor::wait_for_workers");
        }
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
        self->set_priority(priority_);
        scheduler->increment_background_thread_count();
        auto on_exit = hpx::experimental::scope_exit(
            [scheduler] { scheduler->decrement_background_thread_count(); });

        auto const this_slot = static_cast<std::uint32_t>(slot);
        slot_state& s = slots_[this_slot].data_;

        // A word seen by a failed attempt to join a region is handled
        // without waiting for it to change.
        offer_word seen = free_word;
        bool unhandled = false;
        while ((std::exchange(unhandled, false) ||
                   wait_for_word(this_slot, seen)) &&
            seen != stop_word)
        {
            // wait for a region to be offered to this slot
            if (seen == free_word || seen == reserved_word)
            {
                continue;
            }

            if ((seen & dynamic_tag) == 0)
            {
                // With static scheduling all worker threads take part, and
                // the region ends only after they did (see finish_subtree):
                // pass the offer and the wake-up on, run the share, and
                // leave the slot before the subtree of the slot finishes, as
                // the calling thread may offer the slot the next region then.
                region& r = *reinterpret_cast<region*>(
                    static_cast<std::uintptr_t>(seen));
                std::size_t const share =
                    s.share.load(std::memory_order_relaxed);
                std::size_t const place = worker_place(r, share);
                offer_workers(r, wake_tree_width * (place + 1));
                r.function(r.body, *this, r, share);
                s.word.store(reserved_word, std::memory_order_release);
                seen = reserved_word;
                finish_subtree(r, place);
                continue;
            }

            // With dynamic scheduling the region may have ended already
            // (the word stays until the next region is offered), and the
            // calling thread waits only for the worker threads that are
            // counted in it. So this thread reads the region only while it is
            // counted in it as a reader (see region::remaining): it offers
            // the region on, if its own queue still holds items (see
            // items_left), and then stops reading. The
            // readers don't keep the region from being done, so the calling
            // thread doesn't suspend for them, it only waits for them to stop
            // reading, which takes a few writes. The children are woken after
            // that, as waking a suspended thread takes about a microsecond:
            // the region can end meanwhile (they then find it done and don't
            // offer it on in turn). This thread then takes part, if the
            // region still runs; a thread without children does so in the
            // same atomic change that ends its reading.
            slot_state& ls = slots_[static_cast<std::size_t>(
                                        (seen >> leader_shift) & leader_mask)]
                                 .data_;
            std::uint64_t const word_epoch =
                static_cast<std::uint64_t>(seen >> word_epoch_shift) &
                word_epoch_mask;
            std::uint64_t const epoch = word_epoch & region::epoch_mask;

            // Counted in the region of the ticket, no later region of the
            // leader slot starts before this thread is done: the region and
            // the epoch of the leader slot are those of the ticket. The
            // ticket holds the low bits of the epoch only, so the epoch could
            // have come around while this thread slept: the region is the one
            // of the offer if all of its bits match (unless it came around
            // after 2^40 regions of the leader slot), and the share is checked
            // against the region as well.
            auto const counted_share = [&](region const& r) noexcept {
                std::size_t const share =
                    s.share.load(std::memory_order_relaxed);
                if ((ls.epoch.load(std::memory_order_relaxed) &
                        word_epoch_mask) != word_epoch ||
                    share >= r.shares() || share == r.caller_share ||
                    r.slot(share) != this_slot)
                {
                    return static_cast<std::size_t>(-1);
                }
                return share;
            };

            if (!enter_dynamic_region(ls.ticket, epoch, region::reader_one))
            {
                continue;
            }
            std::uint32_t children[wake_tree_width] = {};
            std::size_t num_children = 0;
            bool take_part = false;
            {
                region const& r = *ls.current.load(std::memory_order_relaxed);
                std::size_t const share = counted_share(r);
                if (share != static_cast<std::size_t>(-1))
                {
                    std::size_t const place = worker_place(r, share);
                    if (items_left(r, share))
                    {
                        take_part = true;
                        std::size_t const first = wake_tree_width * (place + 1);
                        std::size_t const last =
                            (std::min) (first + wake_tree_width, r.workers());
                        if (first < last)
                        {
                            offer_dynamic_to(r, first, seen);
                            for (std::size_t child = first; child < last;
                                ++child)
                            {
                                children[num_children++] =
                                    worker_slot(r, child);
                            }
                        }
                    }
                }
            }

            if (num_children == 0)
            {
                if (!leave_reading(ls.ticket, take_part))
                {
                    continue;
                }
            }
            else
            {
                leave_reading(ls.ticket, false);

                // The fence orders the suspension of a child that didn't see
                // its offer before the load of its parked (see wake).
                std::atomic_thread_fence(std::memory_order_seq_cst);
                for (std::size_t i = 0; i != num_children; ++i)
                {
                    wake(children[i]);
                }

                // Waking the children takes a few microseconds: if the own
                // queue of this thread is empty by then, the thread that took
                // its items takes those of the other shares as well (see
                // items_left), and this one would only look at all queues
                // and make the region end later. The queue is in the
                // executor, so this thread can read it while it is not
                // counted in the region.
                if (queues_[this_slot].data_.empty() ||
                    !enter_dynamic_region(ls.ticket, epoch))
                {
                    continue;
                }
            }

            region& r = *ls.current.load(std::memory_order_relaxed);
            std::size_t const share = counted_share(r);
            if (share == static_cast<std::size_t>(-1))
            {
                finish_share(r, 1);
                continue;
            }
            std::uint64_t const amount =
                r.function(r.body, *this, r, share) + 1;
            finish_share(r, amount);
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

    void suspending_fork_join_shared_data::execute_region(
        region_function_type* f, void* body, std::size_t const size,
        std::size_t const first, std::size_t const count)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "suspending_fork_join_executor::execute_region",
                "the worker threads of this suspending_fork_join_executor "
                "have exited, the runtime is shutting down");
        }

        region r;
        r.function = f;
        r.body = body;
        r.size = size;

        std::size_t const n = region_shares(num_threads_, size, count);

        // claim the slots of the region
        if (!claim_range(r, first % num_threads_, n, caller_slot()))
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
        region_function_type* f, void* body, std::size_t const size,
        std::size_t const first, std::size_t const count)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            return false;
        }

        std::size_t const n = region_shares(num_threads_, size, count);
        if (free_slot_count() < n)
        {
            return false;
        }

        region r;
        r.function = f;
        r.body = body;
        r.size = size;
        r.slots.reserve(n);

        // the slot of the calling thread first, then any free ones
        if (!claim_any(r, first % num_threads_, n, caller_slot()))
        {
            return false;
        }

        run_claimed_region(r);
        return true;
    }

    // Run a region whose slots were claimed.
    void suspending_fork_join_shared_data::run_claimed_region(region& r)
    {
        std::size_t const n = r.shares();
        std::size_t const size = r.size;

        // the queues hold 32 bit indices: larger regions are split
        // statically (the count of region::remaining has room for these and
        // the worker threads)
        r.dynamic = !queues_.empty() && n > 1 &&
            size <= (std::numeric_limits<std::uint32_t>::max)();
        if (r.dynamic)
        {
            for (std::size_t share = 0; share != n; ++share)
            {
                queues_[r.slot(share)].data_.reset(
                    static_cast<std::uint32_t>((share * size) / n),
                    static_cast<std::uint32_t>(((share + 1) * size) / n));
            }
        }

        // Offer the region to the first worker threads of its slots, which
        // offer it to the others (see offer_dynamic and offer_workers). With
        // static scheduling it is done once the child subtrees of the
        // calling thread in the offer tree are (see finish_subtree): all
        // worker threads take part.
        std::size_t const workers = r.workers();
        if (r.dynamic)
        {
            offer_dynamic(r);
        }
        else
        {
            r.remaining.store((std::min) (workers, wake_tree_width),
                std::memory_order_relaxed);
            r.counter = &r.remaining;
            HPX_ASSERT((reinterpret_cast<std::uintptr_t>(&r) &
                           (reserved_word | stop_word | dynamic_tag)) == 0);
            offer_workers(r, 0);
        }

        if (r.caller_share != static_cast<std::size_t>(-1))
        {
            std::size_t const done =
                r.function(r.body, *this, r, r.caller_share);
            if (r.dynamic && workers != 0)
            {
                finish_share(r, done);
            }
        }

        if (workers != 0)
        {
            wait_for_workers(r);

            // With dynamic scheduling worker threads may still read the
            // region to offer it on (see region::remaining): none starts
            // once the count is 0, and those that do stop after a few writes.
            if (r.dynamic)
            {
                while (((r.counter->load(std::memory_order_acquire) >>
                            region::readers_shift) &
                           region::readers_mask) != 0)
                {
                    HPX_SMT_PAUSE;
                }
            }
        }

        // Once the region is done, no worker thread uses it anymore: with
        // static scheduling all of them took part and finished, and with
        // dynamic scheduling only those that were counted in it read it
        // (see worker_main). The slots are freed only now, as the shares
        // take items from the queues of the other slots until the region
        // is done.
        release(r);

        if (r.exception)
        {
            std::rethrow_exception(std::exchange(r.exception, {}));
        }
    }
}    // namespace hpx::execution::experimental::detail
