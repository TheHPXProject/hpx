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
    // Split a selected batch at output partition boundaries. The optional
    // prefix is omitted when a run continues from the previous batch.
    template <typename InputLocal, typename Policy, typename O, typename T>
    void write_selected_batch(Policy const& policy, O& dest,
        std::vector<T>& selected, std::size_t skip = 0)
    {
        using target = hpx::traits::segmented_iterator_traits<O>;
        using output_iterator = typename target::local_iterator;
        auto const batch_size = selected.size();
        auto remaining = batch_size - skip;
        auto it = selected.begin() + static_cast<std::ptrdiff_t>(skip);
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
            bool const whole_batch = length == batch_size;
            std::vector<T> values = whole_batch ? std::exchange(selected, {}) :
                                                  std::vector<T>(it, next);
            dispatch(target::get_id(segment),
                captured_copy<InputLocal, output_iterator>{}, policy,
                std::true_type{}, HPX_MOVE(values), output);
            std::advance(dest, static_cast<std::iter_difference_t<O>>(length));
            remaining -= length;
            if (remaining != 0)
                it = next;
        }
    }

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

    // Consume a window in input order only after every read in it has
    // completed. In-place compaction can then write behind the read frontier.
    template <typename ExPolicy, typename I, typename Collect, typename Pred,
        typename Consume>
    void for_each_selection_batch(ExPolicy const& policy, I first, I last,
        Collect collect, Pred& pred, Consume consume)
    {
        if (first == last)
            return;
        using source = hpx::traits::segmented_iterator_traits<I>;
        using input_iterator = typename source::local_iterator;
        using value_type = typename std::iterator_traits<I>::value_type;
        using batch = typename Collect::result_type;
        using difference_type = std::iter_difference_t<input_iterator>;
        constexpr auto chunk_size = static_cast<difference_type>(
            max_capture_batch_elements<value_type, value_type>());
        auto&& remote_pred = [&]() -> decltype(auto) {
            if constexpr (std::is_default_constructible_v<Pred>)
                return (pred);
            else
            {
                transported_selection_predicate<Pred> wrapped;
                wrapped.predicate.emplace_back(HPX_MOVE(pred));
                return wrapped;
            }
        }();
        constexpr std::size_t window =
            hpx::is_sequenced_execution_policy_v<ExPolicy> ? 1 : 8;

        std::vector<hpx::future<batch>> pending;

        auto flush = [&] {
            auto results =
                get_capture_results<ExPolicy>(std::exchange(pending, {}));
            for (auto& result : results)
                consume(result);
        };
        hpx::detail::try_catch_exception_ptr(
            [&] {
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
                            collect, policy, std::true_type{}, input, next,
                            remote_pred);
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
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(ep);
            });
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
