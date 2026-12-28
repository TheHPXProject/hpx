//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/tuners/polling_rule_tuner.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace hpx::threads::policies {

    polling_rule_tuner::polling_rule_tuner(
        std::chrono::milliseconds const period, std::uint32_t const updates,
        margins const m, std::uint32_t const max_k)
      : period_(period)
      , updates_(updates)
      , margins_(m)
      , max_k_(max_k)
    {
        HPX_ASSERT(period.count() > 0 && updates > 0 && m.low >= 0.0 &&
            m.low < m.high);
    }

    std::span<std::string_view const> polling_rule_tuner::settings()
        const noexcept
    {
        static constexpr std::string_view names[] = {"hpx.polling_workers"};
        return names;
    }

    void polling_rule_tuner::attach(scheduler_tuning_parameters& parameters)
    {
        // only the tuned scheduler has the setting
        polling_workers_ = parameters.find("hpx.polling_workers");
        if (polling_workers_ == scheduler_tuning_parameters::npos)
            return;

        // the pool size at most (one holder per worker), at least 1
        std::uint32_t const pool = static_cast<std::uint32_t>(
            (std::max) (parameters.num_workers(), std::size_t(1)));
        k_max_ = max_k_ == 0 ? pool : (std::min) (max_k_, pool);

        // start at load=k as configured, else at the largest k (all: 0)
        std::uint32_t const configured =
            parameters.get<std::uint32_t>(polling_workers_);
        parameters.set_all(polling_workers_,
            configured == 0 ? k_max_ : (std::min) (configured, k_max_));
    }

    std::chrono::milliseconds polling_rule_tuner::period() const
    {
        return polling_workers_ == scheduler_tuning_parameters::npos ?
            std::chrono::milliseconds(0) :
            period_;
    }

    void polling_rule_tuner::update(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters& parameters)
    {
        if (polling_workers_ == scheduler_tuning_parameters::npos ||
            !counters.has_polling_role())
        {
            return;
        }

        // the counters wrap around: the differences are taken as
        // std::uint32_t
        std::uint32_t const takes = counters.polling_role_takes();
        std::uint32_t const sleeps =
            counters.get_step_total(scheduler_step_counter::going_to_sleep);
        std::uint32_t const ended = static_cast<std::uint32_t>(
            counters.get_step_total(scheduler_step_counter::spin_found_work) +
            counters.get_step_total(scheduler_step_counter::woken_up) +
            counters.get_step_total(
                scheduler_step_counter::sentinel_found_work) +
            counters.get_step_total(scheduler_step_counter::rounds_found_work));

        // the first update only reads: the counts since the start include
        // the startup of the runtime
        if (first_)
        {
            first_ = false;
            last_takes_ = takes;
            last_sleeps_ = sleeps;
            last_ended_ = ended;
            return;
        }

        std::uint32_t const k = parameters.get<std::uint32_t>(polling_workers_);
        window_.takes += static_cast<std::uint32_t>(takes - last_takes_);
        window_.sleeps += static_cast<std::uint32_t>(sleeps - last_sleeps_);
        window_.ended += static_cast<std::uint32_t>(ended - last_ended_);
        ++window_.samples;
        if (counters.polling_role_holders() >= k)
        {
            ++window_.saturated;
        }
        last_takes_ = takes;
        last_sleeps_ = sleeps;
        last_ended_ = ended;

        if (window_.samples < updates_)
            return;

        std::uint32_t const next =
            derive_polling_k(window_, k, k_max_, margins_);
        window_ = window{};
        if (next != k)
        {
            parameters.set_all(polling_workers_, next);
        }
    }

    std::uint32_t polling_rule_tuner::derive_polling_k(window const& w,
        std::uint32_t const k, std::uint32_t const k_max,
        margins const m) noexcept
    {
        if (w.samples == 0 || k == 0)
            return k;

        // at least k holders in at least three quarters of the updates
        bool const saturated =
            std::uint64_t(w.saturated) * 4 >= std::uint64_t(w.samples) * 3;
        if (!saturated)
            return k;

        auto const h_eff =
            static_cast<double>(w.takes > w.sleeps ? w.takes - w.sleeps : 0);
        double const updates = static_cast<double>(w.samples);

        // the holders are rarely pulled away: most of them poll and find
        // nothing, which costs contention in the parcelports
        if (k > 1 && h_eff < k * updates * m.low)
        {
            auto const need = static_cast<std::uint32_t>(
                std::ceil(h_eff / (updates * m.high)));
            return (std::max) ((k + 1) / 2, need);
        }

        // every holder keeps being pulled away, and other workers go idle as
        // well
        if (k < k_max && h_eff > k * updates * m.high &&
            static_cast<double>(w.ended) > h_eff)
        {
            return k + 1;
        }
        return k;
    }
}    // namespace hpx::threads::policies
