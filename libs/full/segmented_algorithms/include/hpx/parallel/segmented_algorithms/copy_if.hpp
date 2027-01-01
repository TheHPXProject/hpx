//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/segmented_algorithms/detail/selection.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <deque>
#include <iterator>
#include <map>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    struct collect_copy_if : algorithm<collect_copy_if, counted_selection>
    {
        collect_copy_if()
          : algorithm("collect_copy_if")
        {
        }

        template <typename ExPolicy, typename I, typename Pred>
        static counted_selection sequential(
            ExPolicy&&, I first, I last, Pred pred)
        {
            selection_mask flags;
            std::transform(
                first, last, std::back_inserter(flags), [&pred](auto&& value) {
                    return bool(HPX_INVOKE(pred, value));
                });
            return count_selection(HPX_MOVE(flags));
        }

        template <typename ExPolicy, typename I, typename Pred>
        static counted_selection parallel(
            ExPolicy policy, I first, I last, Pred pred)
        {
            selection_mask flags(
                static_cast<std::size_t>(std::distance(first, last)));
#if defined(HPX_HAVE_DATAPAR)
            auto const& scalar_policy =
                hpx::execution::experimental::to_non_simd(policy);
#else
            auto const& scalar_policy = policy;
#endif
            hpx::transform(scalar_policy, first, last, flags.begin(),
                [pred = HPX_MOVE(pred)](auto&& value) mutable {
                    return bool(HPX_INVOKE(pred, value));
                });
            return count_selection(HPX_MOVE(flags));
        }
    };

    template <typename Input, typename Output>
    struct selection_chunk
    {
        hpx::id_type partition, owner;
        Input begin, end;
        counted_selection selected;
        std::vector<selection_span<Output>> spans;
    };

    using selection_queues = std::map<hpx::id_type, std::deque<std::size_t>>;

    // A window should use several owners even if each owns many chunks.
    inline std::vector<std::size_t> selection_order(
        selection_queues& by_owner, std::size_t size)
    {
        std::vector<std::size_t> order;
        order.reserve(size);
        while (!by_owner.empty())
        {
            for (auto it = by_owner.begin(); it != by_owner.end();)
            {
                order.push_back(it->second.front());
                it->second.pop_front();
                if (it->second.empty())
                    it = by_owner.erase(it);
                else
                    ++it;
            }
        }
        return order;
    }

    template <typename O, typename Chunk>
    void plan_selection_spans(O& dest, Chunk& c)
    {
        using target = hpx::traits::segmented_iterator_traits<O>;
        auto remaining = c.selected.count;
        while (remaining != 0)
        {
            auto segment = target::segment(dest);
            auto out = target::local(dest);
            while (out == target::end(segment))
                out = target::begin(++segment);
            auto const space = static_cast<std::size_t>(
                std::distance(out, target::end(segment)));
            auto const count = (std::min) (remaining, space);
            auto id = target::get_id(segment);
            bool const local = c.owner == get_partition_locality(id);
            c.spans.push_back({HPX_MOVE(id), out, count, local});
            std::advance(dest, static_cast<std::iter_difference_t<O>>(count));
            remaining -= count;
        }
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename I, typename O,
        typename Pred>
    auto run_copy_if(ExPolicy&& policy, I first, I last, O dest, Pred pred,
        std::iter_difference_t<I> chunk_size =
            static_cast<std::iter_difference_t<I>>(
                max_capture_batch_elements<std::iter_value_t<I>,
                    std::iter_value_t<I>>()))
    {
        return with_selection_policy(HPX_FORWARD(ExPolicy, policy),
            [=, pred = HPX_MOVE(pred)](auto sync) mutable {
                using input = typename hpx::traits::segmented_iterator_traits<
                    I>::local_iterator;
                using output = typename hpx::traits::segmented_iterator_traits<
                    O>::local_iterator;
                using policy_type = decltype(sync);
                using source = hpx::traits::segmented_iterator_traits<I>;
                using forced_seq = std::bool_constant<
                    hpx::is_sequenced_execution_policy_v<policy_type> ||
                    !hpx::traits::is_forward_iterator_v<I>>;

                std::vector<selection_chunk<input, output>> chunks;
                selection_queues by_owner;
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

                auto process = [&] {
                    auto order = selection_order(by_owner, chunks.size());
                    run_selection_windows<policy_type, counted_selection>(
                        order,
                        [&](std::size_t i) {
                            auto const& c = chunks[i];
                            return dispatch_async(c.partition,
                                collect_copy_if{}, sync, forced_seq{}, c.begin,
                                c.end, remote_pred);
                        },
                        [&](std::size_t i, counted_selection result) {
                            chunks[i].selected = HPX_MOVE(result);
                        });

                    // Plan in input order so output is stable, independently
                    // of the order in which owners receive their work.
                    for (auto& c : chunks)
                    {
                        plan_selection_spans(dest, c);
                    }
                    std::erase_if(order,
                        [&](std::size_t i) { return chunks[i].spans.empty(); });
                    run_selection_windows<policy_type, std::size_t>(
                        order,
                        [&](std::size_t i) {
                            auto& c = chunks[i];
                            return dispatch_async(c.partition,
                                deliver_selection<input, output>{}, sync,
                                std::true_type{}, c.begin,
                                HPX_MOVE(c.selected.mask), HPX_MOVE(c.spans));
                        },
                        [](std::size_t, std::size_t) {});
                    chunks.clear();
                };

                if (first == last)
                    return dest;
                auto segment = source::segment(first);
                auto const final = source::segment(last);
                auto begin = source::local(first);
                for (;;)
                {
                    auto const end = segment == final ? source::local(last) :
                                                        source::end(segment);
                    if (begin != end)
                    {
                        auto const id = source::get_id(segment);
                        auto const owner = get_partition_locality(id);
                        do
                        {
                            auto next =
                                std::ranges::next(begin, chunk_size, end);
                            by_owner[owner].push_back(chunks.size());
                            chunks.push_back({id, owner, begin, next, {}, {}});
                            if constexpr (hpx::is_sequenced_execution_policy_v<
                                              policy_type>)
                                process();
                            begin = next;
                        } while (begin != end);
                    }
                    if (segment == final)
                        break;
                    begin = source::begin(++segment);
                }
                if (!chunks.empty())
                    process();
                return dest;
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
        return parallel::detail::run_copy_if(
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
        return parallel::detail::run_copy_if(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
