//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
#include <hpx/collectives/detail/engine/shm_state.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace hpx::collectives::detail {

    namespace {
        using hpx::threads::policies::detail::polling_status;
        using operation = std::shared_ptr<shm_op_base>;
        using phase = shm_op_base::phase;

        struct progress_state
        {
            std::mutex mtx;
            std::vector<operation> active;
            std::atomic<std::size_t> active_count{0};
            std::size_t cursor = 0;
            std::size_t generation = 0;
            std::size_t registered = SIZE_MAX;
            hpx::threads::thread_pool_base* pool = nullptr;
        };

        progress_state& progress()
        {
            static progress_state state;
            return state;
        }

        void erase_op(progress_state& state, std::size_t i) noexcept
        {
            state.active[i].swap(state.active.back());
            state.active.pop_back();
            state.active_count.store(
                state.active.size(), std::memory_order_relaxed);
        }

        void remove_shm_op(shm_op_base const* op) noexcept
        {
            auto& state = progress();
            std::lock_guard lock(state.mtx);
            auto const it =
                std::find_if(state.active.begin(), state.active.end(),
                    [op](operation const& p) { return p.get() == op; });
            if (it != state.active.end())
            {
                erase_op(
                    state, static_cast<std::size_t>(it - state.active.begin()));
            }
        }

        void fail_shutdown(operation const& op) noexcept
        {
            try
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status, "shm_progress",
                    "HPX runtime is shutting down");
            }
            catch (...)
            {
                op->fail(std::current_exception());
            }
            op->phase_.store(phase::finished, std::memory_order_release);
            op->completed_.store(true, std::memory_order_release);
        }

        bool ready(shm_op_base& op) noexcept
        {
            return op.wake_requested_.load(std::memory_order_acquire) ||
                op.is_ready();
        }

        void drive_shm_op(operation op) noexcept
        {
            // Bound consecutive advances even for a continuously ready op.
            constexpr unsigned budget = 16;
            for (unsigned pass = 0; pass != budget; ++pass)
            {
                auto expected = phase::waiting;
                if (!op->phase_.compare_exchange_strong(
                        expected, phase::running, std::memory_order_acq_rel))
                {
                    return;    // cancelled while queued
                }

                op->wake_requested_.exchange(false, std::memory_order_acquire);
                bool done = false;
                try
                {
                    done = op->advance();
                }
                catch (...)
                {
                    op->fail(std::current_exception());
                    done = true;
                }
                if (done)
                {
                    op->phase_.store(
                        phase::finished, std::memory_order_release);
                    op->completed_.store(true, std::memory_order_release);
                    remove_shm_op(op.get());
                    return;
                }

                expected = phase::running;
                if (!op->phase_.compare_exchange_strong(
                        expected, phase::waiting, std::memory_order_acq_rel))
                {
                    fail_shutdown(op);
                    return;
                }

                // Pair with the notifier's exchange even if it found us
                // scheduled. A plain release store can miss that wakeup.
                op->scheduled_.exchange(false, std::memory_order_acq_rel);
                if (pass + 1 == budget || !ready(*op) ||
                    op->scheduled_.exchange(true, std::memory_order_acq_rel))
                {
                    return;
                }
            }
        }

        void launch(operation const& op) noexcept
        {
            try
            {
                hpx::threads::thread_init_data data(
                    hpx::threads::make_thread_function_nullary(
                        &drive_shm_op, op),
                    "collectives::shm_progress");
                hpx::threads::register_thread(data);
            }
            catch (...)
            {
                // A scheduler callback must never execute user failure code.
                // Leave the operation runnable for another worker to retry.
                op->wake_requested_.store(true, std::memory_order_release);
                op->scheduled_.store(false, std::memory_order_release);
            }
        }

        std::size_t registered_work_count(void*) noexcept
        {
            return progress().active_count.load(std::memory_order_relaxed);
        }

        polling_status registered_poll(void*)
        {
            if (registered_work_count(nullptr) == 0)
            {
                return polling_status::idle;
            }
            auto& state = progress();
            std::unique_lock lock(state.mtx, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return polling_status::idle;
            }

            std::array<operation, 16> batch{};
            std::size_t count = 0;
            auto const limit =
                (std::min) (state.active.size(), std::size_t{64});
            for (std::size_t i = 0; i != limit && count < batch.size(); ++i)
            {
                if (state.cursor >= state.active.size())
                {
                    state.cursor = 0;
                }
                auto const& op = state.active[state.cursor];
                if (op->completed_.load(std::memory_order_acquire))
                {
                    erase_op(state, state.cursor);
                    continue;
                }
                ++state.cursor;
                if (!op->scheduled_.load(std::memory_order_relaxed) &&
                    ready(*op) &&
                    !op->scheduled_.exchange(true, std::memory_order_acq_rel))
                {
                    batch[count++] = op;
                }
            }
            lock.unlock();
            for (std::size_t i = 0; i != count; ++i)
            {
                launch(batch[i]);
            }
            return registered_work_count(nullptr) != 0 ? polling_status::busy :
                                                         polling_status::idle;
        }

        constexpr hpx::threads::policies::detail::polling_function
            polling_function{&registered_poll, &registered_work_count, nullptr};

        void on_runtime_exit()
        {
            auto& state = progress();
            std::vector<operation> stranded;
            {
                std::lock_guard lock(state.mtx);
                if (state.pool)
                {
                    state.pool->get_scheduler()->remove_polling_function(
                        &polling_function);
                    state.pool = nullptr;
                }
                ++state.generation;
                state.active.swap(stranded);
                state.cursor = 0;
                state.active_count.store(0, std::memory_order_relaxed);
            }
            for (auto const& op : stranded)
            {
                // A running driver owns failure delivery until advance returns.
                auto previous = op->phase_.load(std::memory_order_acquire);
                while (previous == phase::waiting || previous == phase::running)
                {
                    if (op->phase_.compare_exchange_strong(previous,
                            phase::stopping, std::memory_order_acq_rel))
                    {
                        if (previous == phase::waiting)
                        {
                            fail_shutdown(op);
                        }
                        break;
                    }
                }
            }
        }

        // Called under the same mutex as insertion and runtime teardown.
        void ensure_polling(progress_state& state)
        {
            if (!hpx::get_runtime_ptr() || hpx::is_stopped())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "register_shm_op", "no running HPX runtime");
            }
            if (state.registered == state.generation)
            {
                return;
            }

            auto& pool = hpx::resource::get_thread_pool(0);
            auto* scheduler = pool.get_scheduler();
            scheduler->add_polling_function(&polling_function);
            try
            {
                if (!hpx::register_on_exit(&on_runtime_exit) ||
                    hpx::is_stopped())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "register_shm_op", "HPX runtime is stopping");
                }
            }
            catch (...)
            {
                scheduler->remove_polling_function(&polling_function);
                throw;
            }
            state.pool = &pool;
            state.registered = state.generation;
        }
    }    // namespace

    void register_shm_op(std::shared_ptr<shm_op_base> op)
    {
        auto& state = progress();
        {
            std::lock_guard lock(state.mtx);
            if (!op ||
                op->phase_.load(std::memory_order_relaxed) != phase::initial)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "register_shm_op", "expected a new SHM operation");
            }
            ensure_polling(state);
            state.active.push_back(op);
            op->scheduled_.store(true, std::memory_order_relaxed);
            op->phase_.store(phase::waiting, std::memory_order_release);
            state.active_count.store(
                state.active.size(), std::memory_order_relaxed);
        }
        launch(op);
    }

    void notify_shm_op(std::shared_ptr<shm_op_base> const& op) noexcept
    {
        op->wake_requested_.store(true, std::memory_order_release);
        if (op->phase_.load(std::memory_order_acquire) != phase::initial &&
            !op->completed_.load(std::memory_order_acquire) &&
            !op->scheduled_.exchange(true, std::memory_order_acq_rel))
        {
            launch(op);
        }
    }
}    // namespace hpx::collectives::detail

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
#endif    // !HPX_COMPUTE_DEVICE_CODE
