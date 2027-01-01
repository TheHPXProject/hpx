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
    using selection_mask = std::vector<unsigned char>;

    // Copy a masked slice serially for now. Parallel compaction inside a
    // slice needs stable output offsets, also for non-default-constructible
    // values captured for a remote write. Independent slices run concurrently.
    template <typename I, typename O>
    void copy_flagged(I first, selection_mask const& flags, O dest)
    {
        for (auto flag : flags)
        {
            if (flag)
                *dest++ = *first;
            ++first;
        }
    }

    struct write_flagged : algorithm<write_flagged, std::size_t>
    {
        write_flagged()
          : algorithm("write_flagged")
        {
        }

        template <typename Policy, typename I, typename O>
        static std::size_t sequential(
            Policy&&, I first, selection_mask flags, O dest)
        {
            copy_flagged(first, flags, dest);
            return flags.size();
        }
    };

    template <typename T>
    struct capture_flagged : algorithm<capture_flagged<T>, std::vector<T>>
    {
        capture_flagged()
          : algorithm<capture_flagged, std::vector<T>>("capture_flagged")
        {
        }

        template <typename Policy, typename I>
        static std::vector<T> sequential(
            Policy&&, I first, selection_mask flags)
        {
            std::vector<T> values;
            copy_flagged(first, flags, std::back_inserter(values));
            return values;
        }
    };

    template <typename Input, typename Output>
    struct selection_capture
    {
        hpx::id_type destination;
        Output out;
        hpx::future<std::vector<std::iter_value_t<Input>>> values;
    };

    // Split the mask at output partition boundaries and start independent writes.
    template <typename Policy, typename Input, typename O>
    void write_selected_batch(Policy const& sync, hpx::id_type const& source,
        Input in, O& dest, selection_mask const& flags,
        std::vector<selection_capture<Input,
            typename hpx::traits::segmented_iterator_traits<
                O>::local_iterator>>& captures,
        std::vector<hpx::future<std::size_t>>& writes)
    {
        using target = hpx::traits::segmented_iterator_traits<O>;
        using output = typename target::local_iterator;
        using value_type = std::iter_value_t<Input>;
        auto it = flags.begin();
        auto const source_owner = get_partition_locality(source);
        while ((it = std::find(it, flags.end(), 1)) != flags.end())
        {
            auto segment = target::segment(dest);
            auto out = target::local(dest);
            while (out == target::end(segment))
                out = target::begin(++segment);
            auto const space = std::distance(out, target::end(segment));
            auto end = it;
            std::iter_difference_t<O> count = 0;
            while (end != flags.end() && count < space)
                count += *end++;
            auto const offset = std::distance(flags.begin(), it);
            auto pos = std::next(in, offset);
            auto id = target::get_id(segment);
            selection_mask part(it, end);
            if (source_owner == get_partition_locality(id))
            {
                writes.emplace_back();
                writes.back() = dispatch_async(id, write_flagged{}, sync,
                    std::true_type{}, pos, HPX_MOVE(part), out);
            }
            else
            {
                // Reserve the slot before starting a read. Its future stays
                // owned by the window even if starting a later write throws.
                captures.push_back({id, out, {}});
                auto& capture = captures.back();
                capture.values =
                    dispatch_async(source, capture_flagged<value_type>{}, sync,
                        std::true_type{}, pos, HPX_MOVE(part));
                if constexpr (hpx::is_sequenced_execution_policy_v<Policy>)
                {
                    writes.emplace_back();
                    writes.back() =
                        dispatch_async(id, captured_copy<Input, output>{}, sync,
                            std::true_type{}, capture.values.get(), out);
                    captures.pop_back();
                }
            }
            if constexpr (hpx::is_sequenced_execution_policy_v<Policy>)
            {
                get_capture_result<Policy>(HPX_MOVE(writes.back()));
                writes.pop_back();
            }
            std::advance(dest, count);
            it = end;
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

    // Plan the output for each window in input order.
    template <typename ExPolicy, typename I, typename Collect, typename Pred,
        typename Consume, typename Finish>
    void for_each_selection_batch(ExPolicy const& policy, I first, I last,
        Collect collect, Pred& pred, Consume consume, Finish finish,
        std::iter_difference_t<I> chunk_size)
    {
        if (first == last)
            return;
        using source = hpx::traits::segmented_iterator_traits<I>;
        using input_iterator = typename source::local_iterator;
        using batch = typename Collect::result_type;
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
        // Up to eight 128 MiB input chunks are in flight. Only their masks
        // are returned for planning. Cross-locality writes may stage their
        // selected payloads on the caller until the window completes.
        constexpr std::size_t window =
            hpx::is_sequenced_execution_policy_v<ExPolicy> ? 1 : 8;

        using forced_seq =
            std::bool_constant<hpx::is_sequenced_execution_policy_v<ExPolicy> ||
                !hpx::traits::is_forward_iterator_v<I>>;
        std::vector<std::pair<hpx::id_type, input_iterator>> origins;
        std::vector<hpx::future<batch>> pending;

        auto flush = [&] {
            wait_for_started(pending);
            auto results =
                get_capture_results<ExPolicy>(std::exchange(pending, {}));
            for (std::size_t i = 0; i != results.size(); ++i)
                consume(origins[i].first, origins[i].second, results[i]);
            finish();
            origins.clear();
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
                        origins.emplace_back(source::get_id(segment), input);
                        pending.emplace_back();
                        pending.back() =
                            dispatch_async(origins.back().first, collect,
                                policy, forced_seq{}, input, next, remote_pred);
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
