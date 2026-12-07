//  Copyright (c) 2018 Christopher Ogle
//  Copyright (c) 2020-2023 Hartmut Kaiser
//  Copyright (c) 2022 Dimitra Karatza
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/container_algorithms/count.hpp
/// \page hpx::ranges::count, hpx::ranges::count_if
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx { namespace ranges {
    // clang-format off

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts the elements that are equal to
    /// the given \a value.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first comparisons.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the comparisons.
    /// \tparam Rng         The type of the source range used (deduced).
    ///                     The iterators extracted from this range type must
    ///                     meet the requirements of a random access iterator.
    /// \tparam T           The type of the value to search for (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param rng          Refers to the sequence of elements the algorithm
    ///                     will be applied to.
    /// \param value        The value to search for.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// The comparisons in the parallel \a count algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// \note The comparisons in the parallel \a count algorithm invoked with
    ///       an execution policy object of type \a parallel_policy or
    ///       \a parallel_task_policy are permitted to execute in an unordered
    ///       fashion in unspecified threads, and indeterminately sequenced
    ///       within each thread.
    ///
    /// \returns  The \a count algorithm returns a
    ///           \a hpx::future<difference_type> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a difference_type otherwise (where \a difference_type
    ///           is defined by \a std::iterator_traits<FwdIter>::difference_type.
    ///           The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    /// \note Policy overloads require random access iterators and sized
    ///       sentinels, or random access ranges that are also sized ranges.
    ///
    template <typename ExPolicy, typename Rng,
        typename Proj = hpx::identity,
        typename T = std::remove_cvref_t<std::invoke_result_t<Proj&,
            std::iter_value_t<std::ranges::iterator_t<Rng>>&>>>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        std::ranges::range_difference_t<Rng>>
    count(ExPolicy&& policy, Rng&& rng, T&& value, Proj proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts the elements that are equal to
    /// the given \a value.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first comparisons.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the comparisons.
    /// \tparam Iter        The type of the source iterators used for the
    ///                     range (deduced).
    /// \tparam Sent        The type of the source sentinel (deduced). This
    ///                     sentinel type must be a sized sentinel for InIter.
    /// \tparam T           The type of the value to search for (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param value        The value to search for.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// The comparisons in the parallel \a count algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// \note The comparisons in the parallel \a count algorithm invoked with
    ///       an execution policy object of type \a parallel_policy or
    ///       \a parallel_task_policy are permitted to execute in an unordered
    ///       fashion in unspecified threads, and indeterminately sequenced
    ///       within each thread.
    ///
    /// \returns  The \a count algorithm returns a
    ///           \a hpx::future<difference_type> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a difference_type otherwise (where \a difference_type
    ///           is defined by \a std::iterator_traits<FwdIter>::difference_type.
    ///           The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    /// \note Policy overloads require random access iterators and sized
    ///       sentinels, or random access ranges that are also sized ranges.
    ///
    template <typename ExPolicy, typename Iter, typename Sent,
        typename Proj = hpx::identity,
        typename T = std::remove_cvref_t<
            std::invoke_result_t<Proj&, std::iter_value_t<Iter>&>>>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        std::iter_difference_t<Iter>>
    count(ExPolicy&& policy, Iter first, Sent last, T&& value,
        Proj proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts the elements that are equal to
    /// the given \a value.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first comparisons.
    ///
    /// \tparam Rng         The type of the source range used (deduced).
    ///                     The iterators extracted from this range type must
    ///                     meet the requirements of an input iterator.
    /// \tparam T           The type of the value to search for (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param rng          Refers to the sequence of elements the algorithm
    ///                     will be applied to.
    /// \param value        The value to search for.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \returns  The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    template <typename Rng,
        typename Proj = hpx::identity,
        typename T = typename hpx::parallel::traits::projected<
            std::ranges::iterator_t<Rng>, Proj>::value_type>
    typename std::iterator_traits<typename hpx::traits::range_traits<
        Rng>::iterator_type>::difference_type
    count(Rng&& rng, T const& value, Proj&& proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts the elements that are equal to
    /// the given \a value.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first comparisons.
    ///
    /// \tparam Iter        The type of the source iterators used for the
    ///                     range (deduced).
    /// \tparam Sent        The type of the source sentinel (deduced). This
    ///                     sentinel type must be a sentinel for InIter.
    /// \tparam T           The type of the value to search for (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param value        The value to search for.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \returns  The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    template <typename Iter, typename Sent,
        typename Proj = hpx::identity,
        typename T = typename hpx::parallel::traits::projected<Iter,
            Proj>::value_type>
    typename std::iterator_traits<Iter>::difference_type
    count(Iter first, Sent last, T const& value, Proj&& proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts elements for which predicate
    /// \a f returns true.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first applications of
    ///         the predicate.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the comparisons.
    /// \tparam Rng         The type of the source range used (deduced).
    ///                     The iterators extracted from this range type must
    ///                     meet the requirements of a random access iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a count_if requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    //
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param rng          Refers to the sequence of elements the algorithm
    ///                     will be applied to.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last).This is an
    ///                     unary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \note The assignments in the parallel \a count_if algorithm invoked with
    ///       an execution policy object of type \a sequenced_policy
    ///       execute in sequential order in the calling thread.
    /// \note The assignments in the parallel \a count_if algorithm invoked with
    ///       an execution policy object of type \a parallel_policy or
    ///       \a parallel_task_policy are permitted to execute in an unordered
    ///       fashion in unspecified threads, and indeterminately sequenced
    ///       within each thread.
    ///
    /// \returns  The \a count_if algorithm returns
    ///           \a hpx::future<difference_type> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a difference_type otherwise (where \a difference_type
    ///           is defined by \a std::iterator_traits<FwdIter>::difference_type.
    ///           The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    /// \note Policy overloads require random access iterators and sized
    ///       sentinels, or random access ranges that are also sized ranges.
    ///
    template <typename ExPolicy, typename Rng, typename F,
        typename Proj = hpx::identity>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        typename std::iterator_traits<typename hpx::traits::range_traits<
            Rng>::iterator_type>::difference_type>
    count_if(ExPolicy&& policy, Rng&& rng, F f, Proj proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts elements for which predicate
    /// \a f returns true.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first applications of
    ///         the predicate.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the comparisons.
    /// \tparam Iter        The type of the source iterators used for the
    ///                     range (deduced).
    /// \tparam Sent        The type of the source sentinel (deduced). This
    ///                     sentinel type must be a sized sentinel for InIter.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a count_if requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    //
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last).This is an
    ///                     unary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \note The assignments in the parallel \a count_if algorithm invoked with
    ///       an execution policy object of type \a sequenced_policy
    ///       execute in sequential order in the calling thread.
    /// \note The assignments in the parallel \a count_if algorithm invoked with
    ///       an execution policy object of type \a parallel_policy or
    ///       \a parallel_task_policy are permitted to execute in an unordered
    ///       fashion in unspecified threads, and indeterminately sequenced
    ///       within each thread.
    ///
    /// \returns  The \a count_if algorithm returns
    ///           \a hpx::future<difference_type> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a difference_type otherwise (where \a difference_type
    ///           is defined by \a std::iterator_traits<FwdIter>::difference_type.
    ///           The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    /// \note Policy overloads require random access iterators and sized
    ///       sentinels, or random access ranges that are also sized ranges.
    ///
    template <typename ExPolicy, typename Iter, typename Sent, typename F,
        typename Proj = hpx::identity>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        typename std::iterator_traits<Iter>::difference_type>
    count_if(
        ExPolicy&& policy, Iter first, Sent last, F f, Proj proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts elements for which predicate
    /// \a f returns true.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first applications of
    ///         the predicate.
    ///
    /// \tparam Rng         The type of the source range used (deduced).
    ///                     The iterators extracted from this range type must
    ///                     meet the requirements of an input iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a count_if requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    //
    /// \param rng          Refers to the sequence of elements the algorithm
    ///                     will be applied to.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last).This is an
    ///                     unary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \returns  The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    template <typename Rng, typename F,
        typename Proj = hpx::identity>
    typename std::iterator_traits<typename hpx::traits::range_traits<
        Rng>::iterator_type>::difference_type
    count_if(Rng&& rng, F&& f, Proj&& proj = Proj());

    /// Returns the number of elements in the range [first, last) satisfying
    /// a specific criteria. This version counts elements for which predicate
    /// \a f returns true.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first applications of
    ///         the predicate.
    ///
    /// \tparam Iter        The type of the source iterators used for the
    ///                     range (deduced).
    /// \tparam Sent        The type of the source sentinel (deduced). This
    ///                     sentinel type must be a sentinel for InIter.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a count_if requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    //
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last).This is an
    ///                     unary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// \returns  The \a count algorithm returns the number of elements
    ///           satisfying the given criteria.
    ///
    template <typename Iter, typename Sent, typename F,
        typename Proj = hpx::identity>
    typename std::iterator_traits<Iter>::difference_type
    count_if(Iter first, Sent last, F&& f, Proj&& proj = Proj());

    // clang-format on
}}    // namespace hpx::ranges

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected_range.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/count.hpp>
#include <hpx/parallel/algorithms/detail/algorithm_value.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <ranges>
#include <type_traits>
#include <utility>
#endif

namespace hpx::ranges {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::ranges::count
    HPX_CXX_CORE_EXPORT inline constexpr struct count_t final
      : hpx::detail::tag_dispatch<count_t,
            hpx::detail::tag_parallel_algorithm<count_t>>
    {
        template <typename ExPolicy, typename Rng,
            typename Proj = hpx::identity,
            typename T = std::remove_cvref_t<std::invoke_result_t<Proj&,
                std::iter_value_t<std::ranges::iterator_t<Rng>>&>>>
        // clang-format off
            requires (
                parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::ranges::random_access_range<Rng> &&
                std::ranges::sized_range<Rng> &&
                std::indirect_binary_predicate<std::ranges::equal_to,
                    std::projected<std::ranges::iterator_t<Rng>, Proj>,
                    std::remove_reference_t<T> const*>
            )
        // clang-format on
        static hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
            typename std::iterator_traits<typename hpx::traits::range_traits<
                Rng>::iterator_type>::difference_type>
        invoke_default(
            ExPolicy&& policy, Rng&& rng, T&& value, Proj proj = Proj())
        {
            using iterator_type =
                typename hpx::traits::range_traits<Rng>::iterator_type;

            using difference_type =
                typename std::iterator_traits<iterator_type>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                HPX_FORWARD(ExPolicy, policy), std::ranges::begin(rng),
                (std::ranges::begin(rng) + std::ranges::distance(rng)),
                parallel::detail::equal_to_value<ExPolicy>(
                    HPX_FORWARD(T, value)),
                HPX_MOVE(proj));
        }

        template <typename ExPolicy, typename Iter, typename Sent,
            typename Proj = hpx::identity,
            typename T = std::remove_cvref_t<
                std::invoke_result_t<Proj&, std::iter_value_t<Iter>&>>>
        // clang-format off
            requires (
                parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                std::indirect_binary_predicate<std::ranges::equal_to,
                    std::projected<Iter, Proj>, std::remove_reference_t<T> const*>
            )
        // clang-format on
        static hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
            typename std::iterator_traits<Iter>::difference_type>
        invoke_default(ExPolicy&& policy, Iter first, Sent last, T&& value,
            Proj proj = Proj())
        {
            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                HPX_FORWARD(ExPolicy, policy), first, last,
                parallel::detail::equal_to_value<ExPolicy>(
                    HPX_FORWARD(T, value)),
                HPX_MOVE(proj));
        }

        template <typename Rng, typename Proj = hpx::identity,
            typename T = typename hpx::parallel::traits::projected<
                std::ranges::iterator_t<Rng>, Proj>::value_type>
        // clang-format off
            requires (
                hpx::parallel::traits::is_projected_range_v<Proj, Rng> &&
                std::ranges::range<Rng>
            )
        // clang-format on
        static typename std::iterator_traits<typename hpx::traits::range_traits<
            Rng>::iterator_type>::difference_type
        invoke_default(Rng&& rng, T const& value, Proj proj = Proj())
        {
            using iterator_type =
                typename hpx::traits::range_traits<Rng>::iterator_type;

            static_assert(std::input_iterator<iterator_type>,
                "Required at least input iterator.");

            using difference_type =
                typename std::iterator_traits<iterator_type>::difference_type;

            return hpx::parallel::detail::count<difference_type>().call(
                hpx::execution::seq, hpx::util::begin(rng), hpx::util::end(rng),
                value, HPX_MOVE(proj));
        }

        template <typename Iter, typename Sent, typename Proj = hpx::identity,
            typename T = typename hpx::parallel::traits::projected<Iter,
                Proj>::value_type>
        // clang-format off
            requires (
                std::sentinel_for<Sent, Iter>
            )
        // clang-format on
        static typename std::iterator_traits<Iter>::difference_type
        invoke_default(
            Iter first, Sent last, T const& value, Proj proj = Proj())
        {
            static_assert(
                std::input_iterator<Iter>, "Required at least input iterator.");

            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;

            return hpx::parallel::detail::count<difference_type>().call(
                hpx::execution::seq, first, last, value, HPX_MOVE(proj));
        }

        using base_type = hpx::detail::tag_dispatch<count_t,
            hpx::detail::tag_parallel_algorithm<count_t>>;
        using base_type::operator();

        // The overloads below take a list-initialized value. They pass on
        // exactly the arguments of the call (the projection with its value
        // category, and no projection when the call has none), so that a
        // customization written for the same call is still found.

        /// \brief Supports list-initialized values in policy iterator calls.
        template <typename ExPolicy, typename Iter, typename Sent,
            typename T = std::iter_value_t<Iter>>
            requires(parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                requires(ExPolicy&& policy, Iter first, Sent last, T&& value) {
                    invoke_default(HPX_FORWARD(ExPolicy, policy), first, last,
                        HPX_FORWARD(T, value));
                })
        decltype(auto) operator()(
            ExPolicy&& policy, Iter first, Sent last, T&& value) const
        {
            return base_type::operator()(HPX_FORWARD(ExPolicy, policy), first,
                last, HPX_FORWARD(T, value));
        }

        /// \brief Supports list-initialized values in policy iterator calls.
        template <typename ExPolicy, typename Iter, typename Sent,
            typename Proj = hpx::identity,
            typename T = std::remove_cvref_t<
                std::invoke_result_t<Proj&, std::iter_value_t<Iter>&>>>
            requires(parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                requires(ExPolicy&& policy, Iter first, Sent last, T&& value,
                    Proj&& proj) {
                    invoke_default(HPX_FORWARD(ExPolicy, policy), first, last,
                        HPX_FORWARD(T, value), HPX_FORWARD(Proj, proj));
                })
        decltype(auto) operator()(ExPolicy&& policy, Iter first, Sent last,
            T&& value, Proj&& proj) const
        {
            return base_type::operator()(HPX_FORWARD(ExPolicy, policy), first,
                last, HPX_FORWARD(T, value), HPX_FORWARD(Proj, proj));
        }

        /// \brief Supports list-initialized values in policy range calls.
        template <typename ExPolicy, typename Rng,
            typename T = std::ranges::range_value_t<Rng>>
            requires(parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::ranges::random_access_range<Rng> &&
                std::ranges::sized_range<Rng> &&
                requires(ExPolicy&& policy, Rng&& rng, T&& value) {
                    invoke_default(HPX_FORWARD(ExPolicy, policy),
                        HPX_FORWARD(Rng, rng), HPX_FORWARD(T, value));
                })
        decltype(auto) operator()(ExPolicy&& policy, Rng&& rng, T&& value) const
        {
            return base_type::operator()(HPX_FORWARD(ExPolicy, policy),
                HPX_FORWARD(Rng, rng), HPX_FORWARD(T, value));
        }

        /// \brief Supports list-initialized values in policy range calls.
        template <typename ExPolicy, typename Rng,
            typename Proj = hpx::identity,
            typename T = std::remove_cvref_t<
                std::invoke_result_t<Proj&, std::ranges::range_value_t<Rng>&>>>
            requires(parallel::detail::algorithm_value_argument<ExPolicy, T> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                std::ranges::random_access_range<Rng> &&
                std::ranges::sized_range<Rng> &&
                requires(ExPolicy&& policy, Rng&& rng, T&& value, Proj&& proj) {
                    invoke_default(HPX_FORWARD(ExPolicy, policy),
                        HPX_FORWARD(Rng, rng), HPX_FORWARD(T, value),
                        HPX_FORWARD(Proj, proj));
                })
        decltype(auto) operator()(
            ExPolicy&& policy, Rng&& rng, T&& value, Proj&& proj) const
        {
            return base_type::operator()(HPX_FORWARD(ExPolicy, policy),
                HPX_FORWARD(Rng, rng), HPX_FORWARD(T, value),
                HPX_FORWARD(Proj, proj));
        }
    } count{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::ranges::count_if
    HPX_CXX_CORE_EXPORT inline constexpr struct count_if_t final
      : hpx::detail::tag_dispatch<count_if_t,
            hpx::detail::tag_parallel_algorithm<count_if_t>>
    {
        template <typename ExPolicy, typename Rng, typename F,
            typename Proj = hpx::identity>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                std::ranges::random_access_range<Rng> &&
                std::ranges::sized_range<Rng> &&
                std::indirect_unary_predicate<F,
                    std::projected<std::ranges::iterator_t<Rng>, Proj>>
            )
        // clang-format on
        static hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
            typename std::iterator_traits<typename hpx::traits::range_traits<
                Rng>::iterator_type>::difference_type>
        invoke_default(ExPolicy&& policy, Rng&& rng, F f, Proj proj = Proj())
        {
            using iterator_type =
                typename hpx::traits::range_traits<Rng>::iterator_type;

            using difference_type =
                typename std::iterator_traits<iterator_type>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                HPX_FORWARD(ExPolicy, policy), std::ranges::begin(rng),
                (std::ranges::begin(rng) + std::ranges::distance(rng)),
                HPX_MOVE(f), HPX_MOVE(proj));
        }

        template <typename ExPolicy, typename Iter, typename Sent, typename F,
            typename Proj = hpx::identity>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                std::indirect_unary_predicate<F,
                    std::projected<Iter, Proj>>
            )
        // clang-format on
        static hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
            typename std::iterator_traits<Iter>::difference_type>
        invoke_default(
            ExPolicy&& policy, Iter first, Sent last, F f, Proj proj = Proj())
        {
            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(f),
                HPX_MOVE(proj));
        }

        template <typename Rng, typename F, typename Proj = hpx::identity>
        // clang-format off
            requires (
                std::ranges::range<Rng> &&
                hpx::parallel::traits::is_projected_range_v<Proj, Rng> &&
                hpx::parallel::traits::is_indirect_callable_v<
                    hpx::execution::sequenced_policy, F,
                    hpx::parallel::traits::projected_range<Proj, Rng>
                >
            )
        // clang-format on
        static typename std::iterator_traits<typename hpx::traits::range_traits<
            Rng>::iterator_type>::difference_type
        invoke_default(Rng&& rng, F f, Proj proj = Proj())
        {
            using iterator_type =
                typename hpx::traits::range_traits<Rng>::iterator_type;

            static_assert(std::forward_iterator<iterator_type>,
                "Required at least forward iterator.");

            using difference_type =
                typename std::iterator_traits<iterator_type>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                hpx::execution::seq, hpx::util::begin(rng), hpx::util::end(rng),
                HPX_MOVE(f), HPX_MOVE(proj));
        }

        template <typename Iter, typename Sent, typename F,
            typename Proj = hpx::identity>
        // clang-format off
            requires (
                std::sentinel_for<Sent, Iter> &&
                hpx::parallel::traits::is_projected_v<Proj, Iter> &&
                hpx::parallel::traits::is_indirect_callable_v<
                    hpx::execution::sequenced_policy, F,
                    hpx::parallel::traits::projected<Proj, Iter>
                >
            )
        // clang-format on
        static typename std::iterator_traits<Iter>::difference_type
        invoke_default(Iter first, Sent last, F f, Proj proj = Proj())
        {
            static_assert(std::forward_iterator<Iter>,
                "Required at least forward iterator.");

            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;

            return hpx::parallel::detail::count_if<difference_type>().call(
                hpx::execution::seq, first, last, HPX_MOVE(f), HPX_MOVE(proj));
        }
    } count_if{};
}    // namespace hpx::ranges

#endif    // DOXYGEN
