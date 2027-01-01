//  Copyright (c) 2014-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/uninitialized_default_construct.hpp
/// \page hpx::uninitialized_default_construct, hpx::uninitialized_default_construct_n
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {

    /// Constructs objects of type \c iterator_traits<ForwardIt>::value_type
    /// in the uninitialized storage designated by the range
    /// by default-initialization. If an exception is thrown during the
    /// initialization, the function has no effects.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a uninitialized_default_construct
    /// algorithm invoked without an execution policy object will execute in
    /// sequential order in the calling thread.
    ///
    /// \returns  The \a uninitialized_default_construct algorithm
    ///           returns nothing
    ///
    template <typename FwdIter>
    void uninitialized_default_construct(FwdIter first, FwdIter last);

    /// Constructs objects of type \c iterator_traits<ForwardIt>::value_type
    /// in the uninitialized storage designated by the range
    /// by default-initialization. If an exception is thrown during the
    /// initialization, the function has no effects. Executed according
    /// to the policy.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a uninitialized_default_construct
    /// algorithm invoked with an execution policy object of type \a
    /// sequenced_policy execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a uninitialized_default_construct
    /// algorithm invoked with an execution policy object of type \a
    /// parallel_policy or \a parallel_task_policy are permitted to execute
    /// in an unordered fashion in unspecified threads, and indeterminately
    /// sequenced within each thread.
    ///
    /// \returns  The \a uninitialized_default_construct algorithm returns a
    ///           \a hpx::future<void>, if the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and returns nothing
    ///           otherwise.
    ///
    template <typename ExPolicy, typename FwdIter>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy>
    uninitialized_default_construct(
        ExPolicy&& policy, FwdIter first, FwdIter last);

    /// Constructs objects of type \c iterator_traits<ForwardIt>::value_type
    /// in the uninitialized storage designated by the range
    /// [first, first + count) by default-initialization. If an exception
    /// is thrown during the initialization, the function has no effects.
    ///
    /// \note   Complexity: Performs exactly \a count assignments, if
    ///         count > 0, no assignments otherwise.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam Size        The type of the argument specifying the number of
    ///                     elements to apply \a f to.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param count        Refers to the number of elements starting at
    ///                     \a first the algorithm will be applied to.
    ///
    /// \returns  The \a uninitialized_default_construct_n algorithm returns a
    ///           returns \a FwdIter.
    ///           The \a uninitialized_default_construct_n algorithm returns
    ///           the iterator to the element in the source range, one past
    ///           the last element constructed.
    ///
    template <typename FwdIter, typename Size>
    FwdIter uninitialized_default_construct_n(FwdIter first, Size count);

    /// Constructs objects of type \c iterator_traits<ForwardIt>::value_type
    /// in the uninitialized storage designated by the range
    /// [first, first + count) by default-initialization. If an exception
    /// is thrown during the initialization, the function has no effects.
    /// Executed according to the policy.
    ///
    /// \note   Complexity: Performs exactly \a count assignments, if
    ///         count > 0, no assignments otherwise.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Size        The type of the argument specifying the number of
    ///                     elements to apply \a f to.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param count        Refers to the number of elements starting at
    ///                     \a first the algorithm will be applied to.
    ///
    /// The assignments in the parallel \a uninitialized_default_construct_n
    /// algorithm invoked with an execution policy object of type
    /// \a sequenced_policy execute in sequential order in the
    /// calling thread.
    ///
    /// The assignments in the parallel \a uninitialized_default_construct_n
    /// algorithm invoked with an execution policy object of type
    /// \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an
    /// unordered fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a uninitialized_default_construct_n algorithm returns a
    ///           \a hpx::future<FwdIter> if the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a FwdIter otherwise.
    ///           The \a uninitialized_default_construct_n algorithm returns
    ///           the iterator to the element in the source range, one past
    ///           the last element constructed.
    ///
    template <typename ExPolicy, typename FwdIter, typename Size>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter>
    uninitialized_default_construct_n(
        ExPolicy&& policy, FwdIter first, Size count);
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/clear_container.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner_with_cleanup.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // uninitialized_default_construct
    namespace detail {
        /// \cond NOINTERNAL

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
            typename Sent>
        Iter sequential_uninitialized_default_construct(
            ExPolicy&& policy, Iter first, Sent last)
        {
            using value_type = typename std::iterator_traits<Iter>::value_type;

            return util::loop_with_cleanup(
                HPX_FORWARD(ExPolicy, policy), first, last,
                [](Iter it) -> void { ::new (std::addressof(*it)) value_type; },
                [](Iter it) -> void { std::destroy_at(std::addressof(*it)); });
        }

        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter>
        InIter sequential_uninitialized_default_construct_n(
            ExPolicy&& policy, InIter first, std::size_t count)
        {
            using value_type =
                typename std::iterator_traits<InIter>::value_type;

            return util::loop_with_cleanup_n(
                HPX_FORWARD(ExPolicy, policy), first, count,
                [](InIter it) -> void {
                    ::new (std::addressof(*it)) value_type;
                },
                [](InIter it) -> void {
                    std::destroy_at(std::addressof(*it));
                });
        }

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter>
        decltype(auto) parallel_uninitialized_default_construct_n(
            ExPolicy&& policy, FwdIter first, std::size_t count)
        {
            constexpr bool has_scheduler_executor =
                hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

            using value_type =
                typename std::iterator_traits<FwdIter>::value_type;

            if constexpr (!has_scheduler_executor)
            {
                // (there is nothing to do for elements whose default
                // initialization does nothing)
                if (std::is_trivially_default_constructible_v<value_type> ||
                    count == 0)
                {
                    std::advance(first, count);
                    return util::detail::algorithm_result<ExPolicy,
                        FwdIter>::get(HPX_MOVE(first));
                }
            }

            using partition_result_type = std::pair<FwdIter, FwdIter>;

            constexpr bool needs_cleanup =
                util::constructing_needs_cleanup_v<FwdIter,
                    std::is_nothrow_default_constructible_v<value_type>>;

            return util::construct_partitioner<needs_cleanup, ExPolicy, FwdIter,
                partition_result_type>::
                call(
                    HPX_FORWARD(ExPolicy, policy), first, count,
                    [policy](FwdIter it, std::size_t part_size) mutable
                        -> partition_result_type {
                        return std::make_pair(it,
                            sequential_uninitialized_default_construct_n(
                                policy, it, part_size));
                    },
                    // finalize, called once if no error occurred
                    [first, count](auto&&... data) mutable -> FwdIter {
                        static_assert(sizeof...(data) < 2);

                        // make sure iterators embedded in function object that is
                        // attached to futures are invalidated
                        util::detail::clear_container(data...);

                        std::advance(first, count);
                        return first;
                    },
                    // cleanup function, called for each partition which
                    // didn't fail, but only if at least one failed
                    [](partition_result_type&& r) -> void {
                        while (r.first != r.second)
                        {
                            std::destroy_at(std::addressof(*r.first));
                            ++r.first;
                        }
                    });
        }
        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename FwdIter>
        struct uninitialized_default_construct
          : public algorithm<uninitialized_default_construct<FwdIter>, FwdIter>
        {
            constexpr uninitialized_default_construct() noexcept
              : algorithm<uninitialized_default_construct, FwdIter>(
                    "uninitialized_default_construct")
            {
            }

            template <typename ExPolicy, typename Sent>
            static FwdIter sequential(
                ExPolicy&& policy, FwdIter first, Sent last)
            {
                return sequential_uninitialized_default_construct(
                    HPX_FORWARD(ExPolicy, policy), first, last);
            }

            template <typename ExPolicy, typename Sent>
            static decltype(auto) parallel(
                ExPolicy&& policy, FwdIter first, Sent last)
            {
                return parallel_uninitialized_default_construct_n(
                    HPX_FORWARD(ExPolicy, policy), first,
                    detail::distance(first, last));
            }
        };
        /// \endcond
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // uninitialized_default_construct_n
    namespace detail {
        /// \cond NOINTERNAL

        HPX_CXX_CORE_EXPORT template <typename FwdIter>
        struct uninitialized_default_construct_n
          : public algorithm<uninitialized_default_construct_n<FwdIter>,
                FwdIter>
        {
            constexpr uninitialized_default_construct_n() noexcept
              : algorithm<uninitialized_default_construct_n, FwdIter>(
                    "uninitialized_default_construct_n")
            {
            }

            template <typename ExPolicy>
            static FwdIter sequential(
                ExPolicy&& policy, FwdIter first, std::size_t count)
            {
                return sequential_uninitialized_default_construct_n(
                    HPX_FORWARD(ExPolicy, policy), first, count);
            }

            template <typename ExPolicy>
            static decltype(auto) parallel(
                ExPolicy&& policy, FwdIter first, std::size_t count)
            {
                return parallel_uninitialized_default_construct_n(
                    HPX_FORWARD(ExPolicy, policy), first, count);
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::uninitialized_default_construct
    HPX_CXX_CORE_EXPORT inline constexpr struct
        uninitialized_default_construct_t final
      : hpx::detail::tag_dispatch<uninitialized_default_construct_t,
            hpx::detail::tag_parallel_algorithm<
                uninitialized_default_construct_t>>
    {
        template <typename FwdIter, typename Sent>
        // clang-format off
            requires (
                std::forward_iterator<FwdIter> &&
                hpx::traits::is_iterator_v<Sent>
            )
        // clang-format on
        static void invoke_default(FwdIter first, Sent last)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            hpx::parallel::detail::uninitialized_default_construct<FwdIter>()
                .call(hpx::execution::seq, first, last);
        }

        template <typename ExPolicy, typename FwdIter, typename Sent>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                std::forward_iterator<FwdIter> &&
                hpx::traits::is_iterator_v<Sent>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, Sent last)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            using result_type =
                typename hpx::parallel::util::detail::algorithm_result<
                    ExPolicy>::type;

            return hpx::util::void_guard<result_type>(),
                   hpx::parallel::detail::uninitialized_default_construct<
                       FwdIter>()
                       .call(HPX_FORWARD(ExPolicy, policy), first, last);
        }
    } uninitialized_default_construct{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::uninitialized_default_construct_n
    HPX_CXX_CORE_EXPORT inline constexpr struct
        uninitialized_default_construct_n_t final
      : hpx::detail::tag_dispatch<uninitialized_default_construct_n_t,
            hpx::detail::tag_parallel_algorithm<
                uninitialized_default_construct_n_t>>
    {
        template <typename FwdIter, typename Size>
        // clang-format off
            requires (
                std::forward_iterator<FwdIter> &&
                std::is_integral_v<Size>
            )
        // clang-format on
        static FwdIter invoke_default(FwdIter first, Size count)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            // if count is representing a negative value, we do nothing
            if (hpx::parallel::detail::is_negative(count))
            {
                return first;
            }

            return hpx::parallel::detail::uninitialized_default_construct_n<
                FwdIter>()
                .call(hpx::execution::seq, first,
                    static_cast<std::size_t>(count));
        }

        template <typename ExPolicy, typename FwdIter, typename Size>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                std::forward_iterator<FwdIter> &&
                std::is_integral_v<Size>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, Size count)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            constexpr bool has_scheduler_executor =
                hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

            // if count is representing a negative value, we do nothing
            if (hpx::parallel::detail::is_negative(count))
            {
                if constexpr (has_scheduler_executor)
                {
                    count = static_cast<Size>(0);
                }
                else
                {
                    return parallel::util::detail::algorithm_result<ExPolicy,
                        FwdIter>::get(HPX_MOVE(first));
                }
            }

            return hpx::parallel::detail::uninitialized_default_construct_n<
                FwdIter>()
                .call(HPX_FORWARD(ExPolicy, policy), first,
                    static_cast<std::size_t>(count));
        }
    } uninitialized_default_construct_n{};
}    // namespace hpx

#endif    // DOXYGEN
