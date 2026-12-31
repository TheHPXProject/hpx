//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/threading_base/scheduler_tuner_driver.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <utility>

namespace hpx::threads::policies {

    namespace {

        // each worker reads the clock every this many calls of the polling
        // function (a round of its scheduling loop is much shorter than a
        // clock read)
        constexpr std::uint32_t tuner_check_interval = 64;
    }    // namespace

    scheduler_tuner_driver::scheduler_tuner_driver(scheduler_base& scheduler,
        tuned_scheduling_rules& rules, char const* name) noexcept
      : scheduler_(scheduler)
      , rules_(rules)
      , name_(name)
    {
    }

    scheduler_tuner_driver::~scheduler_tuner_driver()
    {
        scheduler_.remove_polling_function(&polling_);

        // the counts since the last update, for a tuner that has updates
        if (period_ticks_ != 0)
        {
            try
            {
                rules_.finish_tuner();
            }
            catch (...)
            {
                LTM_(error).format("{}: finishing the tuner failed: {}", name_,
                    hpx::get_error_what(std::current_exception()));
            }
        }
    }

    void scheduler_tuner_driver::set_tuner(
        std::unique_ptr<scheduler_tuner> tuner)
    {
        scheduler_.remove_polling_function(&polling_);
        period_ticks_ = 0;
        rules_.set_tuner(HPX_MOVE(tuner));

        // the tuner may have changed it in attach
        if (wake_one_max_size_ == scheduler_tuning_parameters::npos)
        {
            wake_one_max_size_ = rules_.parameters().find(
                "hpx.scheduler_policy.wake_one_max_size");
        }
        sync_wake_one_max_size();
        sync_polling_workers();

        // a tuner without an update period needs no updates
        auto const period = rules_.update_period();
        if (period.count() > 0)
        {
            // the period in ticks of the clock has to fit its range (see
            // deadline_after for the deadlines)
            using duration = std::chrono::steady_clock::duration;
            auto const longest =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    (duration::max) () / 2);
            if (period > longest)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "scheduler_tuner_driver::set_tuner",
                    "{}: the update period of the tuner is too long: {} ms "
                    "(at most {} ms)",
                    name_, period.count(), longest.count());
            }

            period_ticks_ =
                std::chrono::duration_cast<duration>(period).count();

            // the workers' first checks are spread evenly over the interval
            std::size_t const workers =
                (std::max) (rules_.counters().num_workers(), std::size_t(1));
            countdown_step_ = static_cast<std::uint32_t>(
                (std::max) (std::size_t(tuner_check_interval) / workers,
                    std::size_t(1)));

            state_.data_.next_update.store(
                deadline_after(std::chrono::steady_clock::now()
                        .time_since_epoch()
                        .count()),
                std::memory_order_relaxed);
            scheduler_.add_polling_function(&polling_);
        }
    }

    detail::polling_status scheduler_tuner_driver::poll(void* context) noexcept
    {
        // counted down per OS thread, nothing shared between the workers; 0
        // until the first call of the worker starts it (see first_countdown)
        static thread_local std::uint32_t countdown = 0;
        if (countdown > 1)
        {
            --countdown;
        }
        else
        {
            auto* const driver = static_cast<scheduler_tuner_driver*>(context);
            if (countdown == 0)
            {
                countdown = driver->first_countdown();
            }
            else
            {
                countdown = tuner_check_interval;
                driver->update_if_due();
            }
        }

        // never keeps a worker from backing off
        return detail::polling_status::idle;
    }

    std::uint32_t scheduler_tuner_driver::first_countdown() noexcept
    {
        // each worker's first check comes countdown_step_ calls after the one
        // of the worker that started before it
        std::uint32_t const offset = state_.data_.next_countdown.fetch_add(
            countdown_step_, std::memory_order_relaxed);
        return offset % tuner_check_interval + 1;
    }

    // The next deadline: a clock reading plus the period, or the largest tick
    // count if the sum doesn't fit (the clock doesn't promise that its readings
    // stay below any bound), which stops the updates.
    std::int64_t scheduler_tuner_driver::deadline_after(
        std::int64_t const now) const noexcept
    {
        constexpr auto largest = (std::numeric_limits<std::int64_t>::max)();
        return now > largest - period_ticks_ ? largest : now + period_ticks_;
    }

    void scheduler_tuner_driver::update_if_due() noexcept
    {
        std::int64_t const now =
            std::chrono::steady_clock::now().time_since_epoch().count();
        if (now < state_.data_.next_update.load(std::memory_order_relaxed))
        {
            return;
        }

        // one worker runs the update, the others go on
        bool expected = false;
        if (!state_.data_.updating.compare_exchange_strong(
                expected, true, std::memory_order_acquire))
        {
            return;
        }

        // another worker may have run this update between the check above and
        // the claim (or stopped the updates)
        if (now < state_.data_.next_update.load(std::memory_order_relaxed))
        {
            state_.data_.updating.store(false, std::memory_order_release);
            return;
        }

        state_.data_.next_update.store(
            deadline_after(now), std::memory_order_relaxed);
        try
        {
            rules_.update_tuner();
        }
        catch (...)
        {
            // an update that fails stops the updates, not the worker
            LTM_(error).format("{}: the update of the tuner failed, no more "
                               "updates: {}",
                name_, hpx::get_error_what(std::current_exception()));
            state_.data_.next_update.store(
                (std::numeric_limits<std::int64_t>::max)(),
                std::memory_order_relaxed);
        }

        // the tuner may have changed them (also before it failed)
        sync_wake_one_max_size();
        sync_polling_workers();
        state_.data_.updating.store(false, std::memory_order_release);
    }

    void scheduler_tuner_driver::set_up_polling_workers(
        thread_queue_init_parameters const& init, std::size_t const num_workers)
    {
        HPX_ASSERT(polling_workers_ == scheduler_tuning_parameters::npos);

        std::uint32_t const max_holders = static_cast<std::uint32_t>(std::clamp(
            (std::min) (num_workers, init.background_workers_), std::size_t(1),
            static_cast<std::size_t>(
                (std::numeric_limits<std::uint32_t>::max)())));
        polling_workers_synced_ =
            init.polling_workers_ == polling_workers::load ?
            static_cast<std::uint32_t>((std::min) (init.polling_count_,
                static_cast<std::size_t>(max_holders))) :
            0;
        polling_workers_ =
            rules_.parameters().add("hpx.polling_workers", std::uint32_t(0),
                max_holders, /*per_worker*/ false, polling_workers_synced_);

        // a configured load=k with more holders than allowed starts at the
        // most allowed: the role and the setting agree from the start
        if (polling_workers_synced_ != 0)
        {
            scheduler_.set_polling_workers(
                polling_workers::load, polling_workers_synced_);
        }

        rules_.watch_polling_role(
            scheduler_.get_polling_role_holders(),
            [](void const* scheduler) noexcept {
                return static_cast<scheduler_base const*>(scheduler)
                    ->get_polling_role_polls();
            },
            static_cast<scheduler_base const*>(&scheduler_));
    }

    void scheduler_tuner_driver::sync_polling_workers() noexcept
    {
        if (polling_workers_ == scheduler_tuning_parameters::npos)
        {
            return;
        }

        auto const value =
            rules_.parameters().get<std::uint32_t>(polling_workers_);
        if (value == polling_workers_synced_)
        {
            return;
        }

        polling_workers_synced_ = value;
        if (value == 0)
        {
            scheduler_.set_polling_workers(polling_workers::all);
        }
        else
        {
            scheduler_.set_polling_workers(polling_workers::load, value);
        }
    }

    void scheduler_tuner_driver::sync_wake_one_max_size() noexcept
    {
        // the scheduler keeps a copy of the setting only if it wakes up
        // workers itself (see scheduler_base::wakes_up_for)
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        if (wake_one_max_size_ != scheduler_tuning_parameters::npos)
        {
            scheduler_.set_wake_one_max_size(static_cast<threads::task_size>(
                rules_.parameters().get<std::uint32_t>(wake_one_max_size_)));
        }
#endif
    }
}    // namespace hpx::threads::policies
