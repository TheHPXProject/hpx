//  Copyright (c) 2014-2025 Hartmut Kaiser
//  Copyright (c)      2017 Taeguk Kwon
//  Copyright (c)      2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::partition, hpx::stable_partition, hpx::partition_copy
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Reorders the elements in the range [first, last) in such a way that
    /// all elements for which the predicate \a pred returns true precede
    /// the elements for which the predicate \a pred returns false.
    /// Relative order of the elements is not preserved.
    ///
    /// \note   Complexity: At most 2 * (last - first) swaps.
    ///         Exactly \a last - \a first applications of the predicate and
    ///         projection.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a partition requires \a Pred to meet
    ///                     the requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     unary predicate for partitioning the source
    ///                     iterators. The signature of
    ///                     this predicate should be equivalent to:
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
    /// The assignments in the parallel \a partition algorithm invoked without
    /// an execution policy object execute in sequential order in the calling
    /// thread.
    ///
    /// \returns  The \a partition algorithm returns returns \a FwdIter.
    ///           The \a partition algorithm returns the iterator to
    ///           the first element of the second group.
    ///
    template <typename FwdIter, typename Pred,
        typename Proj = hpx::identity>
    FwdIter partition(FwdIter first, FwdIter last,
        Pred&& pred, Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Reorders the elements in the range [first, last) in such a way that
    /// all elements for which the predicate \a pred returns true precede
    /// the elements for which the predicate \a pred returns false.
    /// Relative order of the elements is not preserved.
    ///
    /// \note   Complexity: At most 2 * (last - first) swaps.
    ///         Exactly \a last - \a first applications of the predicate and
    ///         projection.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a partition requires \a Pred to meet
    ///                     the requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     unary predicate for partitioning the source
    ///                     iterators. The signature of
    ///                     this predicate should be equivalent to:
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
    /// The assignments in the parallel \a partition algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a partition algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a partition algorithm returns a \a hpx::future<FwdIter>
    ///           if the execution policy is of type \a parallel_task_policy
    ///           and returns \a FwdIter otherwise.
    ///           The \a partition algorithm returns the iterator to
    ///           the first element of the second group.
    ///
    template <typename ExPolicy, typename FwdIter, typename Pred,
        typename Proj = hpx::identity>
    parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter>
    partition(ExPolicy&& policy, FwdIter first, FwdIter last, Pred&& pred,
        Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Permutes the elements in the range [first, last) such that there exists
    /// an iterator i such that for every iterator j in the range [first, i)
    /// INVOKE(f, INVOKE (proj, *j)) != false, and for every iterator k in the
    /// range [i, last), INVOKE(f, INVOKE (proj, *k)) == false
    ///
    /// \note   Complexity: At most (last - first) * log(last - first) swaps,
    ///         but only linear number of swaps if there is enough extra memory.
    ///         Exactly \a last - \a first applications of the predicate and
    ///         projection.
    ///
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a transform requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param f            Unary predicate which returns true if the element
    ///                     should be ordered before other elements.
    ///                     Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). The signature
    ///                     of this predicate should be equivalent to:
    ///                     \code
    ///                     bool fun(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&.
    ///                     The type \a Type must be such that an object of
    ///                     type \a BidirIter can be dereferenced and then
    ///                     implicitly converted to \a Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a f is invoked.
    ///
    /// The invocations of \a f in the parallel \a stable_partition algorithm
    /// invoked without an execution policy object executes in sequential order
    /// in the calling thread.
    ///
    /// \returns  The \a stable_partition algorithm returns an iterator i such
    ///           that for every iterator j in the range [first, i), f(*j) !=
    ///           false INVOKE(f, INVOKE(proj, *j)) != false, and for every
    ///           iterator k in the range [i, last), f(*k) == false
    ///           INVOKE(f, INVOKE (proj, *k)) == false. The relative order of
    ///           the elements in both groups is preserved.
    ///
    template <typename BidirIter, typename F,
        typename Proj = hpx::identity>
    BidirIter stable_partition(BidirIter first, BidirIter last, F&& f,
        Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Permutes the elements in the range [first, last) such that there exists
    /// an iterator i such that for every iterator j in the range [first, i)
    /// INVOKE(f, INVOKE (proj, *j)) != false, and for every iterator k in the
    /// range [i, last), INVOKE(f, INVOKE (proj, *k)) == false
    ///
    /// \note   Complexity: At most (last - first) * log(last - first) swaps,
    ///         but only linear number of swaps if there is enough extra memory.
    ///         Exactly \a last - \a first applications of the predicate and
    ///         projection.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the invocations of \a f.
    /// \tparam BidirIter   The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     bidirectional iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a transform requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param f            Unary predicate which returns true if the element
    ///                     should be ordered before other elements.
    ///                     Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). The signature
    ///                     of this predicate should be equivalent to:
    ///                     \code
    ///                     bool fun(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&.
    ///                     The type \a Type must be such that an object of
    ///                     type \a BidirIter can be dereferenced and then
    ///                     implicitly converted to \a Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a f is invoked.
    ///
    /// The invocations of \a f in the parallel \a stable_partition algorithm
    /// invoked with an execution policy object of type
    /// \a sequenced_policy executes in sequential order in the
    /// calling thread.
    ///
    /// The invocations of \a f in the parallel \a stable_partition algorithm
    /// invoked with an execution policy object of type \a parallel_policy
    /// or \a parallel_task_policy are permitted to execute in an
    /// unordered fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a stable_partition algorithm returns an iterator i such
    ///           that for every iterator j in the range [first, i), f(*j) !=
    ///           false INVOKE(f, INVOKE(proj, *j)) != false, and for every
    ///           iterator k in the range [i, last), f(*k) == false
    ///           INVOKE(f, INVOKE (proj, *k)) == false. The relative order of
    ///           the elements in both groups is preserved.
    ///           If the execution policy is of type \a parallel_task_policy
    ///           the algorithm returns a \a future<> referring to this iterator.
    ///
    template <typename ExPolicy, typename BidirIter, typename F,
        typename Proj = hpx::identity>
    parallel::util::detail::algorithm_result_t<ExPolicy, BidirIter>
    stable_partition(ExPolicy&& policy, BidirIter first, BidirIter last,
        F&& f, Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Copies the elements in the range, defined by [first, last),
    /// to two different ranges depending on the value returned by
    /// the predicate \a pred. The elements, that satisfy the predicate \a pred
    /// are copied to the range beginning at \a dest_true. The rest of
    /// the elements are copied to the range beginning at \a dest_false.
    /// The order of the elements is preserved.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first applications of the
    ///         predicate \a pred.
    ///
    /// \tparam FwdIter1    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the iterator representing the
    ///                     destination range for the elements that satisfy
    ///                     the predicate \a pred (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter3    The type of the iterator representing the
    ///                     destination range for the elements that don't
    ///                     satisfy the predicate \a pred (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a partition_copy requires \a Pred to
    ///                     meet the requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest_true    Refers to the beginning of the destination range
    ///                     for the elements that satisfy the predicate \a pred
    /// \param dest_false   Refers to the beginning of the destination range
    ///                     for the elements that don't satisfy the predicate
    ///                     \a pred.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     unary predicate for partitioning the source
    ///                     iterators. The signature of
    ///                     this predicate should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter1 can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// The assignments in the parallel \a partition_copy algorithm invoked
    /// without an execution policy object execute in sequential order in the
    /// calling thread.
    ///
    /// \returns  The \a partition_copy algorithm returns
    ///           \a std::pair<OutIter1, OutIter2>.
    ///           The \a partition_copy algorithm returns the pair of
    ///           the destination iterator to the end of the \a dest_true
    ///           range, and the destination iterator to the end of the \a
    ///           dest_false range.
    ///
    template <typename FwdIter1, typename FwdIter2, typename FwdIter3,
        typename Pred, typename Proj = hpx::identity>
    std::pair<FwdIter2 ,FwdIter3>
    partition_copy(FwdIter1 first, FwdIter1 last,
        FwdIter2 dest_true, FwdIter3 dest_false, Pred&& pred,
        Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Copies the elements in the range, defined by [first, last),
    /// to two different ranges depending on the value returned by
    /// the predicate \a pred. The elements, that satisfy the predicate \a pred,
    /// are copied to the range beginning at \a dest_true. The rest of
    /// the elements are copied to the range beginning at \a dest_false.
    /// The order of the elements is preserved.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first applications of the
    ///         predicate \a pred.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter1    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the iterator representing the
    ///                     destination range for the elements that satisfy
    ///                     the predicate \a pred (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter3    The type of the iterator representing the
    ///                     destination range for the elements that don't
    ///                     satisfy the predicate \a pred (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a partition_copy requires \a Pred to
    ///                     meet the requirements of \a CopyConstructible.
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest_true    Refers to the beginning of the destination range
    ///                     for the elements that satisfy the predicate \a pred
    /// \param dest_false   Refers to the beginning of the destination range
    ///                     for the elements that don't satisfy the predicate
    ///                     \a pred.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     unary predicate for partitioning the source
    ///                     iterators. The signature of
    ///                     this predicate should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter1 can be dereferenced and then
    ///                     implicitly converted to Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a is invoked.
    ///
    /// The assignments in the parallel \a partition_copy algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a partition_copy algorithm invoked
    /// with an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a partition_copy algorithm returns a
    ///           \a hpx::future<std::pair<OutIter1, OutIter2>>
    ///           if the execution policy is of type \a parallel_task_policy
    ///           and returns
    ///           \a std::pair<OutIter1, OutIter2> otherwise.
    ///           The \a partition_copy algorithm returns the pair of
    ///           the destination iterator to the end of the \a dest_true
    ///           range, and the destination iterator to the end of the \a
    ///           dest_false range.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
        typename FwdIter3, typename Pred,
        typename Proj = hpx::identity>
    parallel::util::detail::algorithm_result_t
        <ExPolicy, std::pair<FwdIter2, FwdIter3>>
    partition_copy(ExPolicy&& policy, FwdIter1 first, FwdIter1 last,
        FwdIter2 dest_true, FwdIter3 dest_false, Pred&& pred, Proj&& proj = Proj());

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/output_position.hpp>
#include <hpx/parallel/algorithms/detail/partition_copy.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/rotate.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>
#include <hpx/parallel/util/detail/handle_local_exceptions.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/invoke_projected.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/scan_partitioner.hpp>
#include <hpx/parallel/util/transfer.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <list>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    HPX_CXX_CORE_EXPORT template <typename Sender>
        requires(hpx::execution::experimental::is_sender_v<Sender> &&
            !hpx::traits::is_future_v<std::decay_t<Sender>>)
    auto tuple_to_pair(Sender&& sender)
    {
        return hpx::execution::experimental::then(
            HPX_FORWARD(Sender, sender), [](auto&& t) {
                return std::make_pair(hpx::get<1>(t), hpx::get<2>(t));
            });
    }

    HPX_CXX_CORE_EXPORT template <typename Tuple>
    constexpr HPX_FORCEINLINE
        std::pair<typename hpx::tuple_element<1, Tuple>::type,
            typename hpx::tuple_element<2, Tuple>::type>
        tuple_to_pair(Tuple&& t)
    {
        // NOLINTBEGIN(bugprone-use-after-move)
        return std::make_pair(hpx::get<1>(HPX_FORWARD(Tuple, t)),
            hpx::get<2>(HPX_FORWARD(Tuple, t)));
        // NOLINTEND(bugprone-use-after-move)
    }

    HPX_CXX_CORE_EXPORT template <typename Tuple>
    hpx::future<std::pair<typename hpx::tuple_element<1, Tuple>::type,
        typename hpx::tuple_element<2, Tuple>::type>>
    tuple_to_pair(hpx::future<Tuple>&& f)
    {
        using result_type =
            std::pair<typename hpx::tuple_element<1, Tuple>::type,
                typename hpx::tuple_element<2, Tuple>::type>;

        return hpx::make_future<result_type>(
            HPX_MOVE(f), [](Tuple&& t) -> result_type {
                return tuple_to_pair(HPX_MOVE(t));
            });
    }

    ///////////////////////////////////////////////////////////////////////////
    // stable_partition
    namespace detail {

        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT template <typename BidirIter, typename Sent,
            typename F, typename Proj>
        constexpr BidirIter stable_partition_seq(
            BidirIter first, Sent last, F&& f, Proj&& proj)
        {
            using value_type =
                typename std::iterator_traits<BidirIter>::value_type;
            std::vector<value_type> false_values;

            // reserve the worst case, so that the vector never grows (and
            // moves its elements) while the elements are partitioned
            if constexpr (std::sized_sentinel_for<Sent, BidirIter>)
            {
                false_values.reserve(static_cast<std::size_t>(last - first));
            }

            BidirIter next = first;
            while (first != last)
            {
                if (HPX_INVOKE(f, HPX_INVOKE(proj, *first)))
                {
                    // the leading elements are already in place, moving them
                    // onto themselves could destroy their values
                    if (next != first)
                    {
                        *next = std::ranges::iter_move(first);
                    }
                    ++next;
                }
                else
                {
                    false_values.emplace_back(std::ranges::iter_move(first));
                }

                ++first;
            }

            util::move(std::begin(false_values), std::end(false_values), next);
            return next;
        }

        // The number of cores (cores) and of chunks (returned) for partitioning
        // count > 0 elements in place, where the time of an iteration follows
        // from the call of the predicate and an element read and written.
        // Tells the executor of the policy the number of cores.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
            typename Pred, typename Proj>
        std::size_t partition_chunks(ExPolicy& policy,
            iteration_factors::iteration_cost const& cost, FwdIter first,
            std::size_t count, Pred const& pred, Proj const&,
            std::size_t& cores)
        {
            // (only the size of the function is used)
            auto const iteration =
                hpx::threads::detail::with_task_size([](auto, std::size_t) {},
                    task_size_of_iteration<ExPolicy,
                        task_size_argument_t<FwdIter, Proj>>(
                        cost, pred, updates(first)));

            auto const chunks = [&](auto it) {
                auto const shape = util::detail::get_bulk_iteration_shape(
                    policy, iteration, it, count, cores);
                return static_cast<std::size_t>(
                    std::distance(shape.begin(), shape.end()));
            };
            if constexpr (hpx::traits::is_random_access_iterator_v<FwdIter>)
            {
                return chunks(first);
            }
            else
            {
                // the chunks of other iterators can't be counted without
                // going through the elements (the counter is a forward
                // iterator as well, as the sizes depend on that)
                return chunks(hpx::util::counting_iterator<std::size_t,
                    std::forward_iterator_tag>(0));
            }
        }

        // Runs f, the work of an algorithm that gets one core, through the
        // policy's executor, as the partitioners do. The asynchronous policies
        // run the whole algorithm as a task of the executor already.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F>
        auto partition_on_one_core([[maybe_unused]] ExPolicy const& policy,
            F&& f) -> std::invoke_result_t<F&>
        {
            if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
            {
                return f();
            }
            else
            {
                // (the fork_join_executor runs only functions that return
                // nothing as single tasks)
                std::invoke_result_t<F&> result{};
                execution::sync_execute(
                    policy.executor(), [&]() { result = f(); });
                return result;
            }
        }

        // Runs the function run, which returns an Iter, on the calling thread,
        // or as a task for the asynchronous policies; returns the result of an
        // algorithm run with the policy. The exceptions of run arrive as an
        // exception_list.
        HPX_CXX_CORE_EXPORT template <typename Iter, typename ExPolicy,
            typename Run>
        decltype(auto) run_partition(ExPolicy&& policy, Run&& run)
        {
            using policy_type = std::decay_t<ExPolicy>;
            using algorithm_result =
                util::detail::algorithm_result<ExPolicy, Iter>;

            auto task = [run = HPX_FORWARD(Run, run)]() mutable -> Iter {
                return hpx::detail::try_catch_exception_ptr(
                    run, [](std::exception_ptr error) -> Iter {
                        util::detail::handle_local_exceptions<
                            policy_type>::call(HPX_MOVE(error));
                        HPX_UNREACHABLE;
                    });
            };
            try
            {
                if constexpr (hpx::is_async_execution_policy_v<policy_type>)
                {
                    return algorithm_result::get(execution::async_execute(
                        policy.executor(), HPX_MOVE(task)));
                }
                else
                {
                    return algorithm_result::get(task());
                }
            }
            catch (...)
            {
                return algorithm_result::get(
                    detail::handle_exception<ExPolicy, Iter>::call(
                        std::current_exception()));
            }
        }

        HPX_CXX_CORE_EXPORT struct stable_partition_helper
        {
            // partitions a range on the calling thread
            template <typename RandIter, typename F, typename Proj>
            static RandIter partition_chunk(
                RandIter first, RandIter last, F& f, Proj& proj)
            {
                // (std::stable_partition doesn't have to use an iter_move of
                // the iterators)
                if constexpr (hpx::traits::has_custom_iter_move_v<RandIter>)
                {
                    return stable_partition_seq(first, last, f, proj);
                }
                else
                {
                    return std::stable_partition(
                        first, last, util::invoke_projected<F, Proj>(f, proj));
                }
            }

            // partitions a range as chunks chunks: the left part on the calling
            // thread, the right one as a new task
            template <typename ExPolicy, typename RandIter, typename F,
                typename Proj>
            static RandIter call(ExPolicy const& policy, RandIter first,
                RandIter last, std::size_t size, F& f, Proj& proj,
                std::size_t chunks)
            {
                if (chunks < 2)
                {
                    return partition_chunk(first, last, f, proj);
                }

                // (an odd number of chunks gives the right part one more)
                std::size_t const left_chunks = chunks / 2;
                std::size_t const right_chunks = chunks - left_chunks;
                std::size_t const mid_point = size / chunks * left_chunks +
                    size % chunks * left_chunks / chunks;

                RandIter const mid = std::next(first, mid_point);
                RandIter left_end = first;
                std::list<std::exception_ptr> errors;

                hpx::future<RandIter> right =
                    execution::async_execute(policy.executor(),
                        [policy, mid, last, size = size - mid_point, f, proj,
                            right_chunks]() mutable -> RandIter {
                            return call(
                                policy, mid, last, size, f, proj, right_chunks);
                        });

                // the task has to finish before an exception leaves this
                // function, it refers to the elements (nothing may throw
                // between its start and the call below)
                hpx::detail::try_catch_exception_ptr(
                    [&]() {
                        left_end = call(policy, first, mid, mid_point, f, proj,
                            left_chunks);
                    },
                    [&](std::exception_ptr error) {
                        right.wait();
                        util::detail::handle_local_exceptions<ExPolicy>::call(
                            error, errors);
                    });

                right.wait();
                if (right.has_exception())
                {
                    util::detail::handle_local_exceptions<ExPolicy>::call(
                        right.get_exception_ptr(), errors);
                }
                if (!errors.empty())
                {
                    throw exception_list(HPX_MOVE(errors));
                }

                return sequential_rotate(left_end, mid, right.get()).in;
            }
        };

        HPX_CXX_CORE_EXPORT template <typename Iter>
        struct stable_partition : public algorithm<stable_partition<Iter>, Iter>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            static constexpr bool uses_legacy_futures = true;

            constexpr stable_partition() noexcept
              : algorithm<stable_partition, Iter>("stable_partition")
            {
            }

            template <typename ExPolicy, typename BidirIter, typename Sent,
                typename F, typename Proj>
            static constexpr BidirIter sequential(
                ExPolicy&&, BidirIter first, Sent last, F&& f, Proj&& proj)
            {
                return stable_partition_seq(
                    first, last, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
            }

            template <typename ExPolicy, typename RandIter, typename Sent,
                typename F, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, RandIter first,
                Sent last, F&& f, Proj&& proj)
            {
                using policy_type = std::decay_t<ExPolicy>;

                auto run =
                    [policy = policy_type(policy), first, last,
                        f = HPX_FORWARD(F, f),
                        proj = HPX_FORWARD(Proj, proj)]() mutable -> RandIter {
                    // (an iterator may throw here, too)
                    RandIter last_iter = first;
                    std::size_t const size =
                        detail::advance_and_get_distance(last_iter, last);
                    if (size == 0)
                    {
                        return last_iter;
                    }

                    std::size_t cores = 1;
                    std::size_t chunks = partition_chunks(policy,
                        iteration_factors::stable_partition, first, size, f,
                        proj, cores);
                    chunks = (std::min) (chunks, cores);

                    auto const partition = [&]() -> RandIter {
                        return stable_partition_helper::call(
                            policy, first, last_iter, size, f, proj, chunks);
                    };
                    if constexpr (!hpx::is_async_execution_policy_v<
                                      policy_type>)
                    {
                        if (chunks > 1)
                        {
                            // the calling thread may not be one of the
                            // executor's
                            return execution::async_execute(
                                policy.executor(), partition)
                                .get();
                        }
                    }
                    return partition_on_one_core(policy, partition);
                };
                return run_partition<RandIter>(
                    HPX_FORWARD(ExPolicy, policy), HPX_MOVE(run));
            }
        };
        /// \endcond
    }    // namespace detail

    /////////////////////////////////////////////////////////////////////////////
    // partition
    namespace detail {
        /// \cond NOINTERNAL

        // sequential partition with projection function for bidirectional iterator.
        HPX_CXX_CORE_EXPORT template <typename BidirIter, typename Pred,
            typename Proj>
            requires(std::bidirectional_iterator<BidirIter>)
        constexpr BidirIter sequential_partition(
            BidirIter first, BidirIter last, Pred&& pred, Proj&& proj)
        {
            while (true)
            {
                while (
                    first != last && HPX_INVOKE(pred, HPX_INVOKE(proj, *first)))
                {
                    ++first;
                }
                if (first == last)
                    break;

                // NOLINTNEXTLINE(bugprone-inc-dec-in-conditions)
                while (first != --last &&
                    !HPX_INVOKE(pred, HPX_INVOKE(proj, *last)))
                    ;
                if (first == last)
                    break;

                std::ranges::iter_swap(first, last);
                ++first;
            }

            return first;
        }

        // sequential partition with projection function for forward iterator.
        HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Pred,
            typename Proj>
            requires(std::forward_iterator<FwdIter> &&
                !std::bidirectional_iterator<FwdIter>)
        constexpr FwdIter sequential_partition(
            FwdIter first, FwdIter last, Pred&& pred, Proj&& proj)
        {
            while (first != last && HPX_INVOKE(pred, HPX_INVOKE(proj, *first)))
                ++first;

            if (first == last)
                return first;

            for (FwdIter it = std::next(first); it != last; ++it)
            {
                if (HPX_INVOKE(pred, HPX_INVOKE(proj, *it)))
                {
                    std::ranges::iter_swap(first, it);
                    ++first;
                }
            }

            return first;
        }

        HPX_CXX_CORE_EXPORT struct partition_helper
        {
            template <typename FwdIter>
            struct block
            {
                FwdIter first;
                FwdIter last;

                // Maybe 'std::int64_t' is enough to avoid overflow.
                std::int64_t block_no = -1;

                block()
                  : first()
                  , last()
                {
                }

                block(FwdIter first, FwdIter last, std::int64_t block_no = -1)
                  : first(first)
                  , last(last)
                  , block_no(block_no)
                {
                }

                bool empty() const
                {
                    return first == last;
                }

                // The blocks are sorted by their positions. The block_no
                // implies block's position. If the block is on left side of
                // boundary, block_no is negative number. Otherwise, block_no is
                // positive number. The farther from the boundary, the larger
                // its absolute value. The example of sorted blocks below (the
                // number means block_no):
                //     -3  -2  -1  1  2  3  4
                bool operator<(block<FwdIter> const& other) const
                {
                    if ((this->block_no < 0 && other.block_no < 0) ||
                        (this->block_no > 0 && other.block_no > 0))
                    {
                        return this->block_no > other.block_no;
                    }
                    return this->block_no < other.block_no;
                }
            };

            // Hands out the blocks of the range, from its left end and from its
            // right end, until these meet at the boundary.
            template <typename FwdIter>
            class block_manager
            {
            public:
                block_manager(FwdIter first, std::size_t const count,
                    std::size_t const block_size)
                  : first_(first)
                  , count_(count)
                  , block_size_(block_size)
                  , blocks_((count + block_size - 1) / block_size)
                {
                    if constexpr (!std::random_access_iterator<FwdIter>)
                    {
                        // find the blocks once, by walking over the range
                        positions_.reserve(blocks_ + 1);
                        positions_.push_back(first);
                        std::generate_n(std::back_inserter(positions_), blocks_,
                            [&, i = std::size_t(0)]() mutable {
                                std::size_t const begin = i++ * block_size_;
                                std::advance(first,
                                    (std::min) (block_size_, count_ - begin));
                                return first;
                            });
                    }
                }

                block_manager(block_manager const&) = delete;
                block_manager(block_manager&&) = delete;
                block_manager& operator=(block_manager const&) = delete;
                block_manager& operator=(block_manager&&) = delete;

                ~block_manager() = default;

                // Get the next block at the left side of the boundary.
                block<FwdIter> get_left_block()
                {
                    auto const [left, right] = take(one_left);
                    if (left + right >= blocks_)
                        return {first_, first_};

                    if (left + right + 1 == blocks_)
                        boundary_ = left + 1;

                    return {position(left), position(left + 1),
                        -static_cast<std::int64_t>(left) - 1};
                }

                // Get the next block at the right side of the boundary.
                block<FwdIter> get_right_block()
                {
                    auto const [left, right] = take(one_right);
                    if (left + right >= blocks_)
                        return {first_, first_};

                    std::size_t const index = blocks_ - right - 1;
                    if (left + right + 1 == blocks_)
                        boundary_ = index;

                    return {position(index), position(index + 1),
                        static_cast<std::int64_t>(right) + 1};
                }

                // The end of the left blocks, once all blocks were taken and
                // the threads that took them have finished.
                FwdIter boundary() const
                {
                    return position(boundary_);
                }

            private:
                // The blocks taken from each end are counted in 32 bits: there
                // are only a few blocks per core (see block_size).
                static constexpr std::uint64_t one_left = 1;
                static constexpr std::uint64_t one_right = std::uint64_t(1)
                    << 32;

                // Takes a block, returns the blocks taken before from the left
                // and from the right end. The calls get their numbers in one
                // order, so exactly one takes the last block, and those after
                // it find none. (Each block has one owner, and the elements
                // are seen by others only after the threads were joined.)
                std::pair<std::size_t, std::size_t> take(
                    std::uint64_t const one) noexcept
                {
                    std::uint64_t const taken =
                        taken_.fetch_add(one, std::memory_order_relaxed);
                    return {static_cast<std::size_t>(taken & 0xffffffff),
                        static_cast<std::size_t>(taken >> 32)};
                }

                // The first element of a block, or the end of the range.
                FwdIter position(std::size_t const index) const
                {
                    if constexpr (std::random_access_iterator<FwdIter>)
                    {
                        return std::next(first_,
                            static_cast<std::iter_difference_t<FwdIter>>(
                                (std::min) (index * block_size_, count_)));
                    }
                    else
                    {
                        return positions_[index];
                    }
                }

                FwdIter first_;
                std::size_t count_;
                std::size_t block_size_;
                std::size_t blocks_;
                std::size_t boundary_ = 0;
                std::vector<FwdIter> positions_;
                std::atomic<std::uint64_t> taken_{0};
            };

            // std::swap_ranges doesn't support overlapped ranges in standard.
            // But, actually general implementations of std::swap_ranges are
            // useful in specific cases. The problem is that standard doesn't
            // guarantee that implementation. The swap_ranges_forward is the
            // general implementation of std::swap_ranges for guaranteeing
            // utilization in specific cases. If dest is previous to first, the
            // range [first, last) can be successfully moved to the range [dest,
            // dest+distance(first, last)).
            template <class FwdIter1, class FwdIter2>
            static constexpr FwdIter2 swap_ranges_forward(
                FwdIter1 first, FwdIter1 last, FwdIter2 dest)
            {
                while (first != last)
                {
                    std::ranges::iter_swap(first, dest);
                    ++first;
                    ++dest;
                }
                return dest;
            }

            // The function which performs sub-partitioning.
            template <typename FwdIter, typename Pred, typename Proj>
            static block<FwdIter> partition_thread(
                block_manager<FwdIter>& block_manager, Pred pred, Proj proj)
            {
                block<FwdIter> left_block, right_block;

                left_block = block_manager.get_left_block();
                right_block = block_manager.get_right_block();

                while (true)
                {
                    while ((!left_block.empty() ||
                               !(left_block = block_manager.get_left_block())
                                   .empty()) &&
                        HPX_INVOKE(pred, HPX_INVOKE(proj, *left_block.first)))
                    {
                        ++left_block.first;
                    }

                    while ((!right_block.empty() ||
                               !(right_block = block_manager.get_right_block())
                                   .empty()) &&
                        !HPX_INVOKE(pred, HPX_INVOKE(proj, *right_block.first)))
                    {
                        ++right_block.first;
                    }

                    if (left_block.empty())
                        return right_block;
                    if (right_block.empty())
                        return left_block;

                    std::ranges::iter_swap(left_block.first, right_block.first);
                    ++left_block.first;
                    ++right_block.first;
                }
            }

            // The function which collapses remaining blocks. Performs
            // sequential sub-partitioning to remaining blocks for reducing the
            // number and size of remaining blocks.
            template <typename FwdIter, typename Pred, typename Proj>
            static void collapse_remaining_blocks(
                std::vector<block<FwdIter>>& remaining_blocks, Pred& pred,
                Proj& proj)
            {
                if (remaining_blocks.empty())
                    return;

                auto left_iter = std::begin(remaining_blocks);
                auto right_iter = std::end(remaining_blocks) - 1;

                if (left_iter->block_no > 0 || right_iter->block_no < 0)
                    return;

                while (true)
                {
                    while (true)
                    {
                        if (left_iter->empty())
                        {
                            ++left_iter;
                            if (left_iter == std::end(remaining_blocks) ||
                                left_iter->block_no > 0)
                                break;
                        }
                        if (!HPX_INVOKE(
                                pred, HPX_INVOKE(proj, *left_iter->first)))
                            break;
                        ++left_iter->first;
                    }

                    while (true)
                    {
                        if (right_iter->empty())
                        {
                            if (right_iter == std::begin(remaining_blocks) ||
                                // NOLINTNEXTLINE(bugprone-inc-dec-in-conditions)
                                (--right_iter)->block_no < 0)
                                break;
                        }
                        if (HPX_INVOKE(
                                pred, HPX_INVOKE(proj, *right_iter->first)))
                            break;
                        ++right_iter->first;
                    }

                    if (left_iter == std::end(remaining_blocks) ||
                        left_iter->block_no > 0)
                        break;
                    if (right_iter->empty() || right_iter->block_no < 0)
                        break;

                    std::ranges::iter_swap(left_iter->first, right_iter->first);
                    ++left_iter->first;
                    ++right_iter->first;
                }

                if (left_iter < right_iter ||
                    (!right_iter->empty() && left_iter == right_iter))
                {
                    remaining_blocks.erase(
                        right_iter->empty() ? right_iter : right_iter + 1,
                        std::end(remaining_blocks));

                    remaining_blocks.erase(
                        std::begin(remaining_blocks), left_iter);
                }
                else
                {
                    remaining_blocks.clear();
                }
            }

            // The function which merges remaining blocks that are placed left
            // side of boundary. Requires bidirectional iterator. Move remaining
            // blocks to the adjacent left of the boundary. In the end, all
            // remaining blocks are merged into one block which is adjacent to
            // the left of boundary.
            template <typename BidirIter>
                requires(std::bidirectional_iterator<BidirIter>)
            static block<BidirIter> merge_leftside_remaining_blocks(
                std::vector<block<BidirIter>>& remaining_blocks,
                BidirIter boundary, BidirIter first)
            {
                HPX_ASSERT(!remaining_blocks.empty());
                HPX_UNUSED(first);

                auto boundary_rbegin =
                    std::reverse_iterator<BidirIter>(boundary);
                for (auto it = remaining_blocks.rbegin();
                    it != remaining_blocks.rend(); ++it)
                {
                    auto rbegin = std::reverse_iterator<BidirIter>(it->last);
                    auto rend = std::reverse_iterator<BidirIter>(it->first);

                    if (boundary_rbegin == rbegin)
                    {
                        boundary_rbegin = rend;
                        continue;
                    }

                    boundary_rbegin =
                        swap_ranges_forward(rbegin, rend, boundary_rbegin);
                }

                return {boundary_rbegin.base(), boundary};
            }

            // The function which merges remaining blocks that are placed
            // leftside of boundary. Requires forward iterator. Move remaining
            // blocks to the adjacent left of the boundary. In the end, all
            // remaining blocks are merged into one block which is adjacent to
            // the left of boundary.

            template <typename FwdIter>
                requires(std::forward_iterator<FwdIter> &&
                    !std::bidirectional_iterator<FwdIter>)
            static block<FwdIter> merge_leftside_remaining_blocks(
                std::vector<block<FwdIter>>& remaining_blocks, FwdIter boundary,
                FwdIter first)
            {
                HPX_ASSERT(!remaining_blocks.empty());

                std::vector<FwdIter> dest_iters(remaining_blocks.size());
                std::vector<std::size_t> dest_iter_indexes(
                    remaining_blocks.size());
                std::vector<std::size_t> remaining_block_indexes(
                    remaining_blocks.size());
                std::vector<std::size_t> counts(remaining_blocks.size());
                std::size_t count_sum = 0u;

                for (std::size_t i = 0; i < counts.size(); ++i)
                {
                    counts[i] = hpx::parallel::detail::distance(
                        remaining_blocks[i].first, remaining_blocks[i].last);
                    count_sum += counts[i];
                }

                remaining_block_indexes[0] = hpx::parallel::detail::distance(
                    first, remaining_blocks[0].first);
                for (std::size_t i = 1; i < remaining_block_indexes.size(); ++i)
                {
                    remaining_block_indexes[i] =
                        remaining_block_indexes[i - 1] + counts[i - 1] +
                        hpx::parallel::detail::distance(
                            remaining_blocks[i - 1].last,
                            remaining_blocks[i].first);
                }

                std::size_t const boundary_end_index =
                    hpx::parallel::detail::distance(first, boundary);
                std::size_t boundary_begin_index =
                    boundary_end_index - count_sum;

                dest_iters[0] = std::next(first, boundary_begin_index);
                dest_iter_indexes[0] = boundary_begin_index;

                for (std::size_t i = 0; i < dest_iters.size() - 1; ++i)
                {
                    dest_iters[i + 1] = std::next(dest_iters[i], counts[i]);
                    dest_iter_indexes[i + 1] = dest_iter_indexes[i] + counts[i];
                }

                for (std::int64_t i =
                         static_cast<std::int64_t>(dest_iters.size() - 1);
                    i >= 0; --i)
                {
                    if (remaining_blocks[i].first == dest_iters[i])
                        continue;

                    if (remaining_block_indexes[i] + counts[i] <=
                        dest_iter_indexes[i])
                    {
                        // when the ranges are not overlapped each other.
                        swap_ranges_forward(remaining_blocks[i].first,
                            remaining_blocks[i].last, dest_iters[i]);
                    }
                    else
                    {
                        // when the ranges are overlapped each other.
                        swap_ranges_forward(remaining_blocks[i].first,
                            dest_iters[i], remaining_blocks[i].last);
                    }
                }

                return {dest_iters[0], boundary};
            }

            // The function which merges remaining blocks into
            //     one block which is adjacent to boundary.
            template <typename FwdIter>
            static block<FwdIter> merge_remaining_blocks(
                std::vector<block<FwdIter>>& remaining_blocks, FwdIter boundary,
                FwdIter first)
            {
                if (remaining_blocks.empty())
                    return {boundary, boundary};

                if (remaining_blocks.front().block_no < 0)
                {
                    // when blocks are placed in left side of boundary.
                    return merge_leftside_remaining_blocks(
                        remaining_blocks, boundary, first);
                }
                else
                {
                    // when blocks are placed in right side of boundary.
                    FwdIter boundary_end = boundary;
                    for (auto& block : remaining_blocks)
                    {
                        if (block.first == boundary_end)
                        {
                            boundary_end = block.last;
                            continue;
                        }

                        boundary_end = swap_ranges_forward(
                            block.first, block.last, boundary_end);
                    }

                    return {boundary, boundary_end};
                }
            }

            // The elements of a block. Up to a block per core is left for the
            // sequential steps at the end, so the blocks are a small part of
            // the elements of a core. Measured on three machines, for ranges
            // with 10 to 90 percent of the elements on one side: 32 to 96
            // blocks per core take the same time, 8 take up to four times as
            // long.
            static constexpr std::size_t block_size(
                std::size_t const count, std::size_t const cores) noexcept
            {
                constexpr std::size_t blocks_per_core = 48;
                constexpr std::size_t min_block_size = 500;
                return (
                    std::max) (count / cores / blocks_per_core, min_block_size);
            }

            // (changes the number of cores of the policy's executor)
            template <typename ExPolicy, typename FwdIter, typename Pred,
                typename Proj>
            static FwdIter call(ExPolicy& policy, FwdIter first, FwdIter last,
                Pred&& pred, Proj&& proj)
            {
                if (first == last)
                    return first;

                std::size_t const count =
                    hpx::parallel::detail::distance(first, last);
                std::size_t cores = 1;
                partition_chunks(policy, iteration_factors::partition, first,
                    count, pred, proj, cores);
                if (cores == 1)
                {
                    return partition_on_one_core(policy, [&]() -> FwdIter {
                        return sequential_partition(first, last, pred, proj);
                    });
                }

                block_manager<FwdIter> block_manager(
                    first, count, block_size(count, cores));
                std::vector<block<FwdIter>> remaining_blocks(cores);

                // Main parallel phase: perform sub-partitioning on each core.
                execution::bulk_sync_execute(
                    policy.executor(),
                    [&](std::size_t const i) {
                        remaining_blocks[i] =
                            partition_thread(block_manager, pred, proj);
                    },
                    cores);

                FwdIter boundary = block_manager.boundary();

                // Remove blocks that are empty.
                remaining_blocks.erase(
                    std::remove_if(std::begin(remaining_blocks),
                        std::end(remaining_blocks),
                        [](block<FwdIter> const& block) -> bool {
                            return block.empty();
                        }),
                    std::end(remaining_blocks));

                // Sort remaining blocks to be listed from left to right.
                std::sort(
                    std::begin(remaining_blocks), std::end(remaining_blocks));

                // Collapse remaining blocks each other.
                collapse_remaining_blocks(remaining_blocks, pred, proj);

                // Merge remaining blocks into one block
                //     which is adjacent to boundary.
                block<FwdIter> unpartitioned_block =
                    merge_remaining_blocks(remaining_blocks, boundary, first);

                // Perform sequential partition to unpartitioned range.
                FwdIter real_boundary =
                    sequential_partition(unpartitioned_block.first,
                        unpartitioned_block.last, pred, proj);

                return real_boundary;
            }
        };

        HPX_CXX_CORE_EXPORT template <typename FwdIter>
        struct partition : algorithm<partition<FwdIter>, FwdIter>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            static constexpr bool uses_legacy_futures = true;

            constexpr partition() noexcept
              : algorithm<partition, FwdIter>("partition")
            {
            }

            template <typename ExPolicy, typename Sent, typename Pred,
                typename Proj>
            static constexpr FwdIter sequential(
                ExPolicy, FwdIter first, Sent last, Pred&& pred, Proj&& proj)
            {
                auto last_iter = detail::advance_to_sentinel(first, last);
                return sequential_partition(first, last_iter,
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
            }

            template <typename ExPolicy, typename Sent, typename Pred,
                typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter first,
                Sent last, Pred&& pred, Proj&& proj)
            {
                using policy_type = std::decay_t<ExPolicy>;

                auto last_iter = detail::advance_to_sentinel(first, last);
                auto run =
                    [policy = policy_type(policy), first, last_iter,
                        pred = HPX_FORWARD(Pred, pred),
                        proj = HPX_FORWARD(Proj, proj)]() mutable -> FwdIter {
                    return partition_helper::call(
                        policy, first, last_iter, pred, proj);
                };
                return run_partition<FwdIter>(
                    HPX_FORWARD(ExPolicy, policy), HPX_MOVE(run));
            }
        };
        /// \endcond
    }    // namespace detail

    /////////////////////////////////////////////////////////////////////////////
    // partition_copy
    namespace detail {
        /// \cond NOINTERNAL

        HPX_CXX_CORE_EXPORT template <typename IterTuple>
        struct partition_copy : algorithm<partition_copy<IterTuple>, IterTuple>
        {
            static constexpr bool uses_legacy_futures = true;

            // (the sequential algorithm calls the predicate with packs only
            // if it can write packs to the outputs as well)
            template <typename ExPolicy, typename Iter, typename Sent,
                typename OutIter1, typename OutIter2, typename Pred,
                typename Proj = hpx::identity>
            static constexpr bool calls_with_packs = parts_call_with_packs_v<
                sequential_partition_copy_t<policy_kind_t<ExPolicy>>, Iter,
                OutIter1, OutIter2, Pred, Proj>;

            constexpr partition_copy() noexcept
              : algorithm<partition_copy, IterTuple>("partition_copy")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter1, typename OutIter2, typename Pred,
                typename Proj = hpx::identity>
            static constexpr hpx::tuple<InIter, OutIter1, OutIter2> sequential(
                ExPolicy, InIter first, Sent last, OutIter1 dest_true,
                OutIter2 dest_false, Pred&& pred, Proj&& proj)
            {
                auto last_iter = detail::advance_to_sentinel(first, last);
                return sequential_partition_copy<ExPolicy>(first, last_iter,
                    dest_true, dest_false, HPX_FORWARD(Pred, pred),
                    HPX_FORWARD(Proj, proj));
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2, typename FwdIter3, typename Pred,
                typename Proj = hpx::identity>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first,
                Sent last, FwdIter2 dest_true, FwdIter3 dest_false, Pred&& pred,
                Proj&& proj)
            {
                using result = util::detail::algorithm_result<ExPolicy,
                    hpx::tuple<FwdIter1, FwdIter2, FwdIter3>>;
                using difference_type =
                    typename std::iterator_traits<FwdIter1>::difference_type;
                // (the outputs may have iterators of different categories)
                using position_true = output_position<FwdIter2>;
                using position_false = output_position<FwdIter3>;
                using output_positions =
                    std::pair<position_true, position_false>;

                if (first == last)
                    return result::get(
                        hpx::make_tuple(first, dest_true, dest_false));

                auto last_iter = first;
                difference_type count =
                    detail::advance_and_get_distance(last_iter, last);

                output_positions init(position_true::start(dest_true),
                    position_false::start(dest_false));

                // step 1 may count with packs whatever the outputs are
                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    parts_call_with_packs_v<
                        sequential_partition_copy_t<policy_kind_t<ExPolicy>>,
                        FwdIter1, Pred, Proj>>;
                using scan_partitioner_type = util::scan_partitioner<ExPolicy,
                    hpx::tuple<FwdIter1, FwdIter2, FwdIter3>, output_positions,
                    void, handler>;
                using policy_type = std::decay_t<ExPolicy>;

                // an iteration has the size of the predicate called with an
                // element
                auto const size1 = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<FwdIter1, Proj>>(
                    parts_iteration_cost_v<
                        sequential_partition_copy_t<policy_kind_t<ExPolicy>>,
                        FwdIter1, Pred, Proj>,
                    pred, first);

                // Predicates that may be called twice for an element are
                // called again in step 3. For any other predicate step 1
                // stores its results, step 3 copies by these flags, and the
                // first part is copied in step 1 (see
                // partition_copy_calls_twice_v).
                using projected_type =
                    std::remove_cvref_t<std::invoke_result_t<Proj&,
                        std::iter_reference_t<FwdIter1>>>;
                constexpr bool calls_twice =
                    partition_copy_calls_twice_v<Pred, Proj, projected_type>;
                std::shared_ptr<bool[]> flags_owner;
                if constexpr (!calls_twice)
                {
                    flags_owner.reset(new bool[count]);
                }
                // (each job copies its step, f4 keeps the flags alive)
                bool* const flags = flags_owner.get();

                // The parts of inputs that aren't random access carry the
                // position of their flags along: finding it from first would
                // walk the input from its beginning for each part. (By the
                // iterator category, which std::distance goes by.)
                constexpr bool carries_flags = !calls_twice &&
                    !std::is_base_of_v<std::random_access_iterator_tag,
                        typename std::iterator_traits<
                            FwdIter1>::iterator_category>;
                using part_iterator = std::conditional_t<carries_flags,
                    hpx::util::zip_iterator<FwdIter1, bool*>, FwdIter1>;
                auto const input_of = [](part_iterator const& part) {
                    if constexpr (carries_flags)
                    {
                        return hpx::get<0>(part.get_iterator_tuple());
                    }
                    else
                    {
                        return part;
                    }
                };
                auto const flags_of = [first, flags](
                                          part_iterator const& part) -> bool* {
                    if constexpr (carries_flags)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(flags);
                        return hpx::get<1>(part.get_iterator_tuple());
                    }
                    else
                    {
                        return flags + std::distance(first, part);
                    }
                };

                // copies a part to its place in the outputs, returns the
                // positions after it
                auto const copy_part =
                    [dest_true, dest_false](FwdIter1 part_begin,
                        std::size_t part_size, FwdIter2 part_true,
                        FwdIter3 part_false, auto& part_pred,
                        auto& part_proj) -> output_positions {
                    auto const result = sequential_partition_copy<policy_type>(
                        part_begin, std::next(part_begin, part_size), part_true,
                        part_false, part_pred, part_proj);
                    return output_positions(
                        position_true::end_of(dest_true, hpx::get<1>(result)),
                        position_false::end_of(
                            dest_false, hpx::get<2>(result)));
                };

                auto f1 =
                    [first, dest_true, dest_false, copy_part, input_of,
                        flags_of, pred,
                        proj](part_iterator const& part, std::size_t part_size,
                        auto const&... start) mutable -> output_positions {
                    FwdIter1 const part_begin = input_of(part);
                    std::size_t true_count = 0;
                    // with a start value (a loop of a single chunk, see
                    // scan_partitioner) the elements are copied to their
                    // place in step 1, which makes step 3 unnecessary
                    if constexpr (sizeof...(start) != 0)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(flags_of);
                        output_positions const place(start...);
                        return copy_part(part_begin, part_size,
                            place.first.get(dest_true),
                            place.second.get(dest_false), pred, proj);
                    }
                    else if constexpr (calls_twice)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(dest_true);
                        HPX_UNUSED(dest_false);
                        HPX_UNUSED(flags_of);
                        HPX_UNUSED(copy_part);
                        true_count = sequential_partition_copy<policy_type>(
                            part_begin, part_size, pred, proj);
                    }
                    else if (part_begin == first)
                    {
                        // the place of the first part is known
                        return copy_part(part_begin, part_size, dest_true,
                            dest_false, pred, proj);
                    }
                    else
                    {
                        true_count = sequential_partition_copy<policy_type>(
                            part_begin, part_size, flags_of(part), pred, proj);
                    }
                    return output_positions(position_true::elements(true_count),
                        position_false::elements(part_size - true_count));
                };

                auto f2 =
                    [](output_positions const& prev,
                        output_positions const& curr) -> output_positions {
                    return output_positions(
                        position_true::next(prev.first, curr.first),
                        position_false::next(prev.second, curr.second));
                };

                auto f3 = [first, dest_true, dest_false, input_of, flags_of,
                              pred = HPX_FORWARD(Pred, pred),
                              proj = HPX_FORWARD(Proj, proj)](
                              part_iterator const& part, std::size_t part_size,
                              output_positions const& place) mutable -> void {
                    FwdIter1 const part_begin = input_of(part);
                    dest_true = place.first.get(dest_true);
                    dest_false = place.second.get(dest_false);
                    if constexpr (calls_twice)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(flags_of);
                        sequential_partition_copy<policy_type>(part_begin,
                            std::next(part_begin, part_size), dest_true,
                            dest_false, pred, proj);
                    }
                    else
                    {
                        HPX_UNUSED(pred);
                        HPX_UNUSED(proj);
                        if (part_begin == first)
                        {
                            return;    // copied in step 1
                        }
                        bool const* flag = flags_of(part);
                        partition_copy_n(part_begin, part_size, dest_true,
                            dest_false,
                            [flag](std::size_t const i, auto const&) {
                                return flag[i];
                            });
                    }
                };

                auto f4 = [last_iter, dest_true, dest_false, flags_owner](
                              std::vector<output_positions>&& items,
                              std::vector<hpx::future<void>>&&) mutable
                    -> hpx::tuple<FwdIter1, FwdIter2, FwdIter3> {
                    HPX_UNUSED(flags_owner);
                    dest_true = items.back().first.get(dest_true);
                    dest_false = items.back().second.get(dest_false);

                    return hpx::make_tuple(last_iter, dest_true, dest_false);
                };

                part_iterator part_first = [&] {
                    if constexpr (carries_flags)
                    {
                        return part_iterator(first, flags);
                    }
                    else
                    {
                        return first;
                    }
                }();

                return scan_partitioner_type::call(
                    HPX_FORWARD(ExPolicy, policy), part_first, count, init,
                    // step 1 performs first part of scan algorithm
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size1),
                    // step 2 propagates the partition results from left
                    // to right
                    HPX_MOVE(f2),
                    // step 3 runs final accumulation on each partition
                    HPX_MOVE(f3),
                    // step 4 use this return value
                    HPX_MOVE(f4));
            }
        };
        HPX_CXX_CORE_EXPORT template <typename Result>
        struct stencil_partition_copy
          : algorithm<stencil_partition_copy<Result>, Result>
        {
            static constexpr bool uses_legacy_futures = true;

            constexpr stencil_partition_copy() noexcept
              : algorithm<stencil_partition_copy, Result>("partition_copy")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename StencilIter, typename OutTrue, typename OutFalse,
                typename Pred, typename Proj>
            static constexpr Result sequential(ExPolicy, InIter first,
                Sent last, StencilIter stencil, OutTrue dest_true,
                OutFalse dest_false, Pred&& pred, Proj&& proj)
            {
                for (; first != last; ++first, ++stencil)
                {
                    if (HPX_INVOKE(pred, HPX_INVOKE(proj, *stencil)))
                    {
                        *dest_true = *first;
                        ++dest_true;
                    }
                    else
                    {
                        *dest_false = *first;
                        ++dest_false;
                    }
                }
                return Result(
                    HPX_MOVE(first), HPX_MOVE(dest_true), HPX_MOVE(dest_false));
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename StencilIter, typename OutTrue, typename OutFalse,
                typename Pred, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, InIter first,
                Sent last, StencilIter stencil, OutTrue dest_true,
                OutFalse dest_false, Pred&& pred, Proj&& proj)
            {
                using result = util::detail::algorithm_result<ExPolicy, Result>;
                if (first == last)
                {
                    return result::get(Result(first, dest_true, dest_false));
                }

                auto end = first;
                auto const count = static_cast<std::size_t>(
                    detail::advance_and_get_distance(end, last));
                using true_position = output_position<OutTrue>;
                using false_position = output_position<OutFalse>;
                using positions = std::pair<true_position, false_position>;
                using part_iterator =
                    hpx::util::zip_iterator<InIter, StencilIter, bool*>;

                // A chunk carries its flag position even for forward iterators.
                // The final scan step owns the flags until all copies finish.
                std::shared_ptr<bool[]> flags(new bool[count]);
                part_iterator const parts(first, stencil, flags.get());
                auto const size = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<StencilIter, Proj>>(
                    iteration_factors::partition_copy, pred, stencil);

                auto classify = [pred = HPX_FORWARD(Pred, pred),
                                    proj = HPX_FORWARD(Proj, proj)](
                                    part_iterator const& part,
                                    std::size_t part_size) mutable {
                    auto const& iterators = part.get_iterator_tuple();
                    auto selection = hpx::get<1>(iterators);
                    bool* const flag = hpx::get<2>(iterators);
                    std::size_t selected = 0;
                    for (std::size_t i = 0; i != part_size; ++i, ++selection)
                    {
                        bool const keep = static_cast<bool>(
                            HPX_INVOKE(pred, HPX_INVOKE(proj, *selection)));
                        flag[i] = keep;
                        selected += keep;
                    }
                    return positions(true_position::elements(selected),
                        false_position::elements(part_size - selected));
                };

                auto combine = [](positions const& before,
                                   positions const& chunk) {
                    return positions(
                        true_position::next(before.first, chunk.first),
                        false_position::next(before.second, chunk.second));
                };

                auto copy = [dest_true, dest_false](part_iterator const& part,
                                std::size_t part_size, positions const& place) {
                    auto const& iterators = part.get_iterator_tuple();
                    auto const& input = hpx::get<0>(iterators);
                    bool const* const flag = hpx::get<2>(iterators);
                    partition_copy_n(input, part_size,
                        place.first.get(dest_true),
                        place.second.get(dest_false),
                        [flag](std::size_t i, auto const&) { return flag[i]; });
                };

                auto finish = [end, dest_true, dest_false,
                                  flags = HPX_MOVE(flags)](
                                  std::vector<positions>&& items,
                                  std::vector<hpx::future<void>>&&) {
                    HPX_UNUSED(flags);
                    return Result(end, items.back().first.get(dest_true),
                        items.back().second.get(dest_false));
                };

                return util::scan_partitioner<ExPolicy, Result, positions,
                    void>::call(HPX_FORWARD(ExPolicy, policy), parts, count,
                    positions(true_position::start(dest_true),
                        false_position::start(dest_false)),
                    hpx::threads::detail::with_task_size(
                        HPX_MOVE(classify), size),
                    HPX_MOVE(combine), HPX_MOVE(copy), HPX_MOVE(finish));
            }
        };

        /// \endcond
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter1,
        typename FwdIter2, typename FwdIter3, typename Pred,
        typename Proj = hpx::identity>
    // clang-format off
        requires (
            hpx::is_execution_policy_v<ExPolicy> &&
            hpx::traits::is_iterator_v<FwdIter1> &&
            hpx::traits::is_iterator_v<FwdIter2> &&
            hpx::traits::is_iterator_v<FwdIter3> &&
            traits::is_projected_v<Proj, FwdIter1> &&
            traits::is_indirect_callable_v<ExPolicy, Pred,
                traits::projected<Proj, FwdIter1>>
        )
    // clang-format on
    decltype(auto) partition_copy(ExPolicy&& policy, FwdIter1 first,
        FwdIter1 last, FwdIter2 dest_true, FwdIter3 dest_false, Pred&& pred,
        Proj&& proj = Proj())
    {
        static_assert(std::forward_iterator<FwdIter1>,
            "Required at least forward iterator.");
        static_assert(std::forward_iterator<FwdIter2>,
            "Requires at least forward iterator.");
        static_assert(std::forward_iterator<FwdIter3>,
            "Requires at least forward iterator.");

#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 100000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        using result_type = hpx::tuple<FwdIter1, FwdIter2, FwdIter3>;

        return parallel::tuple_to_pair(
            detail::partition_copy<result_type>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, dest_true,
                dest_false, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj)));
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 100000
#pragma GCC diagnostic pop
#endif
    }
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::stable_partition
    HPX_CXX_CORE_EXPORT inline constexpr struct stable_partition_t final
      : hpx::detail::tag_dispatch<stable_partition_t,
            hpx::detail::tag_parallel_algorithm<stable_partition_t>>
    {
        template <typename BidirIter, typename F>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<BidirIter> &&
                hpx::is_invocable_v<F, hpx::traits::iter_value_t<BidirIter>>
        )
        // clang-format on
        static BidirIter invoke_default(BidirIter first, BidirIter last, F f)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            return hpx::parallel::detail::stable_partition<BidirIter>().call2(
                hpx::execution::seq, std::true_type{}, first, last, HPX_MOVE(f),
                hpx::identity_v);
        }

        template <typename ExPolicy, typename BidirIter, typename F>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<BidirIter> &&
                hpx::is_invocable_v<F, hpx::traits::iter_value_t<BidirIter>>
        )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, BidirIter first, BidirIter last, F f)
        {
            static_assert(std::bidirectional_iterator<BidirIter>,
                "Requires at least bidirectional iterator.");

            using is_seq = std::integral_constant<bool,
                hpx::is_sequenced_execution_policy_v<ExPolicy> ||
                    !std::random_access_iterator<BidirIter>>;

            return hpx::parallel::detail::stable_partition<BidirIter>().call2(
                HPX_FORWARD(ExPolicy, policy), is_seq(), first, last,
                HPX_MOVE(f), hpx::identity_v);
        }
    } stable_partition{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::partition
    HPX_CXX_CORE_EXPORT inline constexpr struct partition_t final
      : hpx::detail::tag_dispatch<partition_t,
            hpx::detail::tag_parallel_algorithm<partition_t>>
    {
        template <typename FwdIter, typename Pred>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred, hpx::traits::iter_value_t<FwdIter>>
        )
        // clang-format on
        static FwdIter invoke_default(FwdIter first, FwdIter last, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Required at least forward iterator.");

            return hpx::parallel::detail::partition<FwdIter>().call(
                hpx::execution::seq, first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }

        template <typename ExPolicy, typename FwdIter, typename Pred>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred, hpx::traits::iter_value_t<FwdIter>>
        )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Required at least forward iterator.");

            return hpx::parallel::detail::partition<FwdIter>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }
    } partition{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::partition_copy
    HPX_CXX_CORE_EXPORT inline constexpr struct partition_copy_t final
      : hpx::detail::tag_dispatch<partition_copy_t,
            hpx::detail::tag_parallel_algorithm<partition_copy_t>>
    {
        template <typename FwdIter1, typename FwdIter2, typename FwdIter3,
            typename Pred>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::traits::is_iterator_v<FwdIter3> &&
                hpx::is_invocable_v<Pred, hpx::traits::iter_value_t<FwdIter1>>
            )
        // clang-format on
        static std::pair<FwdIter2, FwdIter3> invoke_default(FwdIter1 first,
            FwdIter1 last, FwdIter2 dest_true, FwdIter3 dest_false, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Required at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter3>,
                "Requires at least forward iterator.");

            using result_type = hpx::tuple<FwdIter1, FwdIter2, FwdIter3>;

            return parallel::tuple_to_pair(
                parallel::detail::partition_copy<result_type>().call(
                    hpx::execution::seq, first, last, dest_true, dest_false,
                    HPX_MOVE(pred), hpx::identity_v));
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
            typename FwdIter3, typename Pred>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::traits::is_iterator_v<FwdIter3> &&
                hpx::is_invocable_v<Pred, hpx::traits::iter_value_t<FwdIter1>>
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first,
            FwdIter1 last, FwdIter2 dest_true, FwdIter3 dest_false, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Required at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter3>,
                "Requires at least forward iterator.");

            using result_type = hpx::tuple<FwdIter1, FwdIter2, FwdIter3>;

            return parallel::tuple_to_pair(
                parallel::detail::partition_copy<result_type>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last, dest_true,
                    dest_false, HPX_MOVE(pred), hpx::identity_v));
        }
    } partition_copy{};
}    // namespace hpx

#endif    // DOXYGEN
