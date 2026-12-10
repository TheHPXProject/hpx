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

        // Create a worker thread for every slot.
        slots_ = std::make_unique<hpx::util::cache_aligned_data<slot_state>[]>(
            num_threads_);
        free_slots_.store(num_threads_, std::memory_order_relaxed);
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
                }
                free_slots_.fetch_sub(
                    num_threads_ - slot, std::memory_order_relaxed);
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
        // each slot gets the stop word once it is free.
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            std::atomic<std::uintptr_t>& word = slots_[slot].data_.word;
            hpx::util::yield_while(
                [&] {
                    // a slot without a worker thread has the stop word
                    // already (see init_threads)
                    std::uintptr_t expected = free_word;
                    return !word.compare_exchange_strong(expected, stop_word,
                               std::memory_order_seq_cst) &&
                        expected != stop_word;
                },
                "suspending_fork_join_executor::stop_workers");
        }
        free_slots_.store(0, std::memory_order_relaxed);

        // The worker threads may be suspended: wake them, they see the stop
        // word and exit.
        for (std::size_t slot = 0; slot != num_threads_; ++slot)
        {
            wake(static_cast<std::uint32_t>(slot));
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

    bool suspending_fork_join_shared_data::claim(
        std::uint32_t const slot) noexcept
    {
        std::uintptr_t expected = free_word;
        if (!slots_[slot].data_.word.compare_exchange_strong(
                expected, reserved_word, std::memory_order_seq_cst))
        {
            return false;
        }
        free_slots_.fetch_sub(1, std::memory_order_relaxed);
        return true;
    }

    void suspending_fork_join_shared_data::release(
        std::uint32_t const slot) noexcept
    {
        slots_[slot].data_.word.store(free_word, std::memory_order_release);
        free_slots_.fetch_add(1, std::memory_order_relaxed);
    }

    std::uint32_t suspending_fork_join_shared_data::worker_slot(
        region const& r, std::size_t const place) noexcept
    {
        // skip the share of the calling thread
        return r.slots[r.caller_share <= place ? place + 1 : place];
    }

    std::size_t suspending_fork_join_shared_data::worker_place(
        region const& r, std::size_t const share) noexcept
    {
        return r.caller_share < share ? share - 1 : share;
    }

    // Wake the worker thread of a slot, if it is suspended. This pairs with
    // wait_for_word: the waking thread has changed the word, so either the
    // worker thread sees the change, or this sees it parked.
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

    // The worker threads of a region are woken in a tree of width k
    // (wake_tree_width): the calling thread wakes the first k of them (in the
    // order of their shares), and the i-th one wakes those at k (i + 1) to
    // k (i + 2) - 1 as soon as it takes part in the region. All of them are
    // woken after a number of steps that is logarithmic in their number. The
    // worker threads of other slots are not woken.
    void suspending_fork_join_shared_data::wake_workers(
        region const& r, std::size_t const first) noexcept
    {
        std::size_t const workers = r.workers();
        for (std::size_t place = first;
            place < first + wake_tree_width && place < workers; ++place)
        {
            wake(worker_slot(r, place));
        }
    }

    // Wait until the word of a slot differs from seen, and store the new one
    // in seen. Returns false if the runtime aborted the waiting thread.
    bool suspending_fork_join_shared_data::wait_for_word(
        std::uint32_t const slot, std::uintptr_t& seen) noexcept
    {
        slot_state& s = slots_[slot].data_;

        // spin first
        for (std::uint64_t k = 0; k != spin_rounds_; ++k)
        {
            if (std::uintptr_t const word =
                    s.word.load(std::memory_order_acquire);
                word != seen)
            {
                seen = word;
                return true;
            }
            HPX_SMT_PAUSE;
        }

        // then suspend
        bind_while_suspended bind;

        std::unique_lock<hpx::spinlock> l(s.mtx);
        s.parked.store(true, std::memory_order_seq_cst);

        bool aborted = false;
        std::uintptr_t word = 0;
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

    // A share of a region has finished, done is what it did of it (see
    // region::remaining; a worker thread also counts itself). The one that
    // finishes the region wakes the calling thread, if it suspended. This
    // pairs with wait_for_workers: either the caller sees nothing remaining,
    // or this sees it parked.
    void suspending_fork_join_shared_data::finish_share(
        region& r, std::size_t const done) noexcept
    {
        if (done != 0 &&
            r.remaining.fetch_sub(done, std::memory_order_seq_cst) == done &&
            r.caller_parked.load(std::memory_order_seq_cst))
        {
            std::unique_lock<hpx::spinlock> l(r.caller_mtx);
            r.caller_cv.notify_all(HPX_MOVE(l));
        }
    }

    void suspending_fork_join_shared_data::wait_for_workers(region& r) noexcept
    {
        // spin first
        for (std::uint64_t k = 0; k != spin_rounds_; ++k)
        {
            if (r.remaining.load(std::memory_order_acquire) == 0)
            {
                return;
            }
            HPX_SMT_PAUSE;
        }

        // then suspend
        bind_while_suspended bind;

        std::unique_lock<hpx::spinlock> l(r.caller_mtx);
        r.caller_parked.store(true, std::memory_order_seq_cst);
        while (r.remaining.load(std::memory_order_seq_cst) != 0)
        {
            // The worker threads use data on the stack of this thread, so it
            // can't leave before they are done, even if it was interrupted.
            hpx::error_code ec(hpx::throwmode::lightweight);
            r.caller_cv.wait(
                l, "suspending_fork_join_executor::wait_for_workers", ec);
        }
        r.caller_parked.store(false, std::memory_order_relaxed);
    }

    namespace {

        // A worker thread that took part in a region runs its share if the
        // region is not done yet, and then counts in region::remaining until
        // its share is finished. One that took part late finds it done: the
        // queues of the other slots may already belong to another region.
        bool enter_region(suspending_fork_join_shared_data::region& r) noexcept
        {
            std::size_t state = r.remaining.load(std::memory_order_acquire);
            while (state != 0)
            {
                if (r.remaining.compare_exchange_weak(
                        state, state + 1, std::memory_order_acq_rel))
                {
                    return true;
                }
            }
            return false;
        }
    }    // namespace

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
        std::uintptr_t seen = free_word;
        bool unhandled = false;
        while ((std::exchange(unhandled, false) ||
                   wait_for_word(this_slot, seen)) &&
            seen != stop_word)
        {
            // wait for a region to be offered to this slot
            if (seen == free_word || seen == reserved_word ||
                (seen & joined_bit) != 0)
            {
                continue;
            }

            // Take part in the region, unless the calling thread withdrew
            // it: it stays alive until this thread leaves it again.
            std::uintptr_t offered = seen;
            if (!s.word.compare_exchange_strong(
                    offered, seen | joined_bit, std::memory_order_acq_rel))
            {
                seen = offered;
                unhandled = true;
                continue;
            }

            region& r = *reinterpret_cast<region*>(seen);
            std::size_t const share = s.share;

            // pass the wake-up on
            wake_workers(r, wake_tree_width * (worker_place(r, share) + 1));

            if (enter_region(r))
            {
                finish_share(r, r.function(r.body, *this, r, share) + 1);
            }

            // Leave the region, the calling thread waits for this. The slot
            // stays claimed until the region is done: the other shares may
            // still take items from its queue.
            s.word.store(reserved_word, std::memory_order_release);
            seen = reserved_word;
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
        r.slots.reserve(n);

        // claim the slots of the region
        std::uint32_t const caller = caller_slot();
        std::size_t const start = first % num_threads_;
        for (std::size_t share = 0; share != n; ++share)
        {
            auto const slot =
                static_cast<std::uint32_t>((start + share) % num_threads_);
            if (!claim(slot))
            {
                for (std::uint32_t const claimed : r.slots)
                {
                    release(claimed);
                }

                if (stopped_.load(std::memory_order_relaxed))
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "suspending_fork_join_executor::execute_region",
                        "the worker threads of this "
                        "suspending_fork_join_executor have exited, the "
                        "runtime is shutting down");
                }

                // protect against nested (or concurrent) use of the same
                // PUs of this executor instance
                HPX_THROW_EXCEPTION(hpx::error::bad_request,
                    "suspending_fork_join_executor::execute_region",
                    "this instance of suspending_fork_join_executor is used "
                    "in nested ways: the PUs of the region run another one");
            }

            r.slots.push_back(slot);
            if (slot == caller)
            {
                r.caller_share = share;
            }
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
        if (free_slots_.load(std::memory_order_relaxed) < n)
        {
            return false;
        }

        region r;
        r.function = f;
        r.body = body;
        r.size = size;
        r.slots.reserve(n);

        // the slot of the calling thread first, then any free ones
        std::uint32_t const caller = caller_slot();
        if (caller != no_slot && claim(caller))
        {
            r.caller_share = 0;
            r.slots.push_back(caller);
        }
        std::size_t const start = first % num_threads_;
        for (std::size_t i = 0; i != num_threads_ && r.slots.size() != n; ++i)
        {
            auto const slot =
                static_cast<std::uint32_t>((start + i) % num_threads_);
            if (slot != caller && claim(slot))
            {
                r.slots.push_back(slot);
            }
        }

        if (r.slots.size() != n)
        {
            for (std::uint32_t const claimed : r.slots)
            {
                release(claimed);
            }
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
        // statically
        r.dynamic = !queues_.empty() && n > 1 &&
            size <= (std::numeric_limits<std::uint32_t>::max)();
        if (r.dynamic)
        {
            for (std::size_t share = 0; share != n; ++share)
            {
                queues_[r.slots[share]].data_.reset(
                    static_cast<std::uint32_t>((share * size) / n),
                    static_cast<std::uint32_t>(((share + 1) * size) / n));
            }
        }

        // With dynamic scheduling the region is done once all of its
        // indices are, otherwise once all worker threads ran their share.
        std::size_t const workers = r.workers();
        r.remaining.store(
            r.dynamic ? size : workers, std::memory_order_relaxed);

        // Offer the region to the worker threads of its slots, the last
        // share first: a worker thread that sees the offer to its slot wakes
        // the worker threads of later shares only (see wake_workers), which
        // then must see their offers as well, or a worker thread that
        // suspends after it was woken too early would miss its region.
        auto const word = reinterpret_cast<std::uintptr_t>(&r);
        HPX_ASSERT((word & (joined_bit | reserved_word | stop_word)) == 0);
        for (std::size_t share = n; share-- != 0;)
        {
            if (share != r.caller_share)
            {
                slot_state& s = slots_[r.slots[share]].data_;
                s.share = share;
                s.word.store(word, std::memory_order_seq_cst);
            }
        }
        wake_workers(r, 0);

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
        }

        // Withdraw the region from the worker threads that didn't take part,
        // and wait for those that did to leave it: the region is on the
        // stack of this thread. The slots are freed only then, as the shares
        // may take items from the queues of the other slots until the region
        // is done.
        for (std::size_t share = 0; share != n; ++share)
        {
            if (share != r.caller_share)
            {
                std::atomic<std::uintptr_t>& w =
                    slots_[r.slots[share]].data_.word;
                std::uintptr_t expected = word;
                if (!w.compare_exchange_strong(
                        expected, reserved_word, std::memory_order_acq_rel))
                {
                    HPX_ASSERT(expected == (word | joined_bit) ||
                        expected == reserved_word);
                    wait_to_completion(
                        [&] {
                            return w.load(std::memory_order_acquire) !=
                                reserved_word;
                        },
                        "suspending_fork_join_executor::run_claimed_region");
                }
            }
        }
        for (std::uint32_t const slot : r.slots)
        {
            release(slot);
        }

        if (r.exception)
        {
            std::rethrow_exception(std::exchange(r.exception, {}));
        }
    }
}    // namespace hpx::execution::experimental::detail
