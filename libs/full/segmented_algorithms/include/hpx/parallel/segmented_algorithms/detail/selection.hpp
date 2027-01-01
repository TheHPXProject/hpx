//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#endif

namespace hpx::parallel::detail {
    using selection_mask = std::vector<unsigned char>;

    // A mixed chunk owns its mask through a managed component id. Dropping
    // the result also releases its mask when planning or another action fails.
    HPX_EXPORT hpx::id_type store_selection_mask(selection_mask flags);
    HPX_EXPORT selection_mask take_selection_mask(hpx::id_type const& id);

    struct counted_selection
    {
        std::size_t count = 0;
        hpx::id_type mask;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & count & mask;
        }
    };

    inline counted_selection count_selection(selection_mask flags)
    {
        auto const count =
            static_cast<std::size_t>(std::count(flags.begin(), flags.end(), 1));
        if (count == 0 || count == flags.size())
            return {count, {}};
        return {count, store_selection_mask(HPX_MOVE(flags))};
    }

    template <typename Output>
    struct selection_span
    {
        hpx::id_type partition;
        Output out;
        std::size_t count;
        bool local;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & partition & out & count & local;
        }
    };

    template <typename Input, typename Output>
    struct deliver_selection
      : algorithm<deliver_selection<Input, Output>, std::size_t>
    {
        deliver_selection()
          : algorithm<deliver_selection, std::size_t>("deliver_selection")
        {
        }

        template <typename Policy, typename I>
        static std::size_t sequential(Policy policy, I first, hpx::id_type mask,
            std::vector<selection_span<Output>> spans)
        {
            using output_traits =
                hpx::traits::segmented_local_iterator_traits<Output>;
            using value_type = std::iter_value_t<Input>;
            auto flags = mask ? take_selection_mask(mask) : selection_mask{};
            auto flag = flags.cbegin();
            auto copy = [&](std::size_t count, auto out) {
                while (count != 0)
                {
                    if (flags.empty() || *flag++ != 0)
                    {
                        *out++ = *first;
                        --count;
                    }
                    ++first;
                }
            };

            for (auto& span : spans)
            {
                if (span.local)
                {
                    copy(span.count, output_traits::local(span.out));
                }
                else
                {
                    std::vector<value_type> values;
                    values.reserve(span.count);
                    copy(span.count, std::back_inserter(values));
                    dispatch(span.partition, captured_copy<Input, Output>{},
                        policy, std::true_type{}, HPX_MOVE(values), span.out);
                }
            }
            return spans.size();
        }
    };

    // The colocated continuation must be default constructible on receipt.
    // Vector serialization uses the element's construction hooks.
    template <typename Pred>
    struct transported_selection_predicate
    {
        std::vector<Pred> predicate;

        template <typename T>
        decltype(auto) operator()(T&& value)
        {
            return HPX_INVOKE(predicate.front(), HPX_FORWARD(T, value));
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & predicate;
        }
    };

    // Start at most eight chunks and join every started action, including
    // when allocating a result or starting a later action fails.
    template <typename Policy, typename T, typename Start, typename Consume>
    void run_selection_windows(
        std::vector<std::size_t> const& order, Start start, Consume consume)
    {
        constexpr std::size_t window =
            hpx::is_sequenced_execution_policy_v<Policy> ? 1 : 8;
        std::vector<hpx::future<T>> pending;

        for (std::size_t pos = 0; pos != order.size();)
        {
            auto const length = (std::min) (window, order.size() - pos);
            pending.reserve(length);
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    for (std::size_t j = 0; j != length; ++j)
                        pending.push_back(start(order[pos + j]));
                },
                [&](std::exception_ptr e) {
                    wait_for_started(pending);
                    std::rethrow_exception(e);
                });
            wait_for_started(pending);
            auto results =
                get_capture_results<Policy>(std::exchange(pending, {}));
            for (std::size_t j = 0; j != length; ++j)
                consume(order[pos + j], HPX_MOVE(results[j]));
            pos += length;
        }
    }

    template <typename ExPolicy, typename F>
    auto with_selection_policy(ExPolicy&& policy, F op)
    {
        auto sync = [&] {
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
            using policy_type = std::decay_t<ExPolicy>;
            if constexpr (std::is_same_v<policy_type,
                              std::execution::sequenced_policy>)
                return hpx::execution::seq;
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::parallel_policy>)
                return hpx::execution::par;
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::parallel_unsequenced_policy>)
                return hpx::execution::par_unseq;
#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::unsequenced_policy>)
                return hpx::execution::unseq;
#endif
            else
#endif
                return hpx::execution::experimental::to_non_task(policy);
        }();

        auto invoke = [sync, op = HPX_MOVE(op)]() mutable {
            using policy_type = decltype(sync);
            using result_type = decltype(op(sync));
            return hpx::detail::try_catch_exception_ptr(
                [&] { return op(sync); },
                [](std::exception_ptr ep) -> result_type {
                    if constexpr (hpx::is_unsequenced_execution_policy_v<
                                      policy_type>)
                        exception_list_termination_handler();
                    else
                        return handle_exception<policy_type, result_type>::call(
                            ep);
                });
        };
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
            return hpx::async(HPX_MOVE(invoke));
        else
            return invoke();
    }
}    // namespace hpx::parallel::detail
