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
        /// polls of the network by the holders of the role (p)
        std::uint64_t polls = 0;
        /// the holders at each update, summed (s)
        std::uint64_t holders = 0;
        /// the updates in the window
        std::uint32_t samples = 0;
        /// the updates at which at least k workers held the role
        std::uint32_t saturated = 0;
        /// the updates at which fewer workers held the role than at the
        /// update before (the window's first one compared with the last of
        /// the window before)
        std::uint32_t dropped = 0;
    };

    /// The margins, in polls per update of a free holder (f, one that runs
    /// no tasks): below busy f per holder the holders are kept from polling
    /// by their tasks, at free f or more they wait for the network (busy <
    /// free); target f is how often the holders together should poll.
    HPX_CXX_CORE_EXPORT struct polling_rule_margins
    {
        double busy = 0.75;
        double free = 0.9;
        double target = 2.0;
    };

    /// A tuner part (see scheduler_tuner_part) that sets k of load=k, the
    /// most workers that hold the polling role at once (hpx.polling_workers,
    /// see scheduler_base::set_polling_workers), from how often the holders
    /// poll the network. Registered as "polling-rule" (see the entries of
    /// hpx.scheduler_tuner.polling-rule).
    ///
    /// It starts at the k of a load=k configuration, otherwise at 1, and
    /// raises k up to the workers that do background work (the pool size,
    /// or fewer with hpx.max_background_threads), or
    /// hpx.scheduler_tuner.polling-rule.max.
    /// With the part, the rule decides k whatever hpx.polling_workers chose;
    /// it never chooses all or the first N workers.
    ///
    /// Every update it reads, from the counters only (no clock, nothing on
    /// the hot path): the polls of the network by the holders since the last
    /// update (p; a holder keeps the role while it runs tasks and polls
    /// between them) and the holders at the update (s). It sums them over a
    /// window of updates and decides once per window (see
    /// derive_polling_k), then starts the next window. The polls per update
    /// of a free holder (f) are the most polls per holder and update it has
    /// seen in a window with a holder in which the holders never were fewer
    /// at an update than at the one before: a holder that runs tasks polls
    /// less often, one that doesn't polls as often as the network lets it.
    /// The holders are read at the updates and the polls counted between
    /// them, so a window in which holders left counts polls of holders it
    /// doesn't see (one that released the role before an update), and would
    /// set f too high for good.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT polling_rule_tuner final
      : public scheduler_tuner_part
    {
    public:
        using window = polling_rule_window;
        using margins = polling_rule_margins;

        /// period: how often the part updates; updates: the updates in a
        /// window; max_k: the largest k it chooses (0: as many as the
        /// workers that do background work); lower_after: the windows in a
        /// row that have to ask for fewer holders before it lowers k.
        polling_rule_tuner(std::chrono::milliseconds period,
            std::uint32_t updates = 4, margins m = margins{},
            std::uint32_t max_k = 0, std::uint32_t lower_after = 4);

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

        /// The k after a window w at k, at most k_max, with f the polls per
        /// update of a free holder. If the holders were saturated (at least k
        /// of them in at least three quarters of the updates), with W =
        /// w.samples, P = polls / W (the polls per update) and q = polls /
        /// holders (the polls per update and holder):
        ///  - when q < busy * f and P < target * f (the holders' tasks keep
        ///    them from polling and together they poll too rarely) it raises
        ///    k to the holders that poll target * f times at q each,
        ///    ceil(target * f / q), at least k + 1 and at most k_max;
        ///  - it lowers k by one when q >= free * f (the holders wait for
        ///    the network, fewer suffice) or P * (k - 1) / k >= target * f
        ///    (one holder fewer still polls often enough).
        /// Otherwise k stays: with fewer idle workers than k, k limits
        /// nothing, and without f (no polls seen yet) the polls decide
        /// nothing. The part applies a lower only after lower_after windows
        /// in a row asked for one, so that short phases with free holders
        /// (between the steps of a program) keep the holders.
        [[nodiscard]] static std::uint32_t derive_polling_k(window const& w,
            std::uint32_t k, std::uint32_t k_max, margins m, double f) noexcept;

        /// The polls per update of a free holder it has seen (f), 0 before
        /// the first window with polls.
        [[nodiscard]] double free_polls() const noexcept
        {
            return free_polls_;
        }

    private:
        std::chrono::milliseconds const period_;
        std::uint32_t const updates_;
        std::uint32_t const max_k_;
        margins const margins_;

        std::size_t polling_workers_ = scheduler_tuning_parameters::npos;
        double free_polls_ = 0.0;
        std::uint32_t k_max_ = 1;
        std::uint32_t const lower_after_;

        // the windows in a row that asked for fewer holders
        std::uint32_t lower_windows_ = 0;

        // the readings at the last update, none before the first
        std::uint32_t last_polls_ = 0;
        std::uint32_t last_holders_ = 0;
        bool first_ = true;

        window window_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
