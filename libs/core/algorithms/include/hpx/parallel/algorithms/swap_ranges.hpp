//  Copyright (c) 2014 Grant Mercer
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/swap_ranges.hpp
/// \page hpx::swap_ranges
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Exchanges elements between range [first1, last1) and another range
    /// starting at \a first2.
    ///
    /// \note   Complexity: Linear in the distance between \a first1 and
    ///                     \a last1.
    ///
    /// \tparam FwdIter1    The type of the first range of iterators to swap
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the second range of iterators to swap
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param first1       Refers to the beginning of the first sequence of
    ///                     elements the algorithm will be applied to.
    /// \param last1        Refers to the end of the first sequence of elements
    ///                     the algorithm will be applied to.
    /// \param first2       Refers to the beginning of the second sequence of
    ///                     elements the algorithm will be applied to.
    ///
    /// The swap operations in the parallel \a swap_ranges algorithm
    /// invoked without an execution policy object  execute in sequential
    /// order in the calling thread.
    ///
    /// \returns  The \a swap_ranges algorithm returns \a FwdIter2.
    ///           The \a swap_ranges algorithm returns iterator to the element
    ///           past the last element exchanged in the range beginning with
    ///           \a first2.
    ///
    template <typename FwdIter1, typename FwdIter2>
    FwdIter2 swap_ranges(FwdIter1 first1, FwdIter1 last1, FwdIter2 first2);

    ///////////////////////////////////////////////////////////////////////////
    /// Exchanges elements between range [first1, last1) and another range
    /// starting at \a first2. Executed according to the policy.
    ///
    /// \note   Complexity: Linear in the distance between \a first1 and
    ///                     \a last1.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the swap operations.
    /// \tparam FwdIter1    The type of the first range of iterators to swap
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the second range of iterators to swap
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first1       Refers to the beginning of the first sequence of
    ///                     elements the algorithm will be applied to.
    /// \param last1        Refers to the end of the first sequence of elements
    ///                     the algorithm will be applied to.
    /// \param first2       Refers to the beginning of the second sequence of
    ///                     elements the algorithm will be applied to.
    ///
    /// The swap operations in the parallel \a swap_ranges algorithm
    /// invoked with an execution policy object of type
    /// \a sequenced_policy execute in sequential order in
    /// the calling thread.
    ///
    /// The swap operations in the parallel \a swap_ranges algorithm
    /// invoked with an execution policy object of type
    /// \a parallel_policy or \a parallel_task_policy are
    /// permitted to execute in an unordered fashion in unspecified
    /// threads, and indeterminately sequenced within each thread.
    ///
    /// \returns  The \a swap_ranges algorithm returns a
    ///           \a hpx::future<FwdIter2> if the execution policy is of
    ///           type \a parallel_task_policy and returns \a FwdIter2
    ///           otherwise.
    ///           The \a swap_ranges algorithm returns iterator to the element
    ///           past the last element exchanged in the range beginning with
    ///           \a first2.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter2>
    swap_ranges(ExPolicy&& policy, FwdIter1 first1, FwdIter1 last1,
        FwdIter2 first2);

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/swap_ranges.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel {

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2>
    using swap_ranges_result = hpx::parallel::util::in_in_result<Iter1, Iter2>;

    ///////////////////////////////////////////////////////////////////////////
    // swap ranges
    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter1,
            typename FwdIter2, typename Size>
        decltype(auto) parallel_swap_ranges(
            ExPolicy&& policy, FwdIter1 first1, FwdIter2 first2, Size n)
        {
            if constexpr (std::random_access_iterator<FwdIter1> &&
                std::random_access_iterator<FwdIter2>)
            {
                // each part swaps its elements through the dispatch point of
                // the loop, which the datapar kernel overloads (partitioned
                // as for_each, which gives each part its index)
                using result_type = swap_ranges_result<FwdIter1, FwdIter2>;
                auto f = swap_ranges_iteration<std::decay_t<ExPolicy>, FwdIter1,
                    FwdIter2>{first2};
                auto const size = task_size_with_cost(
                    parts_iteration_cost_v<
                        sequential_swap_ranges_n_t<policy_kind_t<ExPolicy>>,
                        FwdIter1, FwdIter2>,
                    util::detail::element_access_size<2, FwdIter1, FwdIter2>());
                return util::foreach_partitioner<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first1,
                    static_cast<std::size_t>(n),
                    hpx::threads::detail::with_task_size(HPX_MOVE(f), size),
                    [first2, n](FwdIter1 last1) {
                        return result_type{last1, std::next(first2, n)};
                    });
            }
            else
            {
                using zip_iterator =
                    hpx::util::zip_iterator<FwdIter1, FwdIter2>;

                return get_iter_in_in_result(
                    util::foreach_partitioner<ExPolicy>::call(
                        HPX_FORWARD(ExPolicy, policy),
                        zip_iterator(first1, first2),
                        static_cast<std::size_t>(n),
                        hpx::threads::detail::with_task_size(
                            iter_swap_iteration{},
                            util::detail::element_access_size<2, FwdIter1,
                                FwdIter2>()),
                        [](zip_iterator&& last) -> zip_iterator {
                            return HPX_MOVE(last);
                        }));
            }
        }

        template <typename IterPair>
        struct swap_ranges : public algorithm<swap_ranges<IterPair>, IterPair>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            constexpr swap_ranges() noexcept
              : algorithm<swap_ranges, IterPair>("swap_ranges")
            {
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2>
            static constexpr FwdIter2 sequential(
                ExPolicy, FwdIter1 first1, Sent last1, FwdIter2 first2)
            {
                // a range of known size goes through the dispatch point of
                // the loop
                if constexpr (std::forward_iterator<FwdIter1> &&
                    std::sized_sentinel_for<Sent, FwdIter1>)
                {
                    return sequential_swap_ranges_n<ExPolicy>(first1, first2,
                        static_cast<std::size_t>(last1 - first1))
                        .in2;
                }
                else
                {
                    while (first1 != last1)
                    {
                        std::ranges::iter_swap(first1, first2);
                        ++first1;
                        ++first2;
                    }
                    return first2;
                }
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent1,
                typename FwdIter2, typename Sent2>
            static constexpr swap_ranges_result<FwdIter1, FwdIter2> sequential(
                ExPolicy, FwdIter1 first1, Sent1 last1, FwdIter2 first2,
                Sent2 last2)
            {
                if constexpr (std::forward_iterator<FwdIter1> &&
                    std::sized_sentinel_for<Sent1, FwdIter1> &&
                    std::forward_iterator<FwdIter2> &&
                    std::sized_sentinel_for<Sent2, FwdIter2>)
                {
                    // (the distances are compared in their common type,
                    // which narrows neither of them; only the shorter one,
                    // which counts elements that exist, becomes a
                    // std::size_t)
                    auto const size1 = last1 - first1;
                    auto const size2 = last2 - first2;
                    using difference_type =
                        std::common_type_t<decltype(size1), decltype(size2)>;
                    return sequential_swap_ranges_n<ExPolicy>(first1, first2,
                        static_cast<difference_type>(size1) <
                                static_cast<difference_type>(size2) ?
                            static_cast<std::size_t>(size1) :
                            static_cast<std::size_t>(size2));
                }
                else
                {
                    while (first1 != last1 && first2 != last2)
                    {
                        std::ranges::iter_swap(first1, first2);
                        ++first1;
                        ++first2;
                    }
                    return swap_ranges_result<FwdIter1, FwdIter2>{
                        first1, first2};
                }
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2>
            static decltype(auto) parallel(
                ExPolicy&& policy, FwdIter1 first1, Sent last1, FwdIter2 first2)
            {
                return util::get_in2_element(
                    parallel_swap_ranges(HPX_FORWARD(ExPolicy, policy), first1,
                        first2, detail::distance(first1, last1)));
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent1,
                typename FwdIter2, typename Sent2>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first1,
                Sent1 last1, FwdIter2 first2, Sent2 last2)
            {
                auto dist1 = detail::distance(first1, last1);
                auto dist2 = detail::distance(first2, last2);

                return parallel_swap_ranges(HPX_FORWARD(ExPolicy, policy),
                    first1, first2, (std::min) (dist1, dist2));
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::swap_ranges
    HPX_CXX_CORE_EXPORT inline constexpr struct swap_ranges_t final
      : hpx::detail::tag_dispatch<swap_ranges_t,
            hpx::detail::tag_parallel_algorithm<swap_ranges_t>>
    {
        template <typename FwdIter1, typename FwdIter2>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2>
            )
        // clang-format on
        static FwdIter2 invoke_default(
            FwdIter1 first1, FwdIter1 last1, FwdIter2 first2)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::swap_ranges<FwdIter2>().call(
                hpx::execution::seq, first1, last1, first2);
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter1 first1, FwdIter1 last1, FwdIter2 first2)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::swap_ranges<FwdIter2>().call(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2);
        }
    } swap_ranges{};
}    // namespace hpx

#endif    // DOXYGEN
