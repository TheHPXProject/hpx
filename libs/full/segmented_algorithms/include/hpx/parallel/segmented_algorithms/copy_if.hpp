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
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    struct collect_copy_if : algorithm<collect_copy_if, selection_mask>
    {
        collect_copy_if()
          : algorithm("collect_copy_if")
        {
        }

        template <typename ExPolicy, typename I, typename Pred>
        static selection_mask sequential(ExPolicy&&, I first, I last, Pred pred)
        {
            selection_mask flags;
            std::transform(
                first, last, std::back_inserter(flags), [&pred](auto&& value) {
                    return bool(HPX_INVOKE(pred, value));
                });
            return flags;
        }

        template <typename ExPolicy, typename I, typename Pred>
        static selection_mask parallel(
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
            return flags;
        }
    };

    template <typename ExPolicy, typename I, typename O, typename Pred>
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
                std::vector<selection_capture<input, output>> captures;
                std::vector<hpx::future<std::size_t>> writes;
                auto consume = [&](hpx::id_type const& source, input in,
                                   selection_mask const& flags) {
                    write_selected_batch(
                        sync, source, in, dest, flags, captures, writes);
                };
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        for_each_selection_batch(
                            sync, first, last, collect_copy_if{}, pred, consume,
                            [&] {
                                for (auto& capture : captures)
                                {
                                    writes.emplace_back();
                                    writes.back() =
                                        dispatch_async(capture.destination,
                                            captured_copy<input, output>{},
                                            sync, std::true_type{},
                                            capture.values.get(), capture.out);
                                }
                                captures.clear();
                                wait_for_started(writes);
                                get_capture_results<policy_type>(
                                    std::exchange(writes, {}));
                            },
                            chunk_size);
                    },
                    [&](std::exception_ptr ep) {
                        for (auto& capture : captures)
                        {
                            if (capture.values.valid())
                                capture.values.wait();
                        }
                        wait_for_started(writes);
                        std::rethrow_exception(ep);
                    });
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
