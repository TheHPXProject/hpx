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
        margins const m, std::uint32_t const max_k,
        std::uint32_t const lower_after)
      : period_(period)
      , updates_(updates)
      , max_k_(max_k)
      , margins_(m)
      , lower_after_(lower_after)
    {
        HPX_ASSERT(period.count() > 0 && updates > 0 && m.busy >= 0.0 &&
            m.busy < m.free && m.target >= 0.0 && lower_after > 0);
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

        // as many holders as the setting allows at most: the workers that do
        // background work (one holder per worker), at least 1
        std::uint32_t const holders =
            (std::max) (parameters.info(polling_workers_)
                            .max_value.as<std::uint32_t>(),
                static_cast<std::uint32_t>(1));
        k_max_ = max_k_ == 0 ? holders : (std::min) (max_k_, holders);

        // start at load=k as configured, else at 1 (all: 0): the rule raises
        // k where the holders poll too rarely
        std::uint32_t const configured =
            parameters.get<std::uint32_t>(polling_workers_);
        parameters.set_all(polling_workers_,
            configured == 0 ? 1 : (std::min) (configured, k_max_));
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

        // the counter wraps around: the difference is taken in its own width
        std::uint32_t const polls = counters.polling_role_polls();

        // the first update only reads: the counts since the start include
        // the startup of the runtime
        if (first_)
        {
            first_ = false;
            last_polls_ = polls;
            last_holders_ = counters.polling_role_holders();
            return;
        }

        std::uint32_t const k = parameters.get<std::uint32_t>(polling_workers_);
        std::uint32_t const holders = counters.polling_role_holders();
        window_.polls += static_cast<std::uint32_t>(polls - last_polls_);
        window_.holders += holders;
        ++window_.samples;
        if (holders >= k)
        {
            ++window_.saturated;
        }
        // compared with the update before, also at a window's first update:
        // its polls are those since the last update of the window before
        if (holders < last_holders_)
        {
            ++window_.dropped;
        }
        last_polls_ = polls;
        last_holders_ = holders;

        if (window_.samples < updates_)
            return;

        // a free holder polls as often as the network lets it: the most
        // polls per holder and update seen, in windows with a holder and
        // without fewer holders at an update than at the one before (there
        // the polls of a holder that released the role count without it;
        // more holders count polls for holders that didn't make them, which
        // the most seen leaves alone)
        if (window_.holders != 0 && window_.dropped == 0)
        {
            free_polls_ = (std::max) (free_polls_,
                static_cast<double>(window_.polls) /
                    static_cast<double>(window_.holders));
        }

        std::uint32_t next =
            derive_polling_k(window_, k, k_max_, margins_, free_polls_);
        window_ = window{};

        // a lower only after lower_after windows in a row asked for one
        if (next < k && ++lower_windows_ < lower_after_)
        {
            next = k;
        }
        else
        {
            lower_windows_ = 0;
        }
        if (next != k)
        {
            parameters.set_all(polling_workers_, next);
        }
    }

    std::uint32_t polling_rule_tuner::derive_polling_k(window const& w,
        std::uint32_t const k, std::uint32_t const k_max, margins const m,
        double const f) noexcept
    {
        if (w.samples == 0 || k == 0)
            return k;

        // at least k holders in at least three quarters of the updates
        bool const saturated = static_cast<std::uint64_t>(w.saturated) * 4 >=
            static_cast<std::uint64_t>(w.samples) * 3;
        if (!saturated || w.holders == 0 || !(f > 0.0))
            return k;

        // the polls per update, and per update and holder
        double const polls =
            static_cast<double>(w.polls) / static_cast<double>(w.samples);
        double const per_holder =
            static_cast<double>(w.polls) / static_cast<double>(w.holders);
        double const target = m.target * f;

        // the holders' tasks keep them from polling, and together they poll
        // too rarely: as many holders as poll often enough together at the
        // polls of each now
        if (k < k_max && per_holder < m.busy * f && polls < target)
        {
            double const need = per_holder > 0.0 ?
                std::ceil(target / per_holder) :
                static_cast<double>(k_max);
            return static_cast<std::uint32_t>(std::clamp(
                need, static_cast<double>(k + 1), static_cast<double>(k_max)));
        }

        // the holders wait for the network, or one fewer still polls often
        // enough: one holder fewer (less contention in the parcelports)
        if (k > 1 &&
            (per_holder >= m.free * f ||
                polls * static_cast<double>(k - 1) >=
                    target * static_cast<double>(k)))
        {
            return k - 1;
        }
        return k;
    }
}    // namespace hpx::threads::policies
