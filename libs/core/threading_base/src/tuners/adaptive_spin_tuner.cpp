//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/tuners/adaptive_spin_tuner.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace hpx::threads::policies {

    namespace {
        // the updates within max_age, at least one (0: none)
        std::uint32_t updates_within(std::chrono::milliseconds const max_age,
            std::chrono::milliseconds const period) noexcept
        {
            if (max_age.count() <= 0 || period.count() <= 0)
                return 0;
            return static_cast<std::uint32_t>(
                (std::max) (max_age.count() / period.count(), std::int64_t(1)));
        }
    }    // namespace

    adaptive_spin_tuner::adaptive_spin_tuner(
        std::chrono::milliseconds const period, float const wake_cost,
        float const spin_weight, std::chrono::milliseconds const max_age)
      : period_(period)
      , wake_cost_(wake_cost)
      , spin_weight_(spin_weight)
      , max_age_updates_(updates_within(max_age, period))
    {
        HPX_ASSERT(period.count() > 0 && wake_cost >= 0.0f &&
            spin_weight >= 0.0f && max_age.count() >= 0);
    }

    void adaptive_spin_tuner::attach(scheduler_tuning_parameters& parameters)
    {
        // the setting exists only with HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF;
        // without it there is nothing to tune
        spin_time_ = parameters.find("hpx.min_idle_backoff_time");
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        std::size_t const num_workers = parameters.num_workers();
        worker_wake_cost_.resize(num_workers);
        for (std::size_t w = 0; w != num_workers; ++w)
        {
            // the configured spin time is how long a sleep lasts at least
            worker_wake_cost_[w] = wake_cost_ > 0.0f ?
                wake_cost_ :
                (std::max) (parameters.get<float>(w, spin_time_), 1.0f);
        }
        periods_.assign(num_workers, periods_type{});
        last_.assign(num_workers, readings_type{});
        fresh_.assign(num_workers, 0);
        age_.assign(num_workers, 0);
    }

    std::chrono::milliseconds adaptive_spin_tuner::update_period() const
    {
        return spin_time_ == scheduler_tuning_parameters::npos ?
            std::chrono::milliseconds(0) :
            period_;
    }

    double adaptive_spin_tuner::spin_cost(
        std::span<std::uint32_t const> const periods, std::uint32_t const steps,
        float const wake_cost, float const spin_weight) noexcept
    {
        // a spin of steps steps lasts 1 + 2 + ... + 2^(steps-1) us
        double const spin = std::ldexp(1.0, static_cast<int>(steps)) - 1.0;
        double cost = 0.0;
        for (std::size_t i = 0; i != periods.size(); ++i)
        {
            auto const n = static_cast<std::uint32_t>(i + 1);
            if (n <= steps)
            {
                // ended within the spin, after 2^(n-1) - 1 to 2^n - 1 us
                double const length =
                    1.5 * std::ldexp(1.0, static_cast<int>(n - 1)) - 1.0;
                cost += periods[i] * static_cast<double>(spin_weight) * length;
            }
            else
            {
                // a timed wait in each step after the spin, or one long one
                // without a spin
                double const waits =
                    steps == 0 ? 1.0 : static_cast<double>(n - steps);
                cost += periods[i] *
                    (static_cast<double>(spin_weight) * spin +
                        waits * static_cast<double>(wake_cost));
            }
        }
        return cost;
    }

    std::uint32_t adaptive_spin_tuner::cheapest_spin_steps(
        std::span<std::uint32_t const> const periods, float const wake_cost,
        float const spin_weight, std::uint32_t const max_steps) noexcept
    {
        std::uint32_t best = 0;
        double best_cost = spin_cost(periods, 0, wake_cost, spin_weight);
        for (std::uint32_t steps = 1; steps <= max_steps; ++steps)
        {
            double const cost =
                spin_cost(periods, steps, wake_cost, spin_weight);
            if (cost < best_cost)
            {
                best = steps;
                best_cost = cost;
            }
        }
        return best;
    }

    std::uint32_t adaptive_spin_tuner::steps_of_spin_time(
        float const spin_time) noexcept
    {
        // step i lasts 2^i us and is spun if that is shorter than spin_time
        std::uint32_t steps = 0;
        while (steps < 31 &&
            std::ldexp(1.0, static_cast<int>(steps)) <
                static_cast<double>(spin_time))
        {
            ++steps;
        }
        return steps;
    }

    float adaptive_spin_tuner::spin_time_of_steps(
        std::uint32_t const steps) noexcept
    {
        // the steps before the first one of 2^steps us
        return static_cast<float>(std::ldexp(1.0, static_cast<int>(steps)));
    }

    void adaptive_spin_tuner::update(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters& parameters)
    {
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        std::size_t const num_workers =
            (std::min) (parameters.num_workers(), counters.num_workers());
        for (std::size_t w = 0; w != num_workers; ++w)
        {
            // The periods that ended in each step since the last update: a
            // spin through the step found work, a notification woke up the
            // worker sleeping through it, or the worker spun through it as
            // the sentinel and found work (as a sleeping worker would have
            // been woken up). Added to the earlier ones, which are halved at
            // every update, or with a maximum age once the worker has
            // min_periods new ones or max_age has passed (below); the
            // counters wrap around, their difference doesn't.
            auto& periods = periods_[w];
            auto& last = last_[w];
            bool const halve_now = max_age_updates_ == 0;
            std::uint64_t seen = 0;
            std::uint64_t added = 0;
            for (std::size_t i = 0; i != scheduler_tuning_counters::steps; ++i)
            {
                std::uint32_t const found = counters.get_step(
                    w, scheduler_step_counter::spin_found_work, i);
                std::uint32_t const woken =
                    counters.get_step(w, scheduler_step_counter::woken_up, i);
                std::uint32_t const sentinel = counters.get_step(
                    w, scheduler_step_counter::sentinel_found_work, i);
                std::uint32_t const fresh =
                    static_cast<std::uint32_t>(found - last[0][i]) +
                    static_cast<std::uint32_t>(woken - last[1][i]) +
                    static_cast<std::uint32_t>(sentinel - last[2][i]);
                periods[i] = (halve_now ? periods[i] >> 1 : periods[i]) + fresh;
                last[0][i] = found;
                last[1][i] = woken;
                last[2][i] = sentinel;
                seen += periods[i];
                added += fresh;
            }

            if (halve_now)
            {
                if (seen >= min_periods)
                    decide_spin(w, periods, parameters);
                continue;
            }

            // with a maximum age: decide once min_periods new periods were
            // collected, then halve; halve without a decision once max_age
            // has passed
            fresh_[w] += added;
            ++age_[w];
            bool const decide = fresh_[w] >= min_periods;
            if (decide)
                decide_spin(w, periods, parameters);
            if (decide || age_[w] >= max_age_updates_)
            {
                for (auto& p : periods)
                    p >>= 1;
                fresh_[w] = 0;
                age_[w] = 0;
            }
        }
    }

    void adaptive_spin_tuner::decide_spin(std::size_t const w,
        periods_type const& periods, scheduler_tuning_parameters& parameters)
    {
        std::uint32_t const current =
            steps_of_spin_time(parameters.get<float>(w, spin_time_));
        std::uint32_t const best =
            cheapest_spin_steps(periods, worker_wake_cost_[w], spin_weight_);
        if (best == current)
            return;

        // move only for a clear gain, so that noise doesn't make the spin
        // time flip between two values
        double const current_cost =
            spin_cost(periods, (std::min) (current, max_spin_steps),
                worker_wake_cost_[w], spin_weight_);
        double const best_cost =
            spin_cost(periods, best, worker_wake_cost_[w], spin_weight_);
        if (best_cost < 0.95 * current_cost)
        {
            parameters.set<float>(w, spin_time_, spin_time_of_steps(best));
        }
    }
}    // namespace hpx::threads::policies
