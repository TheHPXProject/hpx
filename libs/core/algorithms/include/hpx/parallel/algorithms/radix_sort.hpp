//  Copyright (c) 2026 Arivoli Ramamoorthy
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::radix_sort
/// \headerfile hpx/algorithm.hpp

// Implementation: in-place parallel MSD radix sort (IPS^2Ra, Axtmann et al.,
// ACM TOPC 2022), with a counting sort for the last byte, an LSD radix sort
// for short ranges and a blockwise sequential MSD radix sort.

#pragma once

#if defined(DOXYGEN)

namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Sorts the elements in the range [first, last) in ascending order of
    /// their integral keys, using an in-place MSD radix sort (IPS2Ra, see
    /// Axtmann et al., "Engineering In-place (Shared-memory) Sorting
    /// Algorithms", ACM TOPC 2022). The key of an element is the result of
    /// applying \a proj to it; it must be of an integral type other than
    /// bool. The order of elements with equal keys is not guaranteed to be
    /// preserved.
    ///
    /// \note   Complexity: O(N * W / 8) element moves and key extractions,
    ///         where N = std::distance(first, last) and W is the number of
    ///         bits in the key type, plus O(N log N) comparisons for the
    ///         small partitions sorted by comparison. Digits that are equal
    ///         in all keys are skipped. Auxiliary memory is independent of N.
    ///
    /// \tparam RandomIt    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     random access iterator.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param proj         Specifies the function (or function object) which
    ///                     yields the integral key of an element.
    ///
    /// The assignments in the parallel \a radix_sort algorithm invoked
    /// without an execution policy object execute in sequential order in the
    /// calling thread.
    ///
    template <typename RandomIt, typename Proj = hpx::identity>
    void radix_sort(RandomIt first, RandomIt last, Proj proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Sorts the elements in the range [first, last) in ascending order of
    /// their integral keys, using an in-place MSD radix sort (IPS2Ra, see
    /// Axtmann et al., "Engineering In-place (Shared-memory) Sorting
    /// Algorithms", ACM TOPC 2022). The key of an element is the result of
    /// applying \a proj to it; it must be of an integral type other than
    /// bool. The order of elements with equal keys is not guaranteed to be
    /// preserved.
    ///
    /// \note   Complexity: O(N * W / 8) element moves and key extractions,
    ///         where N = std::distance(first, last) and W is the number of
    ///         bits in the key type, plus O(N log N) comparisons for the
    ///         small partitions sorted by comparison. Digits that are equal
    ///         in all keys are skipped. Auxiliary memory is O(P * B * 256)
    ///         elements, where P is the number of threads used and B the
    ///         block size (2 KiB worth of elements).
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam RandomIt    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     random access iterator.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param proj         Specifies the function (or function object) which
    ///                     yields the integral key of an element.
    ///
    /// The application of function objects in parallel algorithm
    /// invoked with an execution policy object of type
    /// \a sequenced_policy execute in sequential order in the
    /// calling thread.
    ///
    /// The application of function objects in parallel algorithm
    /// invoked with an execution policy object of type
    /// \a parallel_policy or \a parallel_task_policy are
    /// permitted to execute in an unordered fashion in unspecified
    /// threads, and indeterminately sequenced within each thread.
    ///
    /// \returns  The \a radix_sort algorithm returns a
    ///           \a hpx::future<void> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and returns \a void
    ///           otherwise.
    ///
    template <typename ExPolicy, typename RandomIt,
        typename Proj = hpx::identity>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy> radix_sort(
        ExPolicy&& policy, RandomIt first, RandomIt last, Proj proj = Proj());

    // clang-format on
}    // namespace hpx

#else

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/radix_sort_engine.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // Strict integral (non-bool) key trait alias for hpx::radix_sort's public API.
    template <typename T>
    struct radix_key_traits : sort_radix_key_traits<T>
    {
        static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>,
            "hpx::radix_sort supports integral (non-bool) keys only.");
        using unsigned_t = typename sort_radix_key_traits<T>::unsigned_type;
        static constexpr int bits = sort_radix_key_traits<T>::num_bits;
    };

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Proj>
    inline constexpr bool is_radix_sort_key_v =
        std::is_integral_v<radix_sort_key_t<Iter, Proj>> &&
        !std::is_same_v<radix_sort_key_t<Iter, Proj>, bool>;

    HPX_CXX_CORE_EXPORT template <typename RandomIt>
    struct radix_sort_algo
      : public algorithm<radix_sort_algo<RandomIt>, RandomIt>
    {
        // (elements that share memory are sorted by a single thread, see
        // radix_sort_parallel_engine)
        constexpr radix_sort_algo() noexcept
          : algorithm<radix_sort_algo, RandomIt>("radix_sort")
        {
        }

        template <typename Proj>
        static constexpr int start_shift() noexcept
        {
            return radix_key_traits<radix_sort_key_t<RandomIt, Proj>>::bits -
                radix_sort_bits_per_pass;
        }
        template <typename ExPolicy, typename Sent, typename Proj>
        static RandomIt sequential(
            ExPolicy, RandomIt first, Sent last, Proj proj)
        {
            RandomIt const last_iter = detail::advance_to_sentinel(first, last);
            radix_detail::radix_sort_seq_dispatch<
                hpx::parallel::detail::policy_kind_no_unseq_t<ExPolicy>>(first,
                static_cast<std::size_t>(last_iter - first),
                start_shift<Proj>(), proj);
            return last_iter;
        }
        template <typename ExPolicy, typename Sent, typename Proj>
        static util::detail::algorithm_result_t<ExPolicy, RandomIt> parallel(
            ExPolicy&& policy, RandomIt first, Sent last, Proj proj)
        {
            using algorithm_result =
                util::detail::algorithm_result<ExPolicy, RandomIt>;
            RandomIt const last_iter = detail::advance_to_sentinel(first, last);
            auto sort_fn = [policy, first, last_iter,
                               proj = HPX_MOVE(proj)]() mutable -> RandomIt {
                using non_task_policy =
                    decltype(hpx::execution::experimental::to_non_task(policy));
                try
                {
                    std::size_t const n =
                        static_cast<std::size_t>(last_iter - first);
                    if (n < 2)
                        return last_iter;
                    using T = std::iter_value_t<RandomIt>;
                    std::size_t const cores =
                        hpx::execution::experimental::processing_units_count(
                            policy.parameters(), policy.executor(),
                            radix_sort_element_time<T>(radix_sort_passes(n)),
                            n);
                    radix_detail::radix_sort_parallel_engine(
                        policy, first, n, start_shift<Proj>(), proj, cores);
                    return last_iter;
                }
                catch (...)
                {
                    using exc_ret_t =
                        decltype(detail::handle_exception<non_task_policy,
                            RandomIt>::call(std::current_exception()));
                    if constexpr (std::is_same_v<exc_ret_t, RandomIt>)
                        return detail::handle_exception<non_task_policy,
                            RandomIt>::call(std::current_exception());
                    else
                        return detail::handle_exception<non_task_policy,
                            RandomIt>::call(std::current_exception())
                            .get();
                }
            };
            try
            {
                if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
                    return algorithm_result::get(execution::async_execute(
                        policy.executor(), HPX_MOVE(sort_fn)));
                else
                    return algorithm_result::get(sort_fn());
            }
            catch (...)
            {
                return algorithm_result::get(
                    detail::handle_exception<ExPolicy, RandomIt>::call(
                        std::current_exception()));
            }
        }
    };
}    // namespace hpx::parallel::detail

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::radix_sort.
    HPX_CXX_CORE_EXPORT inline constexpr struct radix_sort_t final
      : hpx::detail::tag_dispatch<radix_sort_t,
            hpx::detail::tag_parallel_algorithm<radix_sort_t>>
    {
        template <typename RandomIt, typename Proj = hpx::identity>
            requires(hpx::traits::is_iterator_v<RandomIt> &&
                hpx::parallel::detail::is_radix_sort_key_v<RandomIt, Proj>)
        static void invoke_default(
            RandomIt first, RandomIt last, Proj proj = Proj())
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "hpx::radix_sort requires a random access iterator.");

            hpx::parallel::detail::radix_sort_algo<RandomIt>().call(
                hpx::execution::seq, first, last, HPX_MOVE(proj));
        }

        template <typename ExPolicy, typename RandomIt,
            typename Proj = hpx::identity>
            requires(hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<RandomIt> &&
                hpx::parallel::detail::is_radix_sort_key_v<RandomIt, Proj>)
        static parallel::util::detail::algorithm_result_t<ExPolicy>
        invoke_default(ExPolicy&& policy, RandomIt first, RandomIt last,
            Proj proj = Proj())
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "hpx::radix_sort requires a random access iterator.");

            using result_type =
                typename hpx::parallel::util::detail::algorithm_result<
                    ExPolicy>::type;

            return hpx::util::void_guard<result_type>(),
                   hpx::parallel::detail::radix_sort_algo<RandomIt>().call(
                       HPX_FORWARD(ExPolicy, policy), first, last,
                       HPX_MOVE(proj));
        }
    } radix_sort{};
}    // namespace hpx

#endif    // DOXYGEN
