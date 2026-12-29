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
        /// takes of the role that found no holder (v)
        std::uint64_t vacancies = 0;
        /// the updates in the window
        std::uint32_t samples = 0;
        /// the updates at which at least k workers held the role
        std::uint32_t saturated = 0;
    };

    /// The margins, per update: in takes per holder, below low the holders
    /// are rarely pulled away, and high is what one holder can take (low <
    /// high); above vacant vacancies the role is empty too often.
    HPX_CXX_CORE_EXPORT struct polling_rule_margins
    {
        double low = 10.0;
        double high = 40.0;
        double vacant = 10.0;
    };

    /// A tuner part (see scheduler_tuner_part) that sets k of load=k, the
    /// most workers that hold the polling role at once (hpx.polling_workers,
    /// see scheduler_base::set_polling_workers), from how often the holders
    /// are pulled away. Registered as "polling-rule" (see
    /// the entries of hpx.scheduler_tuner.polling-rule).
    ///
    /// It starts at the k of a load=k configuration, otherwise at 1, and
    /// raises k up to the workers that do background work (the pool size,
    /// or fewer with hpx.max_background_threads), or
    /// hpx.scheduler_tuner.polling-rule.max.
    /// With the part, the rule decides k whatever hpx.polling_workers chose;
    /// it never chooses all or the first N workers.
    ///
    /// Every update it reads, from the counters only (no clock, nothing on
    /// the hot path): the takes of the role since the last update (h, a
    /// holder gives the role back when it finds a task or before it sleeps),
    /// the takes among them that found no holder (v, the vacancies: each
    /// ended a time in which no worker polled), the sleeps (z, step counter
    /// going_to_sleep), and the holders at the update (s). It sums them over
    /// a window of updates and decides once per window (see
    /// derive_polling_k), then starts the next window.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT polling_rule_tuner final
      : public scheduler_tuner_part
    {
    public:
        using window = polling_rule_window;
        using margins = polling_rule_margins;

        /// period: how often the part updates; updates: the updates in a
        /// window; max_k: the largest k it chooses (0: as many as the
        /// workers that do background work).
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

        /// The k after a window w at k, at most k_max. With W = w.samples,
        /// it raises k by one when vacancies > W * vacant: the role was
        /// empty so often that the network went unpolled. Otherwise, with
        /// h_eff = takes - sleeps (at least 0: a holder releases before it
        /// sleeps, so those takes aren't network work), if the holders were
        /// saturated (at least k of them in at least three quarters of the
        /// updates), it lowers k to max(ceil(k / 2), ceil(h_eff / (W *
        /// high))) when h_eff < k * W * low. Otherwise k stays: with fewer
        /// idle workers than k, k limits nothing.
        [[nodiscard]] static std::uint32_t derive_polling_k(window const& w,
            std::uint32_t k, std::uint32_t k_max, margins m) noexcept;

    private:
        std::chrono::milliseconds const period_;
        std::uint32_t const updates_;
        std::uint32_t const max_k_;
        margins const margins_;

        std::size_t polling_workers_ = scheduler_tuning_parameters::npos;
        std::uint32_t k_max_ = 1;

        // the readings at the last update, none before the first
        std::uint32_t last_takes_ = 0;
        std::uint32_t last_sleeps_ = 0;
        std::uint16_t last_vacancies_ = 0;
        bool first_ = true;

        window window_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
