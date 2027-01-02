//  Copyright (c) 2017 Ajai V George
//  Copyright (c) 2021 Akhil J Nair
//  Copyright (c) 2024-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/segmented_algorithms/transform_inclusive_scan.hpp

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>

#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/scan.hpp>
#include <hpx/parallel/segmented_algorithms/inclusive_scan.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

// The segmented iterators we support all live in namespace hpx::segmented
namespace hpx::segmented {

    /// \cond NOINTERNAL

    HPX_CXX_EXPORT template <typename InIter, typename OutIter, typename Op,
        typename Conv>
        requires(hpx::traits::is_iterator_v<InIter> &&
            hpx::traits::is_segmented_iterator_v<InIter> &&
            hpx::traits::is_iterator_v<OutIter> &&
            hpx::traits::is_segmented_iterator_v<OutIter>)
    OutIter hpx_invoke(hpx::transform_inclusive_scan_t, InIter first,
        InIter last, OutIter dest, Op&& op, Conv&& conv)
    {
        static_assert(
            std::input_iterator<InIter>, "Requires at least input iterator.");

        static_assert(
            std::output_iterator<OutIter, hpx::traits::iter_value_t<InIter>>,
            "Requires at least output iterator.");

        if (first == last)
            return dest;

        // the results have the type returned by conv, not the one of the input
        using local_raw_iterator =
            typename hpx::traits::segmented_iterator_traits<
                InIter>::local_raw_iterator;
        using value_type = std::decay_t<std::invoke_result_t<Conv&,
            std::iter_reference_t<local_raw_iterator>>>;

        return hpx::parallel::detail::segmented_inclusive_scan(
            hpx::execution::seq, first, last, dest, value_type{},
            HPX_FORWARD(Op, op), std::true_type{}, HPX_FORWARD(Conv, conv),
            std::false_type{});
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename FwdIter1,
        typename FwdIter2, typename Op, typename Conv>
        requires(hpx::execution_policy<ExPolicy> &&
            hpx::segmented_iterator<FwdIter1> &&
            hpx::segmented_iterator<FwdIter2>)
    parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter2> hpx_invoke(
        hpx::transform_inclusive_scan_t, ExPolicy&& policy, FwdIter1 first,
        FwdIter1 last, FwdIter2 dest, Op&& op, Conv&& conv)
    {
        static_assert(std::forward_iterator<FwdIter1>,
            "Requires at least forward iterator.");

        static_assert(std::forward_iterator<FwdIter2>,
            "Requires at least forward iterator.");

        if (first == last)
            return parallel::util::detail::algorithm_result<ExPolicy,
                FwdIter2>::get(HPX_MOVE(dest));

        using is_seq = hpx::is_sequenced_execution_policy<ExPolicy>;
        // the results have the type returned by conv, not the one of the input
        using local_raw_iterator =
            typename hpx::traits::segmented_iterator_traits<
                FwdIter1>::local_raw_iterator;
        using value_type = std::decay_t<std::invoke_result_t<Conv&,
            std::iter_reference_t<local_raw_iterator>>>;

        return hpx::parallel::detail::segmented_inclusive_scan(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, value_type{},
            HPX_FORWARD(Op, op), is_seq(), HPX_FORWARD(Conv, conv),
            std::false_type{});
    }

    HPX_CXX_EXPORT template <typename InIter, typename OutIter, typename T,
        typename Op, typename Conv>
        requires(hpx::traits::is_iterator_v<InIter> &&
            hpx::traits::is_segmented_iterator_v<InIter> &&
            hpx::traits::is_iterator_v<OutIter> &&
            hpx::traits::is_segmented_iterator_v<OutIter>)
    OutIter hpx_invoke(hpx::transform_inclusive_scan_t, InIter first,
        InIter last, OutIter dest, Op&& op, Conv&& conv, T init)
    {
        static_assert(
            std::input_iterator<InIter>, "Requires at least input iterator.");

        static_assert(
            std::output_iterator<OutIter, hpx::traits::iter_value_t<InIter>>,
            "Requires at least output iterator.");

        if (first == last)
            return dest;

        return hpx::parallel::detail::segmented_inclusive_scan(
            hpx::execution::seq, first, last, dest, HPX_MOVE(init),
            HPX_FORWARD(Op, op), std::true_type{}, HPX_FORWARD(Conv, conv));
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename FwdIter1,
        typename FwdIter2, typename T, typename Op, typename Conv>
        requires(hpx::execution_policy<ExPolicy> &&
            hpx::segmented_iterator<FwdIter1> &&
            hpx::segmented_iterator<FwdIter2>)
    parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter2> hpx_invoke(
        hpx::transform_inclusive_scan_t, ExPolicy&& policy, FwdIter1 first,
        FwdIter1 last, FwdIter2 dest, Op&& op, Conv&& conv, T init)
    {
        static_assert(std::forward_iterator<FwdIter1>,
            "Requires at least forward iterator.");

        static_assert(std::forward_iterator<FwdIter2>,
            "Requires at least forward iterator.");

        if (first == last)
            return parallel::util::detail::algorithm_result<ExPolicy,
                FwdIter2>::get(HPX_MOVE(dest));

        using is_seq = hpx::is_sequenced_execution_policy<ExPolicy>;

        return hpx::parallel::detail::segmented_inclusive_scan(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, HPX_MOVE(init),
            HPX_FORWARD(Op, op), is_seq(), HPX_FORWARD(Conv, conv));
    }
    /// \endcond
}    // namespace hpx::segmented
