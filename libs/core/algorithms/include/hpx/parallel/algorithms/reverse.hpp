//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c)      2021 Giannis Gonidelis
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/reverse.hpp
/// \page hpx::reverse, hpx::reverse_copy
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx {

    /// Reverses the order of the elements in the range [first, last).
    /// Behaves as if applying \a std::iter_swap to every pair of iterators
    /// first+i, (\a last-i) - 1 for each non-negative i < (last-first)/2.
    ///
    /// \note   Complexity: Linear in the distance between \a first and \a last.
    ///
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a reverse algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \returns  The \a reverse algorithm returns \a void.
    ///
    template <typename BidirIter>
    void reverse(BidirIter first, BidirIter last);

    /// Reverses the order of the elements in the range [first, last).
    /// Behaves as if applying \a std::iter_swap to every pair of iterators
    /// first+i, (last-i) - 1 for each non-negative i < (last-first)/2.
    /// Executed according to the policy.
    ///
    /// \note   Complexity: Linear in the distance between \a first and \a last.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a reverse algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a reverse algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a reverse algorithm returns a \a hpx::future<void>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a void otherwise.
    ///
    template <typename ExPolicy, typename BidirIter>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, void> reverse(
        ExPolicy&& policy, BidirIter first, BidirIter last);

    ///////////////////////////////////////////////////////////////////////////
    /// Copies the elements from the range [first, last) to another range
    /// beginning at dest in such a way that the elements in the new
    /// range are in reverse order.
    /// Behaves as if by executing the assignment
    /// *(dest + (last - first) - 1 - i) = *(first + i) once for each
    /// non-negative i < (last - first)
    /// If the source and destination ranges (that is, [first, last) and
    /// [dest, dest+(last-first)) respectively) overlap, the
    /// behavior is undefined.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    /// \tparam OutIter     The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     output iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the begin of the destination range.
    ///
    /// The assignments in the parallel \a reverse_copy algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \returns  The \a reverse_copy algorithm returns an
    ///           \a OutIter.
    ///           The \a reverse_copy algorithm returns the output iterator to the
    ///           element in the destination range, one past the last element
    ///           copied.
    ///
    template <typename BidirIter, typename OutIter>
    OutIter reverse_copy(BidirIter first, BidirIter last, OutIter dest);

    /// Copies the elements from the range [first, last) to another range
    /// beginning at dest in such a way that the elements in the new
    /// range are in reverse order.
    /// Behaves as if by executing the assignment
    /// *(dest + (last - first) - 1 - i) = *(first + i) once for each
    /// non-negative i < (last - first)
    /// If the source and destination ranges (that is, [first, last) and
    /// [dest, dest+(last-first)) respectively) overlap, the
    /// behavior is undefined. Executed according to the policy.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    /// \tparam FwdIter     The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the begin of the destination range.
    ///
    /// The assignments in the parallel \a reverse_copy algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a reverse_copy algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a reverse_copy algorithm returns a
    ///           \a hpx::future<FwdIter>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a FwdIter
    ///           otherwise.
    ///           The \a reverse_copy algorithm returns the output iterator to the
    ///           element in the destination range, one past the last element
    ///           copied.
    ///
    template <typename ExPolicy, typename BidirIter, typename FwdIter>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter>
    reverse_copy(
        ExPolicy&& policy, BidirIter first, BidirIter last, FwdIter dest);

}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/copy.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/reverse.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/for_each.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>
#include <hpx/parallel/util/ranges_facilities.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // reverse
    namespace detail {

        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT template <typename Iter>
        struct reverse : public algorithm<reverse<Iter>, Iter>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            constexpr reverse() noexcept
              : algorithm<reverse, Iter>("reverse")
            {
            }

            template <typename ExPolicy, typename BidirIter, typename Sent>
            constexpr static BidirIter sequential(
                ExPolicy, BidirIter first, Sent last)
            {
                auto last2 = detail::advance_to_sentinel(first, last);
                if constexpr (std::random_access_iterator<BidirIter>)
                {
                    // the first half swaps with the second, through the
                    // dispatch point of the loop, which the datapar kernel
                    // overloads
                    sequential_reverse_n<ExPolicy>(first, last2,
                        static_cast<std::size_t>((last2 - first) / 2));
                }
                else
                {
                    // NOLINTNEXTLINE(bugprone-inc-dec-in-conditions)
                    for (auto tail = last2; !(first == tail || first == --tail);
                        ++first)
                    {
                        std::ranges::iter_swap(first, tail);
                    }
                }
                return last2;
            }

            template <typename ExPolicy, typename BidirIter, typename Sent>
            static decltype(auto) parallel(
                ExPolicy&& policy, BidirIter first, Sent last)
            {
                // Explicitly type last2 to resolve potential MSVC deduction issues
                BidirIter last2 = first;
                auto const size = detail::advance_and_get_distance(last2, last);

                // Use standard concepts for iterator checking
                if constexpr (std::random_access_iterator<BidirIter>)
                {
                    // the parts cover the first half, each swaps its elements
                    // with the mirrored ones through the dispatch point of
                    // the loop, which the datapar kernel overloads
                    // (partitioned as for_each, which gives each part its
                    // index)
                    auto f =
                        reverse_iteration<std::decay_t<ExPolicy>, BidirIter>{
                            last2};
                    // two elements, each read and written
                    auto const iteration_size = task_size_with_cost(
                        parts_iteration_cost_v<
                            sequential_reverse_n_t<policy_kind_t<ExPolicy>>,
                            BidirIter>,
                        util::detail::element_access_size<2, BidirIter,
                            BidirIter>());
                    return util::foreach_partitioner<ExPolicy>::call(
                        HPX_FORWARD(ExPolicy, policy), first,
                        static_cast<std::size_t>(size / 2),
                        hpx::threads::detail::with_task_size(
                            HPX_MOVE(f), iteration_size),
                        [last2](auto&&) -> BidirIter { return last2; });
                }
                else
                {
                    using destination_iterator =
                        std::reverse_iterator<BidirIter>;
                    using zip_iterator = hpx::util::zip_iterator<BidirIter,
                        destination_iterator>;
                    using reference = typename zip_iterator::reference;

                    return util::detail::convert_to_result(
                        for_each_n<zip_iterator>().call(
                            HPX_FORWARD(ExPolicy, policy),
                            hpx::util::zip_iterator(
                                first, destination_iterator(last2)),
                            size / 2,
                            hpx::threads::detail::with_task_size(
                                [](reference t) -> void {
                                    using hpx::get;
                                    std::ranges::swap(get<0>(t), get<1>(t));
                                },
                                // two elements, each read and written
                                util::detail::element_access_size<2, BidirIter,
                                    BidirIter>()),
                            hpx::identity_v),
                        [last2](auto) -> BidirIter { return last2; });
                }
            }
        };
        /// \endcond
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // reverse_copy
    namespace detail {
        /// \cond NOINTERNAL

        // sequential reverse_copy
        HPX_CXX_CORE_EXPORT template <typename BidirIt, typename Sent,
            typename OutIter>
        constexpr util::in_out_result<BidirIt, OutIter> sequential_reverse_copy(
            BidirIt first, Sent last, OutIter dest)
        {
            auto const end{hpx::ranges::next(first, last)};
            auto iter = end;
            while (first != iter)
            {
                *dest++ = *--iter;
            }
            return util::in_out_result<BidirIt, OutIter>{end, dest};
        }

        template <typename IterPair>
        struct reverse_copy : public algorithm<reverse_copy<IterPair>, IterPair>
        {
            constexpr reverse_copy() noexcept
              : algorithm<reverse_copy, IterPair>("reverse_copy")
            {
            }

            template <typename ExPolicy, typename BidirIter, typename Sent,
                typename OutIter>
            constexpr static util::in_out_result<BidirIter, OutIter> sequential(
                ExPolicy, BidirIter first, Sent last, OutIter dest_first)
            {
                return sequential_reverse_copy(first, last, dest_first);
            }

            template <typename ExPolicy, typename BidirIter, typename Sent,
                typename FwdIter>
            static decltype(auto) parallel(ExPolicy&& policy, BidirIter first,
                Sent last, FwdIter dest_first)
            {
                auto last2{hpx::ranges::next(first, last)};
                typedef std::reverse_iterator<BidirIter> iterator;

                return util::detail::convert_to_result(
                    detail::copy<util::in_out_result<iterator, FwdIter>>().call(
                        HPX_FORWARD(ExPolicy, policy), iterator(last2),
                        iterator(first), dest_first),
                    [last2](util::in_out_result<iterator, FwdIter> const& p)
                        -> util::in_out_result<BidirIter, FwdIter> {
                        return util::in_out_result<BidirIter, FwdIter>{
                            last2, p.out};
                    });
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::reverse
    HPX_CXX_CORE_EXPORT inline constexpr struct reverse_t final
      : hpx::detail::tag_dispatch<reverse_t,
            hpx::detail::tag_parallel_algorithm<reverse_t>>
    {
        template <typename BidirIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<BidirIter>
            )
        // clang-format on
        static void invoke_default(BidirIter first, BidirIter last)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            hpx::parallel::detail::reverse<BidirIter>().call(
                hpx::execution::sequenced_policy{}, first, last);
        }

        template <typename ExPolicy, typename BidirIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<BidirIter> &&
                hpx::is_execution_policy_v<ExPolicy>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, BidirIter first, BidirIter last)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            return parallel::util::detail::algorithm_result<ExPolicy>::get(
                hpx::parallel::detail::reverse<BidirIter>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last));
        }
    } reverse{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::reverse_copy
    HPX_CXX_CORE_EXPORT inline constexpr struct reverse_copy_t final
      : hpx::detail::tag_dispatch<reverse_copy_t,
            hpx::detail::tag_parallel_algorithm<reverse_copy_t>>
    {
        template <typename BidirIter, typename OutIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<BidirIter> &&
                hpx::traits::is_iterator_v<OutIter>
            )
        // clang-format on
        static OutIter invoke_default(
            BidirIter first, BidirIter last, OutIter dest)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            static_assert(std::output_iterator<OutIter,
                              hpx::traits::iter_value_t<BidirIter>>,
                "Required at least output iterator.");

            return parallel::util::get_second_element(
                parallel::detail::reverse_copy<
                    hpx::parallel::util::in_out_result<BidirIter, OutIter>>()
                    .call(
                        hpx::execution::sequenced_policy{}, first, last, dest));
        }

        template <typename ExPolicy, typename BidirIter, typename FwdIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<BidirIter> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, BidirIter first, BidirIter last, FwdIter dest)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return parallel::util::get_second_element(
                parallel::detail::reverse_copy<
                    hpx::parallel::util::in_out_result<BidirIter, FwdIter>>()
                    .call(HPX_FORWARD(ExPolicy, policy), first, last, dest));
        }
    } reverse_copy{};
}    // namespace hpx

#endif    // DOXYGEN
