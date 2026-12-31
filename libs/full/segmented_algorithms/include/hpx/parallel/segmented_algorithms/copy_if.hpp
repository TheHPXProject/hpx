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
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#endif

namespace hpx::parallel::detail {

    template <typename T>
    struct collect_copy_if : algorithm<collect_copy_if<T>, std::vector<T>>
    {
        constexpr collect_copy_if() noexcept
          : algorithm<collect_copy_if, std::vector<T>>("collect_copy_if")
        {
        }

        template <typename ExPolicy, typename I, typename Pred>
        static std::vector<T> sequential(ExPolicy&&, I first, I last, Pred pred)
        {
            std::vector<T> selected;
            std::copy_if(first, last, std::back_inserter(selected),
                [&pred](auto&& value) {
                    return HPX_INVOKE(
                        pred, HPX_FORWARD(decltype(value), value));
                });
            return selected;
        }
    };

    template <typename ExPolicy, typename I, typename O, typename Pred>
    O segmented_copy_if(ExPolicy policy, I first, I last, O dest, Pred pred)
    {
        using source = hpx::traits::segmented_iterator_traits<I>;
        using target = hpx::traits::segmented_iterator_traits<O>;
        using input_iterator = typename source::local_iterator;
        using output_iterator = typename target::local_iterator;
        using value_type = typename std::iterator_traits<I>::value_type;
        using batch = std::vector<value_type>;
        using difference_type = std::iter_difference_t<input_iterator>;
        constexpr auto chunk_size = static_cast<difference_type>(
            max_capture_batch_elements<value_type, value_type>());
        constexpr std::size_t window =
            hpx::is_sequenced_execution_policy_v<ExPolicy> ? 1 : 8;

        std::vector<hpx::future<batch>> pending;
        // Fetch results in source order. Only advance the destination for
        // matches, splitting writes at its own partition boundaries.
        auto flush = [&]() {
            auto matches =
                get_capture_results<ExPolicy>(std::exchange(pending, {}));
            for (auto& selected : matches)
            {
                auto remaining = selected.size();
                auto it = selected.begin();
                while (remaining != 0)
                {
                    auto segment = target::segment(dest);
                    auto output = target::local(dest);
                    while (output == target::end(segment))
                        output = target::begin(++segment);

                    auto const space = static_cast<std::size_t>(
                        std::distance(output, target::end(segment)));
                    auto const length = (std::min) (remaining, space);
                    auto next = it + static_cast<std::ptrdiff_t>(length);
                    bool const whole_batch = length == selected.size();
                    batch values =
                        whole_batch ? HPX_MOVE(selected) : batch(it, next);
                    dispatch(target::get_id(segment),
                        captured_copy<input_iterator, output_iterator>{},
                        policy, std::true_type{}, HPX_MOVE(values), output);
                    std::advance(
                        dest, static_cast<std::iter_difference_t<O>>(length));
                    remaining -= length;
                    if (remaining != 0)
                        it = next;
                }
            }
        };

        return hpx::detail::try_catch_exception_ptr(
            [&]() -> O {
                if (first == last)
                    return dest;
                auto segment = source::segment(first);
                auto const final_segment = source::segment(last);
                auto input = source::local(first);
                for (;;)
                {
                    auto const end = segment == final_segment ?
                        source::local(last) :
                        source::end(segment);
                    while (input != end)
                    {
                        auto next = std::ranges::next(input, chunk_size, end);
                        pending.emplace_back();
                        pending.back() = dispatch_async(source::get_id(segment),
                            collect_copy_if<value_type>{}, policy,
                            std::true_type{}, input, next, pred);
                        input = next;
                        if (pending.size() == window)
                            flush();
                    }
                    if (segment == final_segment)
                        break;
                    input = source::begin(++segment);
                }
                if (!pending.empty())
                    flush();
                return dest;
            },
            [&](std::exception_ptr ep) -> O {
                wait_for_started(pending);
                if constexpr (hpx::is_unsequenced_execution_policy_v<ExPolicy>)
                    exception_list_termination_handler();
                else
                    return handle_exception<ExPolicy, O>::call(ep);
            });
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Copy matching elements in input order to a segmented destination.
    /// The input and output partitions may have different sizes and owners.
    /// \returns The position just past the last value written.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O, typename Pred>
    O hpx_invoke(hpx::copy_if_t, I first, I last, O dest, Pred pred)
    {
        return parallel::detail::segmented_copy_if(
            execution::seq, first, last, dest, HPX_MOVE(pred));
    }

    /// Evaluate a serializable predicate on the owners of the input segments.
    /// Task policies return a future for the final output position.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O, typename Pred>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(
        hpx::copy_if_t, ExPolicy&& policy, I first, I last, O dest, Pred pred)
    {
        auto sync = [&] {
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
            using policy_type = std::decay_t<ExPolicy>;
            if constexpr (std::is_same_v<policy_type,
                              std::execution::sequenced_policy>)
                return execution::seq;
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::parallel_policy>)
                return execution::par;
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::parallel_unsequenced_policy>)
                return execution::par_unseq;
#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
            else if constexpr (std::is_same_v<policy_type,
                                   std::execution::unsequenced_policy>)
                return execution::unseq;
#endif
            else
#endif
                return execution::experimental::to_non_task(policy);
        }();
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return hpx::async([=, pred = HPX_MOVE(pred)]() mutable {
                return parallel::detail::segmented_copy_if(
                    sync, first, last, dest, HPX_MOVE(pred));
            });
        }
        else
        {
            return parallel::detail::segmented_copy_if(
                sync, first, last, dest, HPX_MOVE(pred));
        }
    }
}    // namespace hpx::segmented
