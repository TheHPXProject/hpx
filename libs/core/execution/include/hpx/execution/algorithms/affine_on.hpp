//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file
/// The scheduler affinity of task<T> (P3552R3, Add a Coroutine Task Type):
/// the helper that makes an awaited sender complete on the task's
/// scheduler, in the manner of affine_on.

#pragma once

#include <hpx/config.hpp>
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
        template <typename Sender, typename Factory>
        inline constexpr bool is_sender_from_factory_v = requires {
            typename stdexec::tag_of_t<std::decay_t<Sender>>;
            requires std::is_same_v<stdexec::tag_of_t<std::decay_t<Sender>>,
                std::decay_t<Factory>>;
        };

        // Whether Scheduler is inline_scheduler
        HPX_CXX_CORE_EXPORT template <typename Scheduler>
        inline constexpr bool is_inline_scheduler_v =
            std::is_same_v<std::decay_t<Scheduler>, inline_scheduler>;

        // Whether the environment of Sender reports inline_scheduler as the
        // scheduler its completions of the kind Tag run on
        template <typename Sender, typename Tag>
        inline constexpr bool reports_inline_scheduler_for_v = requires(
            Sender const& s) {
            requires is_inline_scheduler_v<
                decltype(hpx::execution::experimental::get_completion_scheduler<
                    Tag>(hpx::execution::experimental::get_env(s)))>;
        };

        template <typename... Ts>
        struct type_list
        {
        };

        // Whether the completion signatures of Sender (in the empty
        // environment) contain completions of the kind Tag
        template <typename Sender, typename Tag>
        consteval bool declares_completion() noexcept
        {
            namespace ex = hpx::execution::experimental;
            if constexpr (std::is_same_v<Tag, ex::set_value_t>)
            {
                return !std::is_same_v<ex::value_types_of_t<Sender,
                                           ex::empty_env, type_list, type_list>,
                    type_list<>>;
            }
            else if constexpr (std::is_same_v<Tag, ex::set_error_t>)
            {
                return !std::is_same_v<
                    ex::error_types_of_t<Sender, ex::empty_env, type_list>,
                    type_list<>>;
            }
            else
            {
                return ex::sends_stopped<Sender, ex::empty_env>;
            }
        }

        // Whether Sender reports inline_scheduler as the scheduler of each
        // kind of completion its completion signatures contain: value,
        // error, and stopped. A sender that does so only for some of them
        // may complete elsewhere with the others. A sender whose completion
        // signatures aren't known without the environment of a receiver
        // doesn't count as completing on inline_scheduler.
        template <typename Sender>
        consteval bool completes_on_inline_scheduler() noexcept
        {
            namespace ex = hpx::execution::experimental;
            if constexpr (ex::sender_in<Sender, ex::empty_env>)
            {
                return (!declares_completion<Sender, ex::set_value_t>() ||
                           reports_inline_scheduler_for_v<Sender,
                               ex::set_value_t>) &&
                    (!declares_completion<Sender, ex::set_error_t>() ||
                        reports_inline_scheduler_for_v<Sender,
                            ex::set_error_t>) &&
                    (!declares_completion<Sender, ex::set_stopped_t>() ||
                        reports_inline_scheduler_for_v<Sender,
                            ex::set_stopped_t>);
            }
            else
            {
                return false;
            }
        }

        template <typename Sender>
        inline constexpr bool completes_on_inline_scheduler_v =
            completes_on_inline_scheduler<Sender>();

        // Whether Sender is known to complete inline, on the thread that
        // starts it: just, just_error, just_stopped, read_env, the sender of
        // inline_scheduler, and senders that complete on inline_scheduler
        template <typename Sender>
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

        // Whether affine_on(sndr, sch) leaves out the transition to sch: if
        // sch is inline_scheduler, or if sndr completes inline (see
        // completes_inline_v)
        HPX_CXX_CORE_EXPORT template <typename Sender, typename Scheduler>
        inline constexpr bool elides_affine_on_v =
            is_inline_scheduler_v<Scheduler> || completes_inline_v<Sender>;

        /// affine_on(sndr, sch) returns a sender that completes like sndr,
        /// with its value, error, and stopped completions on the scheduler
        /// sch, in the manner of affine_on of P3552R3: continues_on(sndr,
        /// sch), unless the transition to sch is left out (see
        /// elides_affine_on_v), in which case it returns a decayed copy of
        /// sndr (moved from if sndr is an rvalue). This is the scheduler
        /// affinity of task<T>; it is not a public sender adaptor.
        ///
        /// Precondition: sndr is started on an execution agent of sch if
        /// its completions are expected on sch. Where the transition is
        /// left out because sndr completes inline (for instance just()),
        /// sndr completes on the thread that starts it instead of moving to
        /// sch, and where sch is inline_scheduler, it completes wherever it
        /// completes.
        HPX_CXX_CORE_EXPORT template <typename Sender, typename Scheduler>
            requires(hpx::execution::experimental::is_sender_v<
                         std::decay_t<Sender>> &&
                hpx::execution::experimental::is_scheduler_v<
                    std::decay_t<Scheduler>>)
        constexpr auto affine_on(
            Sender&& sndr, [[maybe_unused]] Scheduler&& sch)
        {
            if constexpr (elides_affine_on_v<Sender, Scheduler>)
            {
                return std::decay_t<Sender>(HPX_FORWARD(Sender, sndr));
            }
            else
            {
                return hpx::execution::experimental::continues_on(
                    HPX_FORWARD(Sender, sndr), HPX_FORWARD(Scheduler, sch));
            }
        }
    }    // namespace detail
}    // namespace hpx::execution::experimental
