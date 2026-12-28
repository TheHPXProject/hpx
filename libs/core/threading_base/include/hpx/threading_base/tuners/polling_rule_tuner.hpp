//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file polling_rule_tuner.hpp
/// \brief The tuner part that decides how many workers may hold the polling
///        role at once (hpx.polling_workers), registered as "polling-rule".

#pragma once

#include <hpx/config.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <span>
#include <string_view>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// What the rule sees in a window of updates.
    HPX_CXX_CORE_EXPORT struct polling_rule_window
    {
        /// takes of the role (h)
        std::uint64_t takes = 0;
        /// sleeps of the workers (z)
        std::uint64_t sleeps = 0;
        /// idle periods that ended with work (e)
        std::uint64_t ended = 0;
        /// the updates in the window
        std::uint32_t samples = 0;
        /// the updates at which at least k workers held the role
        std::uint32_t saturated = 0;
    };

    /// The margins, in takes per holder per update: below low the holders
    /// are rarely pulled away, above high they keep being pulled away
    /// (low < high).
    HPX_CXX_CORE_EXPORT struct polling_rule_margins
    {
        double low = 10.0;
        double high = 40.0;
    };

    /// A tuner part (see scheduler_tuner_part) that sets k of load=k, the
    /// most workers that hold the polling role at once (hpx.polling_workers,
    /// see scheduler_base::set_polling_workers), from how often the holders
    /// are pulled away. Registered as "polling-rule" (see
    /// hpx.scheduler_tuner.polling_period and the other polling_ entries).
    ///
    /// It starts at the k of a load=k configuration, otherwise at the most
    /// it allows (the pool size, or hpx.scheduler_tuner.polling_max), which
    /// polls like all: every idle worker takes the role. With the part, the
    /// rule decides k whatever hpx.polling_workers chose; it never chooses
    /// all or the first N workers.
    ///
    /// Every update it reads, from the counters only (no clock, nothing on
    /// the hot path): the takes of the role since the last update (h, a
    /// holder gives the role back when it finds a task or before it sleeps),
    /// the sleeps (z, step counter going_to_sleep), the idle periods that
    /// ended with work (e, the step counters spin_found_work, woken_up,
    /// sentinel_found_work and rounds_found_work), and the holders at the
    /// update (s). It sums them over a window of updates and decides once
    /// per window (see derive_polling_k), then starts the next window.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT polling_rule_tuner final
      : public scheduler_tuner_part
    {
    public:
        using window = polling_rule_window;
        using margins = polling_rule_margins;

        /// period: how often the part updates; updates: the updates in a
        /// window; max_k: the largest k it chooses (0: the pool size).
        polling_rule_tuner(std::chrono::milliseconds period,
            std::uint32_t updates = 4, margins m = margins{},
            std::uint32_t max_k = 0);

        [[nodiscard]] std::string_view name() const noexcept override
        {
            return "polling-rule";
        }

        /// hpx.polling_workers.
        [[nodiscard]] std::span<std::string_view const> settings()
            const noexcept override;

        void attach(scheduler_tuning_parameters& parameters) override;

        /// The given period, or none if the scheduler has no
        /// hpx.polling_workers.
        [[nodiscard]] std::chrono::milliseconds period() const override;

        void update(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters& parameters) override;

        /// The k after a window w at k, at most k_max. With h_eff = takes -
        /// sleeps (at least 0: a holder releases before it sleeps, so those
        /// takes aren't network work) and W = w.samples: if the holders were
        /// saturated (at least k of them in at least three quarters of the
        /// updates), it lowers k to max(ceil(k / 2), ceil(h_eff / (W *
        /// high))) when h_eff < k * W * low, and raises it by one when h_eff
        /// > k * W * high and more idle periods ended than h_eff (workers
        /// beyond the holders go idle too). Otherwise k stays: with fewer
        /// idle workers than k, k limits nothing.
        [[nodiscard]] static std::uint32_t derive_polling_k(window const& w,
            std::uint32_t k, std::uint32_t k_max, margins m) noexcept;

    private:
        std::chrono::milliseconds const period_;
        std::uint32_t const updates_;
        margins const margins_;
        std::uint32_t const max_k_;

        std::size_t polling_workers_ = scheduler_tuning_parameters::npos;
        std::uint32_t k_max_ = 1;

        // the readings at the last update, none before the first
        bool first_ = true;
        std::uint32_t last_takes_ = 0;
        std::uint32_t last_sleeps_ = 0;
        std::uint32_t last_ended_ = 0;

        window window_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
