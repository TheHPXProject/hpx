//  Copyright (c) 2014 Grant Mercer
//  Copyright (c) 2017-2024 Hartmut Kaiser
//  Copyright (c) 2020 Francisco Jose Tapia
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/nth_element.hpp
/// \page hpx::nth_element
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx {
    // clang-format off

    /// nth_element is a partial sorting algorithm that rearranges elements in
    /// [first, last) such that the element pointed at by nth is changed to
    /// whatever element would occur in that position if [first, last) were
    /// sorted and all of the elements before this new nth element are less
    /// than or equal to the elements after the new nth element.
    /// Executed according to the policy.
    ///
    /// \note   Complexity: Linear in std::distance(first, last) on average.
    ///         O(N) applications of the predicate, and O(N log N) swaps,
    ///         where N = last - first.
    ///
    /// \tparam RandomIt    The type of the source begin, nth, and end
    ///                     iterators used (deduced). This iterator type must
    ///                     meet the requirements of a random access iterator.
    /// \tparam Pred        Comparison function object which returns true if
    ///                     the first argument is less than the second. This defaults
    ///                     to std::less<>.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param nth          Refers to the iterator defining the sort partition
    ///                     point
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the comparison function object which
    ///                     returns true if the first argument is less than
    ///                     (i.e. is ordered before) the second.
    ///                     The signature of this
    ///                     comparison function should be equivalent to:
    ///                     \code
    ///                     bool cmp(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type must be such that an object of
    ///                     type \a randomIt can be dereferenced and then
    ///                     implicitly converted to Type. This defaults
    ///                     to std::less<>.
    ///
    /// The comparison operations in the parallel \a nth_element
    /// algorithm invoked without an execution policy object execute in
    /// sequential order in the calling thread.
    ///
    /// \returns  The \a nth_element algorithms returns nothing.
    ///
    template <typename RandomIt, typename Pred = hpx::parallel::detail::less>
    void nth_element(RandomIt first, RandomIt nth, RandomIt last, Pred&& pred = Pred());

    /// nth_element is a partial sorting algorithm that rearranges elements in
    /// [first, last) such that the element pointed at by nth is changed to
    /// whatever element would occur in that position if [first, last) were
    /// sorted and all of the elements before this new nth element are less
    /// than or equal to the elements after the new nth element.
    ///
    /// \note   Complexity: Linear in std::distance(first, last) on average.
    ///         O(N) applications of the predicate, and O(N log N) swaps,
    ///         where N = last - first.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam RandomIt    The type of the source begin, nth, and end
    ///                     iterators used (deduced). This iterator type must
    ///                     meet the requirements of a random access iterator.
    /// \tparam Pred        Comparison function object which returns true if
    ///                     the first argument is less than the second. This
    ///                     defaults to std::less<>.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param nth          Refers to the iterator defining the sort partition
    ///                     point
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the comparison function object which
    ///                     returns true if the first argument is less than
    ///                     (i.e. is ordered before) the second.
    ///                     The signature of this
    ///                     comparison function should be equivalent to:
    ///                     \code
    ///                     bool cmp(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type must be such that an object of
    ///                     type \a randomIt can be dereferenced and then
    ///                     implicitly converted to Type. This defaults
    ///                     to std::less<>.
    ///
    /// The comparison operations in the parallel \a nth_element invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a nth_element algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a nth_element algorithms returns nothing.
    ///
    template <typename ExPolicy, typename RandomIt,
        typename Pred = hpx::parallel::detail::less>
    void nth_element(ExPolicy&& policy, RandomIt first, RandomIt nth,
        RandomIt last, Pred&& pred = Pred());

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/contracts.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>

#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/pivot.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/minmax.hpp>
#include <hpx/parallel/algorithms/partial_sort.hpp>
#include <hpx/parallel/algorithms/partition.hpp>
#include <hpx/parallel/util/compare_projected.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // nth_element
    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        ///
        /// \brief : The element placed in the nth position is exactly the
        ///          element that would occur in this position if the range
        ///          was fully sorted. All the elements before this new nth
        ///          element are less than or equal to the elements after the
        ///          new nth element.
        ///
        /// \param first : iterator to the first element
        /// \param nth : iterator defining the sort partition point
        /// \param end : iterator to the element after the last in the range
        /// \param level : level of depth in the call from the root
        /// \param comp : object for to Compare elements
        /// \param proj : projection
        ///
        HPX_CXX_CORE_EXPORT template <class RandomIt, typename Compare,
            typename Proj>
        constexpr void nth_element_seq(RandomIt first, RandomIt nth,
            RandomIt end, std::uint32_t const level, Compare&& comp,
            Proj&& proj)
        {
            using wrapped_comp_type =
                hpx::parallel::util::compare_projected<std::decay_t<Compare>,
                    std::decay_t<Proj>>;

            constexpr std::uint32_t nmin_sort = 24;
            auto nelem = end - first;

            // Check  the special conditions
            if (nth == first)
            {
                RandomIt it = first;
                if constexpr (std::copyable<std::iter_value_t<RandomIt>>)
                {
                    it = detail::min_element<RandomIt>().call(
                        hpx::execution::seq, first, end,
                        HPX_FORWARD(Compare, comp), HPX_FORWARD(Proj, proj));
                }
                else
                {
                    // (detail::min_element copies the elements)
                    it = std::min_element(
                        first, end, wrapped_comp_type(comp, proj));
                }

                if (it != first)
                {
                    std::ranges::iter_swap(it, first);
                }

                return;
            }

            if (nelem < nmin_sort)
            {
                detail::sort<RandomIt>().call(hpx::execution::seq, first, end,
                    HPX_FORWARD(Compare, comp), HPX_FORWARD(Proj, proj));
                return;
            }

            if (level == 0)
            {
                std::nth_element(
                    first, nth, end, wrapped_comp_type(comp, proj));
                return;
            }

            // Filter the range and check which part contains the nth element
            RandomIt c_last = filter(first, end, wrapped_comp_type(comp, proj));

            if (c_last == nth)
                return;

            if (nth < c_last)
            {
                nth_element_seq(first, nth, c_last, level - 1,
                    HPX_FORWARD(Compare, comp), HPX_FORWARD(Proj, proj));
            }
            else
            {
                nth_element_seq(c_last + 1, nth, end, level - 1,
                    HPX_FORWARD(Compare, comp), HPX_FORWARD(Proj, proj));
            }
        }

        HPX_CXX_CORE_EXPORT template <typename Iter>
        struct nth_element : algorithm<nth_element<Iter>, Iter>
        {
            // (the elements are written by partition, which takes care of those
            // that share memory, and by the calling thread)
            constexpr nth_element() noexcept
              : algorithm<nth_element, Iter>("nth_element")
            {
            }

            template <typename ExPolicy, typename RandomIt, typename Sent,
                typename Pred, typename Proj>
            static constexpr RandomIt sequential(ExPolicy, RandomIt first,
                RandomIt nth, Sent last, Pred&& pred, Proj&& proj)
            {
                auto end = detail::advance_to_sentinel(first, last);
                auto nelem = end - first;
                if (nelem == 0 || nth == end)
                    return end;

                HPX_ASSERT(nelem >= 0 && nth - first + 1 > 0 &&
                    nth - first + 1 <= nelem);

                uint32_t level = detail::nbits64(nelem) * 2;
                detail::nth_element_seq(first, nth, end, level,
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));

                return end;
            }

            // The partitioning of the policy path: partitions [first, last)
            // around the pivot (with a parallel partition) until the nth
            // element is in place. Returns the end of the range.
            template <typename ExPolicy, typename RandomIt, typename Sent,
                typename Comp>
            static RandomIt partition_around_nth(ExPolicy&& policy,
                RandomIt first, RandomIt const nth, Sent last, Comp& comp)
            {
                RandomIt last_iter = detail::advance_to_sentinel(first, last);
                RandomIt const return_last = last_iter;

                // a range of one element is already in place, and pivot9
                // needs at least two
                while (last_iter - first > 1)
                {
                    detail::pivot9(first, last_iter, comp);

                    RandomIt partition_iter =
                        hpx::parallel::detail::partition<RandomIt>().call(
                            policy, first + 1, last_iter,
                            before_pivot<RandomIt, Comp>{
                                pivot_element<RandomIt>(first), comp},
                            hpx::identity_v);

                    --partition_iter;

                    // swap first element and partitionIter (ending element of
                    // first group)
                    std::ranges::iter_swap(first, partition_iter);

                    // if nth element < partitioned index, it lies in
                    // [first, partitionIter)
                    if (partition_iter < nth)
                    {
                        first = partition_iter + 1;
                    }
                    // else it lies in [partitionIter + 1, last)
                    else if (partition_iter > nth)
                    {
                        last_iter = partition_iter;
                    }
                    else
                    {
                        // partitionIter == nth
                        break;
                    }
                }
                return return_last;
            }

            template <typename ExPolicy, typename RandomIt, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, RandomIt first,
                RandomIt nth, Sent last, Pred&& pred, Proj&& proj)
            {
                using wrapped_comp_type =
                    hpx::parallel::util::compare_projected<std::decay_t<Pred>,
                        std::decay_t<Proj>>;

                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                if constexpr (has_scheduler_executor)
                {
                    namespace ex = hpx::execution::experimental;
                    return ex::just(first, nth, last) |
                        ex::then([comp = wrapped_comp_type(
                                      HPX_FORWARD(Pred, pred),
                                      HPX_FORWARD(Proj, proj))](RandomIt begin,
                                     RandomIt nth_it,
                                     RandomIt end) mutable -> RandomIt {
                            auto last_iter =
                                detail::advance_to_sentinel(begin, end);

                            if (nth_it == last_iter)
                            {
                                return last_iter;
                            }

                            // the loop narrows down last_iter, return the
                            // end of the input range
                            RandomIt return_last = last_iter;

                            // a range of one element is already in place,
                            // and pivot9 needs at least two
                            while (last_iter - begin > 1)
                            {
                                detail::pivot9(begin, last_iter, comp);

                                RandomIt partition_iter =
                                    hpx::parallel::detail::partition<RandomIt>()
                                        .sequential(hpx::execution::seq,
                                            begin + 1, last_iter,
                                            before_pivot<RandomIt,
                                                wrapped_comp_type>{
                                                pivot_element<RandomIt>(begin),
                                                comp},
                                            hpx::identity_v);

                                --partition_iter;

                                // swap first element and partitionIter
                                // (ending element of first group)
                                std::ranges::iter_swap(begin, partition_iter);

                                // if nth element < partitioned index,
                                // it lies in [first, partitionIter)
                                if (partition_iter < nth_it)
                                {
                                    begin = partition_iter + 1;
                                }
                                // else it lies in [partitionIter + 1, last)
                                else if (partition_iter > nth_it)
                                {
                                    last_iter = partition_iter;
                                }
                                else
                                {
                                    // partitionIter == nth
                                    break;
                                }
                            }

                            return return_last;
                        });
                }
                else
                {
                    if (first == last)
                    {
                        return util::detail::algorithm_result<ExPolicy,
                            RandomIt>::get(HPX_MOVE(first));
                    }

                    if (nth == last)
                    {
                        return util::detail::algorithm_result<ExPolicy,
                            RandomIt>::get(HPX_MOVE(nth));
                    }

                    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
                    {
                        // run the partitioning on the policy's executor, so
                        // that the caller gets the future right away; errors
                        // while setting up the task go into the future, too
                        try
                        {
                            return util::detail::algorithm_result<ExPolicy,
                                RandomIt>::
                                get(execution::async_execute(policy.executor(),
                                    [policy = policy(hpx::execution::non_task),
                                        first, nth, last,
                                        comp = wrapped_comp_type(
                                            HPX_FORWARD(Pred, pred),
                                            HPX_FORWARD(Proj,
                                                proj))]() mutable -> RandomIt {
                                        using non_task_policy =
                                            std::decay_t<decltype(policy)>;
                                        try
                                        {
                                            return partition_around_nth(
                                                policy, first, nth, last, comp);
                                        }
                                        catch (...)
                                        {
                                            // rethrows into the future (or
                                            // terminates for unsequenced
                                            // policies)
                                            using handler =
                                                detail::handle_exception<
                                                    non_task_policy, RandomIt>;
                                            auto ep = std::current_exception();
                                            using result_type =
                                                decltype(handler::call(ep));
                                            if constexpr (std::is_same_v<
                                                              result_type,
                                                              RandomIt>)
                                            {
                                                return handler::call(ep);
                                            }
                                            else
                                            {
                                                return handler::call(ep).get();
                                            }
                                        }
                                    }));
                        }
                        catch (...)
                        {
                            return util::detail::algorithm_result<ExPolicy,
                                RandomIt>::get(detail::
                                    handle_exception<ExPolicy, RandomIt>::call(
                                        std::current_exception()));
                        }
                    }
                    else
                    {
                        try
                        {
                            auto comp =
                                wrapped_comp_type(HPX_FORWARD(Pred, pred),
                                    HPX_FORWARD(Proj, proj));
                            return util::detail::
                                algorithm_result<ExPolicy, RandomIt>::get(
                                    partition_around_nth(
                                        policy(hpx::execution::non_task), first,
                                        nth, last, comp));
                        }
                        catch (...)
                        {
                            return util::detail::algorithm_result<ExPolicy,
                                RandomIt>::get(detail::
                                    handle_exception<ExPolicy, RandomIt>::call(
                                        std::current_exception()));
                        }
                    }
                }
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::nth_element
    HPX_CXX_CORE_EXPORT inline constexpr struct nth_element_t final
      : hpx::detail::tag_dispatch<nth_element_t,
            hpx::detail::tag_parallel_algorithm<nth_element_t>>
    {
        template <typename RandomIt,
            typename Pred = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<RandomIt> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<RandomIt>::value_type,
                    typename std::iterator_traits<RandomIt>::value_type
                >
            )
        // clang-format on
        static void invoke_default(RandomIt first, RandomIt nth, RandomIt last,
            Pred pred = Pred()) HPX_PRE(first <= nth && nth <= last)
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "Requires at least random iterator.");

            hpx::parallel::detail::nth_element<RandomIt>().call(
                hpx::execution::seq, first, nth, last, HPX_MOVE(pred),
                hpx::identity_v);
        }

        template <typename ExPolicy, typename RandomIt,
            typename Pred = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<RandomIt> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<RandomIt>::value_type,
                    typename std::iterator_traits<RandomIt>::value_type
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, RandomIt first,
            RandomIt nth, RandomIt last, Pred pred = Pred())
            HPX_PRE(first <= nth && nth <= last)
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "Requires at least random iterator.");

            return hpx::parallel::util::detail::algorithm_result<ExPolicy>::get(
                hpx::parallel::detail::nth_element<RandomIt>().call(
                    HPX_FORWARD(ExPolicy, policy), first, nth, last,
                    HPX_MOVE(pred), hpx::identity_v));
        }
    } nth_element{};
}    // namespace hpx

#endif
