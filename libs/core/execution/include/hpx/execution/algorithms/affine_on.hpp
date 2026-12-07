//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file
/// The sender adaptor affine_on of P3552R3 (Add a Coroutine Task Type).

#pragma once

#include <hpx/config.hpp>
#include <hpx/execution/algorithms/detail/partial_algorithm.hpp>
#include <hpx/modules/execution_base.hpp>

#include <type_traits>
#include <utility>

namespace hpx::execution::experimental {

    /// The scheduler of P2300 that runs work inline, on the thread that
    /// starts it.
    HPX_CXX_CORE_EXPORT using inline_scheduler = stdexec::inline_scheduler;

    namespace detail {

        // Whether Sender is the result of the sender factory Factory (for
        // instance just), identified by its tag
        HPX_CXX_CORE_EXPORT template <typename Sender, typename Factory>
        inline constexpr bool is_sender_from_factory_v = requires {
            typename stdexec::tag_of_t<std::decay_t<Sender>>;
            requires std::is_same_v<stdexec::tag_of_t<std::decay_t<Sender>>,
                std::decay_t<Factory>>;
        };

        // Whether Sender reports inline_scheduler as the scheduler it
        // completes on
        HPX_CXX_CORE_EXPORT template <typename Sender>
        inline constexpr bool completes_on_inline_scheduler_v =
            requires(Sender const& s) {
                requires std::is_same_v<
                    std::decay_t<decltype(hpx::execution::experimental::
                            get_completion_scheduler<
                                hpx::execution::experimental::set_value_t>(
                                hpx::execution::experimental::get_env(s)))>,
                    inline_scheduler>;
            };

        // Whether Sender is known to complete inline, on the thread that
        // starts it: just, just_error, just_stopped, read_env, the sender of
        // inline_scheduler, and senders that complete on inline_scheduler
        HPX_CXX_CORE_EXPORT template <typename Sender>
        inline constexpr bool completes_inline_v =
            std::is_same_v<std::decay_t<Sender>,
                hpx::execution::experimental::schedule_result_t<
                    inline_scheduler>> ||
            is_sender_from_factory_v<Sender,
                decltype(hpx::execution::experimental::just)> ||
            is_sender_from_factory_v<Sender,
                decltype(hpx::execution::experimental::just_error)> ||
            is_sender_from_factory_v<Sender,
                decltype(hpx::execution::experimental::just_stopped)> ||
            is_sender_from_factory_v<Sender,
                decltype(hpx::execution::experimental::read_env)> ||
            completes_on_inline_scheduler_v<Sender>;
    }    // namespace detail

    /// affine_on(sndr, sch) adapts the sender sndr so that it completes on
    /// the scheduler sch: its value, error, and stopped completions are all
    /// delivered on an execution agent of sch (P3552R3, [exec.affine.on]).
    ///
    /// Unlike continues_on, affine_on may leave out the transition to sch
    /// where it is known to be unnecessary, which it does if sch is
    /// inline_scheduler, or if sndr is known to complete inline on the
    /// thread that starts it (just, just_error, just_stopped, read_env,
    /// schedule(inline_scheduler), and senders that report inline_scheduler
    /// as their completion scheduler). A sender started on sch then
    /// completes on sch as well. Otherwise the result is
    /// continues_on(sndr, sch), whose environment reports sch as its
    /// completion scheduler (when queried with the receiver's environment).
    ///
    /// The result owns a decayed copy of sndr (moved from if sndr is an
    /// rvalue). affine_on(sch) returns a sender adaptor closure:
    /// sndr | affine_on(sch) is affine_on(sndr, sch).
    HPX_CXX_CORE_EXPORT inline constexpr struct affine_on_t final
    {
        template <typename Sender, typename Scheduler>
            requires(hpx::execution::experimental::is_sender_v<
                         std::decay_t<Sender>> &&
                hpx::execution::experimental::is_scheduler_v<
                    std::decay_t<Scheduler>>)
        constexpr auto operator()(Sender&& sndr, Scheduler&& sch) const
        {
            if constexpr (std::is_same_v<std::decay_t<Scheduler>,
                              inline_scheduler> ||
                detail::completes_inline_v<Sender>)
            {
                return std::decay_t<Sender>(HPX_FORWARD(Sender, sndr));
            }
            else
            {
                return hpx::execution::experimental::continues_on(
                    HPX_FORWARD(Sender, sndr), HPX_FORWARD(Scheduler, sch));
            }
        }

        template <typename Scheduler>
            requires(hpx::execution::experimental::is_scheduler_v<
                std::decay_t<Scheduler>>)
        constexpr auto operator()(Scheduler&& sch) const
        {
            return detail::partial_algorithm<affine_on_t, Scheduler>{
                HPX_FORWARD(Scheduler, sch)};
        }
    } affine_on{};
}    // namespace hpx::execution::experimental
