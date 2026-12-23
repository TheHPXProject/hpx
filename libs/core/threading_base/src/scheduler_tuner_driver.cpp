//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/threading_base/scheduler_tuner_driver.hpp>

#include <chrono>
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
    }

    void scheduler_tuner_driver::set_tuner(
        std::unique_ptr<scheduler_tuner> tuner)
    {
        scheduler_.remove_polling_function(&polling_);
        rules_.set_tuner(HPX_MOVE(tuner));

        // the tuner may have changed it in attach
        if (wake_one_max_size_ == scheduler_tuning_parameters::npos)
        {
            wake_one_max_size_ = rules_.parameters().find(
                "hpx.scheduler_policy.wake_one_max_size");
        }
        sync_wake_one_max_size();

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
            next_update_.store(deadline_after(std::chrono::steady_clock::now()
                                       .time_since_epoch()
                                       .count()),
                std::memory_order_relaxed);
            scheduler_.add_polling_function(&polling_);
        }
    }

    detail::polling_status scheduler_tuner_driver::poll(void* context) noexcept
    {
        // counted per OS thread, nothing shared between the workers
        static thread_local std::uint32_t calls = 0;
        if (++calls >= tuner_check_interval)
        {
            calls = 0;
            static_cast<scheduler_tuner_driver*>(context)->update_if_due();
        }

        // never keeps a worker from backing off
        return detail::polling_status::idle;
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
        if (now < next_update_.load(std::memory_order_relaxed))
        {
            return;
        }

        // one worker runs the update, the others go on
        bool expected = false;
        if (!updating_.compare_exchange_strong(
                expected, true, std::memory_order_acquire))
        {
            return;
        }

        // another worker may have run this update between the check above and
        // the claim (or stopped the updates)
        if (now < next_update_.load(std::memory_order_relaxed))
        {
            updating_.store(false, std::memory_order_release);
            return;
        }

        next_update_.store(deadline_after(now), std::memory_order_relaxed);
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
            next_update_.store((std::numeric_limits<std::int64_t>::max)(),
                std::memory_order_relaxed);
        }

        // the tuner may have changed it (also before it failed)
        sync_wake_one_max_size();
        updating_.store(false, std::memory_order_release);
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
