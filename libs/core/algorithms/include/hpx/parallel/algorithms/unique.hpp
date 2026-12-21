//  Copyright (c) 2017 Taeguk Kwon
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::unique, hpx::unique_copy
/// \headerfile hpx/algorithm.hpp

#pragma once

#if defined(DOXYGEN)

namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Eliminates all but the first element from every consecutive group of
    /// equivalent elements from the range [first, last) and returns a
    /// past-the-end iterator for the new logical end of the range.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first - 1 applications of
    ///         the predicate \a pred and no more than twice as many
    ///         applications of the projection \a proj.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a unique requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::equal_to<>
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     binary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The types \a Type1 and \a Type2 must be
    ///                     such that objects of types \a FwdIter can be
    ///                     dereferenced and then implicitly converted to
    ///                     both \a Type1 and \a Type2
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a pred is invoked.
    ///
    /// \returns  The \a unique algorithm returns \a FwdIter.
    ///           The \a unique algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename FwdIter,
        typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
    FwdIter unique(FwdIter first, FwdIter last, Pred&& pred = Pred(),
        Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Eliminates all but the first element from every consecutive group of
    /// equivalent elements from the range [first, last) and returns a
    /// past-the-end iterator for the new logical end of the range. Executed
    /// according to the policy.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first - 1 applications of
    ///         the predicate \a pred and no more than twice as many
    ///         applications of the projection \a proj.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a unique requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::equal_to<>
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity.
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
    ///                     binary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The types \a Type1 and \a Type2 must be
    ///                     such that objects of types \a FwdIter can be
    ///                     dereferenced and then implicitly converted to
    ///                     both \a Type1 and \a Type2
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a pred is invoked.
    ///
    /// The assignments in the parallel \a unique algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a unique algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a unique algorithm returns a \a hpx::future<FwdIter>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or \a parallel_task_policy and
    ///           returns \a FwdIter otherwise.
    ///           The \a unique algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename ExPolicy, typename FwdIter,
        typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
    typename parallel::util::detail::algorithm_result<ExPolicy,
        FwdIter>::type
    unique(ExPolicy&& policy, FwdIter first, FwdIter last,
        Pred&& pred = Pred(), Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Copies the elements from the range [first, last),
    /// to another range beginning at \a dest in such a way that
    /// there are no consecutive equal elements. Only the first element of
    /// each group of equal elements is copied.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first - 1 applications of
    ///         the predicate \a pred and no more than twice as many
    ///         applications of the projection \a proj
    ///
    /// \tparam InIter      The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    /// \tparam OutIter     The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     output iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a unique_copy requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::equal_to<>
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     binary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a, const Type &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter can be dereferenced and then
    ///                     implicitly converted to \a Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a pred is invoked.
    ///
    /// \returns  The \a unique_copy algorithm returns a
    ///           returns \a OutIter.
    ///           The \a unique_copy algorithm returns the destination
    ///           iterator to the end of the \a dest range.
    ///
    template <typename InIter, typename OutIter,
        typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
    OutIter unique_copy(InIter first, InIter last, OutIter dest,
        Pred&& pred = Pred(), Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Copies the elements from the range [first, last),
    /// to another range beginning at \a dest in such a way that
    /// there are no consecutive equal elements. Only the first element of
    /// each group of equal elements is copied. Executed according to the policy.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first - 1 applications of
    ///         the predicate \a pred and no more than twice as many
    ///         applications of the projection \a proj
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter1    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a unique_copy requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::equal_to<>
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to \a hpx::identity.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param pred         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is an
    ///                     binary predicate which returns \a true for the
    ///                     required elements. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     bool pred(const Type &a, const Type &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that an object of
    ///                     type \a FwdIter1 can be dereferenced and then
    ///                     implicitly converted to \a Type.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each of the elements as a
    ///                     projection operation before the actual predicate
    ///                     \a pred is invoked.
    ///
    /// The assignments in the parallel \a unique_copy algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a unique_copy algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a unique_copy algorithm returns a
    ///           \a hpx::future<FwdIter2> if the execution policy
    ///           is of type \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a FwdIter2 otherwise.
    ///           The \a unique_copy algorithm returns the pair of
    ///           the source iterator to \a last, and
    ///           the destination iterator to the end of the \a dest range.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
        typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
    typename parallel::util::detail::algorithm_result<ExPolicy,
        FwdIter2>::type
     unique_copy(ExPolicy&& policy, FwdIter1 first, FwdIter1 last,
         FwdIter2 dest, Pred&& pred = Pred(), Proj&& proj = Proj());

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/detail/unique.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/clear_container.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner.hpp>
#include <hpx/parallel/util/scan_partitioner.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ratio>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::parallel {

    /////////////////////////////////////////////////////////////////////////////
    // unique
    namespace detail {
        /// \cond NOINTERNAL

        // The chunk function of hpx::unique: runs the sequential unique on a
        // part and returns the first element of the part and the end of the
        // elements it keeps. A named type, so that executors can recognize
        // the chunks.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
            typename Pred, typename Proj>
        struct unique_iteration
        {
            using execution_policy_type = ExPolicy;

            Pred pred_;
            Proj proj_;

            std::pair<FwdIter, FwdIter> operator()(
                FwdIter part_begin, std::size_t part_size)
            {
                FwdIter part_end = std::next(part_begin,
                    static_cast<std::iter_difference_t<FwdIter>>(part_size));
                return {part_begin,
                    sequential_unique<ExPolicy>(
                        part_begin, part_end, pred_, proj_)};
            }
        };

        HPX_CXX_CORE_EXPORT template <typename Iter, typename Result = Iter>
        struct unique : public algorithm<unique<Iter, Result>, Result>
        {
            constexpr unique() noexcept
              : algorithm<unique, Result>("unique")
            {
            }

            static constexpr Result make_result(Iter new_end, Iter end)
            {
                if constexpr (std::is_same_v<Result, Iter>)
                    return new_end;
                else
                    return {new_end, end};
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename Pred, typename Proj>
            static constexpr Result sequential(
                ExPolicy, InIter first, Sent last, Pred&& pred, Proj&& proj)
            {
                if constexpr (std::is_same_v<Result, InIter>)
                {
                    return sequential_unique<ExPolicy>(first, last,
                        HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
                }
                else if constexpr (std::is_same_v<InIter, Sent>)
                {
                    return {
                        sequential_unique<ExPolicy>(first, last,
                            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj)),
                        last};
                }
                else
                {
                    return sequential_unique_result(first, last,
                        HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
                }
            }

            // The parallel unique runs the sequential unique on each part of
            // the range: a part keeps its first element where it is and
            // moves the elements it keeps after it, comparing the first of
            // them with the first element of the part instead of the last
            // element the previous part keeps (which isn't known yet). The
            // parts don't write an element of another part, and they don't
            // move their first element. Then the elements kept by the parts
            // are moved after those of the previous parts, the first element
            // of a part only if it differs from the last element kept before
            // it. For a predicate that is an equivalence relation, as unique
            // requires, this keeps the same elements as the sequential
            // unique.
            template <typename ExPolicy, typename FwdIter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter first,
                Sent last, Pred&& pred, Proj&& proj)
            {
                if constexpr (std::random_access_iterator<FwdIter> &&
                    std::indirectly_swappable<FwdIter>)
                {
                    return parallel_moves(HPX_FORWARD(ExPolicy, policy), first,
                        last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
                }
                else
                {
                    return sequential_moves(HPX_FORWARD(ExPolicy, policy),
                        first, last, HPX_FORWARD(Pred, pred),
                        HPX_FORWARD(Proj, proj));
                }
            }

            // Forward iterators: the last step moves the kept elements of
            // the parts one part after the other.
            template <typename ExPolicy, typename FwdIter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) sequential_moves(ExPolicy&& policy,
                FwdIter first, Sent last, Pred&& pred, Proj&& proj)
            {
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy, Result>;
                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                auto [count, end] =
                    detail::distance_and_end<!std::is_same_v<Result, FwdIter>>(
                        first, last);

                if constexpr (!has_scheduler_executor)
                {
                    if (count < 2)
                    {
                        std::advance(first, count);
                        return algorithm_result::get(make_result(first, end));
                    }
                }

                // the first element of a part and the end of the elements it
                // keeps
                using part_result = std::pair<FwdIter, FwdIter>;

                // an iteration has the size of the comparison of two
                // elements (see unique_copy), or that of the loop the parts
                // run (see parts_iteration_factor)
                auto const size = task_size_of_parts_iteration<void,
                    iteration_factors::unique,
                    parts_iteration_factor<
                        sequential_unique_t<policy_kind_no_unseq_t<ExPolicy>>,
                        FwdIter, std::decay_t<Pred>, std::decay_t<Proj>>,
                    task_size_argument_t<FwdIter, Proj>,
                    task_size_argument_t<FwdIter, Proj>>(pred, first);
                auto f1 = unique_iteration<std::decay_t<ExPolicy>, FwdIter,
                    std::decay_t<Pred>, std::decay_t<Proj>>{pred, proj};

                auto f2 = [first, end, pred = HPX_FORWARD(Pred, pred),
                              proj = HPX_FORWARD(Proj, proj)](
                              auto&& parts) mutable -> Result {
                    auto part = std::begin(parts);
                    auto const parts_end = std::end(parts);
                    if (part == parts_end)
                    {
                        // (an empty range, see has_scheduler_executor)
                        return make_result(first, end);
                    }

                    // the elements of the first part stay where they are
                    // (the iterators are deduced from the parts, so that
                    // the comparisons below depend on them: GCC 14 rejects
                    // a call of a captured function that doesn't)
                    auto last_kept = std::next(part->first,
                        std::distance(part->first, part->second) - 1);
                    auto dest = part->second;

                    while (++part != parts_end)
                    {
                        auto it = part->first;
                        if (HPX_INVOKE(pred, HPX_INVOKE(proj, *last_kept),
                                HPX_INVOKE(proj, *it)))
                        {
                            // the first element of the part repeats the
                            // last element kept before it
                            ++it;
                        }

                        for (/**/; it != part->second; ++it)
                        {
                            if (dest != it)
                            {
                                *dest = std::ranges::iter_move(it);
                            }
                            last_kept = dest;
                            ++dest;
                        }
                    }
                    return make_result(dest, end);
                };

                return util::partitioner<ExPolicy, Result, part_result>::call(
                    HPX_FORWARD(ExPolicy, policy), first, count,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                    hpx::unwrapping(HPX_MOVE(f2)));
            }

            // Random access iterators: the kept elements move in parallel
            // too, in place.
            //
            // After the sequential unique of the parts, run t (the elements
            // part t keeps, without its first one if that repeats the last
            // element kept before it) has m_t elements, starting at S_t. They
            // go to D_t, the number of elements kept before them. The
            // territory of run t is [E_(t-1), E_t), E_t = S_t + m_t: the
            // elements dropped between the runs t-1 and t, then the run. The
            // destination of the run starts E_(t-1) - D_t elements before its
            // territory: its first f_t = min(E_(t-1) - D_t, m_t) elements
            // (its front) go to the territories before it, the others (its
            // rest) to the start of its own territory.
            //
            // Step 1 rotates each territory so that the rest is at its start,
            // followed by the front (with reversals, all territories in
            // parallel). Step 2 moves the fronts to their destinations, at the
            // ends of the territories before them: a front overwrites the
            // fronts there, so it moves when they have moved (the fronts are
            // the nodes of a dependency graph, see
            // bulk_sync_execute_dependent), or the fronts move one after the
            // other if that's faster: with few dropped elements, where each
            // front has the few elements dropped before it, or with long
            // chains of fronts that wait for each other.
            template <typename ExPolicy, typename FwdIter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) parallel_moves(ExPolicy&& policy,
                FwdIter first, Sent last, Pred&& pred, Proj&& proj)
            {
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy, Result>;
                using difference_type = std::iter_difference_t<FwdIter>;
                using value_type = std::iter_value_t<FwdIter>;
                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                auto [distance, end] =
                    detail::distance_and_end<!std::is_same_v<Result, FwdIter>>(
                        first, last);
                auto const count = static_cast<std::size_t>(distance);

                if constexpr (!has_scheduler_executor)
                {
                    if (count < 2)
                    {
                        std::advance(first, count);
                        return algorithm_result::get(make_result(first, end));
                    }
                }

                // the first element of a part and the end of the elements it
                // keeps
                using part_result = std::pair<FwdIter, FwdIter>;

                // an iteration has the size of the comparison of two
                // elements (see unique_copy), or that of the loop the parts
                // run (see parts_iteration_factor)
                auto const size = task_size_of_parts_iteration<void,
                    iteration_factors::unique,
                    parts_iteration_factor<
                        sequential_unique_t<policy_kind_no_unseq_t<ExPolicy>>,
                        FwdIter, std::decay_t<Pred>, std::decay_t<Proj>>,
                    task_size_argument_t<FwdIter, Proj>,
                    task_size_argument_t<FwdIter, Proj>>(pred, first);
                auto f1 = unique_iteration<std::decay_t<ExPolicy>, FwdIter,
                    std::decay_t<Pred>, std::decay_t<Proj>>{pred, proj};

                auto f2 = [params = policy.parameters(),
                              exec = policy.executor(), first, end, count,
                              pred = HPX_FORWARD(Pred, pred),
                              proj = HPX_FORWARD(Proj, proj)](
                              auto&& parts) mutable -> Result {
                    if (std::empty(parts))
                    {
                        // (an empty range, see has_scheduler_executor)
                        return make_result(first, end);
                    }

                    auto at = [first](std::size_t pos) {
                        return std::next(
                            first, static_cast<difference_type>(pos));
                    };

                    struct run_data
                    {
                        std::size_t source = 0;    // S_t
                        std::size_t size = 0;      // m_t
                        std::size_t dest = 0;      // D_t
                        std::size_t front = 0;     // f_t
                        // where step 1 leaves the front
                        std::size_t front_at = 0;
                        // the node of the front in the graph of step 2
                        std::uint32_t node = 0;
                    };

                    // step 0: the runs (the elements kept before a run are
                    // still where the parts left them)
                    std::vector<run_data> runs;
                    runs.reserve(std::size(parts));
                    std::size_t kept = 0;
                    std::size_t last_kept = static_cast<std::size_t>(-1);
                    for (auto const& part : parts)
                    {
                        auto const part_begin = static_cast<std::size_t>(
                            std::distance(first, part.first));
                        auto const part_kept = static_cast<std::size_t>(
                            std::distance(part.first, part.second));

                        std::size_t skip = 0;
                        if (last_kept != static_cast<std::size_t>(-1) &&
                            part_kept != 0 &&
                            HPX_INVOKE(pred, HPX_INVOKE(proj, *at(last_kept)),
                                HPX_INVOKE(proj, *part.first)))
                        {
                            skip = 1;
                        }

                        run_data& run = runs.emplace_back();
                        run.source = part_begin + skip;
                        run.size = part_kept - skip;
                        run.dest = kept;
                        kept += run.size;
                        if (run.size != 0)
                        {
                            last_kept = run.source + run.size - 1;
                        }
                    }

                    // the jobs of a step: move the elements [a, a + n) to
                    // b, or reverse [a, a + n) (swap the elements i and
                    // n - 1 - i for i in [b, c))
                    struct job
                    {
                        bool reverse = false;
                        std::size_t a = 0;
                        std::size_t n = 0;
                        std::size_t b = 0;
                        std::size_t c = 0;
                    };

                    std::size_t const cores =
                        hpx::execution::experimental::processing_units_count(
                            params, exec, hpx::chrono::null_duration, count);

                    // a job takes at least 16 KiB of elements, and there are
                    // about 4 jobs per core for the elements of a step
                    constexpr std::size_t min_job =
                        (std::max) (static_cast<std::size_t>(
                                        16384 / sizeof(value_type)),
                            static_cast<std::size_t>(1));
                    auto job_size = [&](std::size_t elements) {
                        return (std::max) (min_job, elements / (4 * cores) + 1);
                    };

                    auto add_moves = [](std::vector<job>& jobs, std::size_t a,
                                         std::size_t n, std::size_t b,
                                         std::size_t chunk) {
                        for (std::size_t i = 0; i < n; i += chunk)
                        {
                            std::size_t const len = (std::min) (chunk, n - i);
                            jobs.push_back(job{false, a + i, len, b + i, 0});
                        }
                    };
                    auto add_reverse = [](std::vector<job>& jobs, std::size_t a,
                                           std::size_t n, std::size_t chunk) {
                        // (chunk counts elements, a pair has two)
                        std::size_t const pairs = n / 2;
                        std::size_t const pair_chunk = chunk / 2 + 1;
                        for (std::size_t i = 0; i < pairs; i += pair_chunk)
                        {
                            jobs.push_back(job{true, a, n, i,
                                (std::min) (pairs, i + pair_chunk)});
                        }
                    };

                    auto run_job = [at](job const& j) {
                        if (j.reverse)
                        {
                            FwdIter const begin = at(j.a);
                            FwdIter const end = at(j.a + j.n);
                            std::swap_ranges(
                                std::next(
                                    begin, static_cast<difference_type>(j.b)),
                                std::next(
                                    begin, static_cast<difference_type>(j.c)),
                                std::make_reverse_iterator(std::prev(
                                    end, static_cast<difference_type>(j.b))));
                        }
                        else
                        {
                            // (moves runs of trivially copyable elements
                            // with memmove)
                            std::move(at(j.a), at(j.a + j.n), at(j.b));
                        }
                    };
                    auto run_jobs = [&](std::vector<job> const& jobs) {
                        if (jobs.size() == 1)
                        {
                            run_job(jobs.front());
                        }
                        else if (!jobs.empty())
                        {
                            hpx::parallel::execution::bulk_sync_execute(
                                exec, run_job, jobs);
                        }
                    };

                    // step 1: rotate the territories
                    std::size_t step1_elements = 0;
                    std::size_t territory_begin = 0;
                    for (run_data& run : runs)
                    {
                        // (E_(t-1) - D_t is the number of elements dropped
                        // before run t - 1)
                        run.front =
                            (std::min) (territory_begin - run.dest, run.size);
                        run.front_at = run.source;
                        // (the rest moves unless it's at the start of the
                        // territory already)
                        std::size_t const rest = run.size - run.front;
                        if (rest != 0 &&
                            run.source + run.front != territory_begin)
                        {
                            step1_elements += 2 * run.size;
                        }
                        territory_begin = run.source + run.size;
                    }

                    if (step1_elements != 0)
                    {
                        std::size_t const chunk = job_size(step1_elements);
                        std::vector<job> whole, parts_of_it;
                        territory_begin = 0;
                        for (run_data& run : runs)
                        {
                            std::size_t const rest = run.size - run.front;
                            std::size_t const territory_end =
                                run.source + run.size;
                            if (rest != 0 &&
                                run.source + run.front != territory_begin)
                            {
                                std::size_t const gap =
                                    run.source - territory_begin;
                                if (run.front == 0 && gap >= rest)
                                {
                                    // no overlap: move the rest
                                    add_moves(whole, run.source, rest,
                                        territory_begin, chunk);
                                }
                                else
                                {
                                    // [gap][front][rest] -> [rest^r]
                                    // [front^r][gap^r] -> [rest][front]..
                                    add_reverse(whole, territory_begin,
                                        territory_end - territory_begin, chunk);
                                    add_reverse(parts_of_it, territory_begin,
                                        rest, chunk);
                                    add_reverse(parts_of_it,
                                        territory_begin + rest, run.front,
                                        chunk);
                                    run.front_at = territory_begin + rest;
                                }
                            }
                            territory_begin = territory_end;
                        }
                        run_jobs(whole);
                        run_jobs(parts_of_it);
                    }

                    // step 2: move the fronts; a front goes before its
                    // territory and after the fronts it overwrites
                    std::size_t step2_elements = 0;
                    for (run_data const& run : runs)
                    {
                        step2_elements += run.front;
                    }
                    if (step2_elements == 0)
                    {
                        return make_result(at(kept), end);
                    }

                    // The fronts are the nodes of a graph of jobs: a front
                    // waits for the fronts its destination overlaps (they're
                    // in the runs before it, the fronts end in order), and
                    // the levels of the graph are the longest chain of fronts
                    // that wait for each other. A job moves a chunk of a
                    // front. (About two dependencies per front.)
                    std::size_t const chunk = job_size(step2_elements);
                    hpx::execution::experimental::dependency_graph graph;
                    graph.reserve(runs.size(), 2 * runs.size());
                    std::vector<std::size_t> front_run;    // of each node
                    front_run.reserve(runs.size());
                    std::vector<std::uint32_t> overlapped;
                    for (std::size_t t = 0; t != runs.size(); ++t)
                    {
                        run_data& run = runs[t];
                        if (run.front == 0)
                        {
                            continue;
                        }
                        overlapped.clear();
                        for (std::size_t u = t; u-- != 0;)
                        {
                            run_data const& other = runs[u];
                            if (other.front == 0)
                            {
                                continue;
                            }
                            if (other.front_at + other.front <= run.dest)
                            {
                                break;
                            }
                            if (other.front_at < run.dest + run.front)
                            {
                                overlapped.push_back(other.node);
                            }
                        }
                        run.node =
                            graph.add_node(static_cast<std::uint32_t>(
                                               (run.front + chunk - 1) / chunk),
                                overlapped);
                        front_run.push_back(t);
                    }
                    graph.finish();
                    std::size_t const fronts = graph.nodes();
                    std::size_t const longest_chain = graph.levels();

                    // the job j moves the chunk j - first_job of its front
                    auto run_graph_job = [&](std::uint32_t const j) {
                        std::uint32_t const node = graph.node_of(j);
                        run_data const& run = runs[front_run[node]];
                        std::size_t const offset =
                            (j - graph.first_job(node)) * chunk;
                        run_job(job{false, run.front_at + offset,
                            (std::min) (chunk, run.front - offset),
                            run.dest + offset, 0});
                    };

                    // The fronts move one after the other if that's faster:
                    // in the time of their bytes at the rate of memory (other
                    // cores wrote them in step 1), or in parallel in that
                    // time over the cores plus, for each front of the longest
                    // chain, its time and the cost of a front waiting for
                    // another one. An executor that runs dependent jobs
                    // itself starts a job that waited for another one (the
                    // continuation cost of the executor, see
                    // get_chunking_costs); the others run the fronts in
                    // rounds, one for each front of the longest chain (the
                    // start cost). Elements that aren't trivially copyable
                    // move one after the other if they're few.
                    bool one_after_the_other = false;
                    if constexpr (std::is_trivially_copyable_v<value_type>)
                    {
                        namespace ed = hpx::execution::experimental::detail;
                        std::size_t const bytes =
                            step2_elements * sizeof(value_type);
                        std::size_t const rate =
                            (std::max) (ed::get_copy_bytes_per_ns(
                                            (std::numeric_limits<
                                                std::size_t>::max)()),
                                std::size_t(1));
                        constexpr bool runs_dependent_jobs =
                            hpx::parallel::execution::detail::
                                has_bulk_sync_execute_dependent_member<
                                    std::decay_t<decltype(exec)> const&,
                                    decltype(run_graph_job),
                                    hpx::execution::experimental::
                                        dependency_graph>;
                        auto const costs =
                            hpx::execution::experimental::get_chunking_costs(
                                exec);
                        auto task_cost = runs_dependent_jobs ?
                            costs.continuation_cost :
                            costs.start_cost;
                        if (task_cost.count() == 0)
                        {
                            task_cost = costs.core_cost.count() != 0 ?
                                costs.core_cost :
                                costs.min_chunk_time;
                        }
                        double const sequential_ns =
                            static_cast<double>(bytes) /
                            static_cast<double>(rate);
                        double const front_ns =
                            sequential_ns / static_cast<double>(fronts);
                        double const parallel_ns =
                            sequential_ns / static_cast<double>(cores) +
                            static_cast<double>(longest_chain) *
                                (static_cast<double>(task_cost.count()) +
                                    front_ns);
                        one_after_the_other = sequential_ns <= parallel_ns;
                    }
                    else
                    {
                        one_after_the_other = step2_elements <= 4 * min_job;
                    }

                    if (one_after_the_other)
                    {
                        for (run_data const& run : runs)
                        {
                            if (run.front != 0)
                            {
                                std::move(at(run.front_at),
                                    at(run.front_at + run.front), at(run.dest));
                            }
                        }
                        return make_result(at(kept), end);
                    }

                    // a front starts as soon as the fronts it overwrites have
                    // moved
                    hpx::parallel::execution::bulk_sync_execute_dependent(
                        exec, run_graph_job, graph);

                    return make_result(at(kept), end);
                };

                return util::partitioner<ExPolicy, Result, part_result>::call(
                    HPX_FORWARD(ExPolicy, policy), first, count,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                    hpx::unwrapping(HPX_MOVE(f2)));
            }
        };
        /// \endcond
    }    // namespace detail

    template <typename I, typename O>
    using unique_copy_result = util::in_out_result<I, O>;

    /////////////////////////////////////////////////////////////////////////////
    // unique_copy
    namespace detail {
        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT template <typename IterPair>
        struct unique_copy : public algorithm<unique_copy<IterPair>, IterPair>
        {
            constexpr unique_copy() noexcept
              : algorithm<unique_copy, IterPair>("unique_copy")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter, typename Pred, typename Proj>
            static constexpr unique_copy_result<InIter, OutIter> sequential(
                ExPolicy, InIter first, Sent last, OutIter dest, Pred&& pred,
                Proj&& proj)
            {
                using type = std::bool_constant<std::forward_iterator<InIter>>;

                return sequential_unique_copy<ExPolicy>(first, last, dest,
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj), type());
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2, typename Pred, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first,
                Sent last, FwdIter2 dest, Pred&& pred, Proj&& proj)
            {
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy,
                        unique_copy_result<FwdIter1, FwdIter2>>;
                using difference_type =
                    typename std::iterator_traits<FwdIter1>::difference_type;

                auto last_iter = first;
                difference_type count =
                    detail::advance_and_get_distance(last_iter, last);

                FwdIter2 output_first = dest;
                if constexpr (!hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    if (count == 0)
                        return algorithm_result::get(
                            unique_copy_result<FwdIter1, FwdIter2>{
                                HPX_MOVE(first), HPX_MOVE(dest)});

                    *dest++ = *first;

                    if (count == 1)
                    {
                        return algorithm_result::get(unique_copy_result<
                            FwdIter1, FwdIter2>{
                            // NOLINTNEXTLINE(bugprone-macro-repeated-side-effects)
                            HPX_MOVE(++first), HPX_MOVE(dest)});
                    }
                }
                else if (count != 0)
                {
                    ++dest;
                }

                // The parts of the scan are the elements after the first
                // one: a part starts with the element before its elements
                // (see the forms of sequential_unique_copy for parts). Step 1
                // counts the elements a part copies, step 3 copies them.
                std::size_t const scan_count =
                    count > 0 ? static_cast<std::size_t>(count - 1) : 0;

                std::size_t init = 0;

                using scan_partitioner_type = util::scan_partitioner<ExPolicy,
                    unique_copy_result<FwdIter1, FwdIter2>, std::size_t>;
                using policy_type = std::decay_t<ExPolicy>;

                // an iteration of step 1 has the size of the comparison of two
                // elements, step 3 only copies the selected elements
                auto const size1 =
                    // (see iteration_factors::unique, or that of the loop
                    // the parts run, see parts_iteration_factor)
                    task_size_of_parts_iteration<void,
                        iteration_factors::unique,
                        parts_iteration_factor<
                            sequential_unique_copy_t<
                                policy_kind_no_unseq_t<ExPolicy>>,
                            FwdIter1, std::decay_t<Pred>, std::decay_t<Proj>>,
                        task_size_argument_t<FwdIter1, Proj>,
                        task_size_argument_t<FwdIter1, Proj>>(pred, first);
                // Known equality predicates compare twice, any other
                // predicate is called once per element: step 1 stores
                // whether it keeps each element, step 3 copies by these
                // flags, and the first part copies straight to the output in
                // step 1 (see unique_copy_compares_twice_v).
                constexpr bool compares_twice =
                    unique_copy_compares_twice_v<Pred, Proj,
                        std::decay_t<std::invoke_result_t<Proj&,
                            std::iter_reference_t<FwdIter1>>>>;
                unique_copy_flags flags;
                if constexpr (!compares_twice)
                {
                    flags = unique_copy_flags(scan_count);
                }

                auto f1 = [first, dest, flags, pred, proj](FwdIter1 part_begin,
                              std::size_t part_size,
                              auto const&... start) mutable -> std::size_t {
                    // with a start value (a loop of a single chunk, see
                    // scan_partitioner) the part is copied to its place in
                    // step 1, which makes step 3 unnecessary
                    if constexpr (sizeof...(start) != 0)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(flags);
                        std::size_t const val(start...);
                        auto part_dest = dest;
                        std::advance(part_dest, val);
                        return val +
                            static_cast<std::size_t>(std::distance(part_dest,
                                sequential_unique_copy<policy_type>(part_begin,
                                    part_size, part_dest, pred, proj)));
                    }
                    else if constexpr (compares_twice)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(dest);
                        HPX_UNUSED(flags);
                        return sequential_unique_copy<policy_type>(
                            part_begin, part_size, pred, proj);
                    }
                    else if (part_begin == first)
                    {
                        return static_cast<std::size_t>(std::distance(dest,
                            sequential_unique_copy<policy_type>(
                                part_begin, part_size, dest, pred, proj)));
                    }
                    else
                    {
                        return flags.store(part_begin, part_size,
                            static_cast<std::size_t>(
                                std::distance(first, part_begin)),
                            pred, proj);
                    }
                };
                auto f3 = [first, dest, flags, pred = HPX_FORWARD(Pred, pred),
                              proj = HPX_FORWARD(Proj, proj)](
                              FwdIter1 part_begin, std::size_t part_size,
                              std::size_t val) mutable -> void {
                    auto part_dest = dest;
                    std::advance(part_dest, val);
                    if constexpr (compares_twice)
                    {
                        HPX_UNUSED(first);
                        HPX_UNUSED(flags);
                        sequential_unique_copy<policy_type>(
                            part_begin, part_size, part_dest, pred, proj);
                    }
                    else
                    {
                        HPX_UNUSED(pred);
                        HPX_UNUSED(proj);
                        if (part_begin != first)
                        {
                            flags.copy(part_begin, part_size,
                                static_cast<std::size_t>(
                                    std::distance(first, part_begin)),
                                part_dest);
                        }
                    }
                };

                auto f4 = [last_iter, dest](std::vector<std::size_t>&& items,
                              std::vector<hpx::future<void>>&& data) mutable
                    -> unique_copy_result<FwdIter1, FwdIter2> {
                    std::advance(dest, items.back());

                    // make sure iterators embedded in function object that is
                    // attached to futures are invalidated
                    util::detail::clear_container(data);

                    return unique_copy_result<FwdIter1, FwdIter2>{
                        HPX_MOVE(last_iter), HPX_MOVE(dest)};
                };

                if constexpr (hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    return algorithm_result::get(
                        scan_partitioner_type::call_with_initializer(
                            HPX_FORWARD(ExPolicy, policy), first, scan_count,
                            [first, output_first, count]() mutable {
                                if (count != 0)
                                {
                                    *output_first = *first;
                                }
                                return std::optional<std::size_t>(0);
                            },
                            hpx::threads::detail::with_task_size(
                                HPX_MOVE(f1), size1),
                            std::plus<std::size_t>(), HPX_MOVE(f3),
                            HPX_MOVE(f4)));
                }
                else
                {
                    return algorithm_result::get(scan_partitioner_type::call(
                        HPX_FORWARD(ExPolicy, policy), first, scan_count, init,
                        // step 1 performs first part of scan algorithm
                        hpx::threads::detail::with_task_size(
                            HPX_MOVE(f1), size1),
                        // step 2 propagates the partition results from left
                        // to right
                        std::plus<std::size_t>(),
                        // step 3 runs final accumulation on each partition
                        HPX_MOVE(f3),
                        // step 4 use this return value
                        HPX_MOVE(f4)));
                }
            }
        };
        /// \endcond
    }    // namespace detail

}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::unique
    HPX_CXX_CORE_EXPORT inline constexpr struct unique_t final
      : hpx::detail::tag_dispatch<unique_t,
            hpx::detail::tag_parallel_algorithm<unique_t>>
    {
        template <typename FwdIter,
            typename Pred = hpx::parallel::detail::equal_to>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred,
                    hpx::traits::iter_value_t<FwdIter>,
                    hpx::traits::iter_value_t<FwdIter>
                >
            )
        // clang-format on
        static FwdIter invoke_default(
            FwdIter first, FwdIter last, Pred pred = Pred())
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::unique<FwdIter>().call(
                hpx::execution::seq, first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }

        template <typename ExPolicy, typename FwdIter,
            typename Pred = hpx::parallel::detail::equal_to>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred,
                    hpx::traits::iter_value_t<FwdIter>,
                    hpx::traits::iter_value_t<FwdIter>
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, Pred pred = Pred())
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::unique<FwdIter>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }
    } unique{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::unique_copy
    HPX_CXX_CORE_EXPORT inline constexpr struct unique_copy_t final
      : hpx::detail::tag_dispatch<unique_copy_t,
            hpx::detail::tag_parallel_algorithm<unique_copy_t>>
    {
        template <typename InIter, typename OutIter,
            typename Pred = hpx::parallel::detail::equal_to>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter> &&
                hpx::traits::is_iterator_v<OutIter> &&
                hpx::is_invocable_v<Pred,
                    hpx::traits::iter_value_t<InIter>,
                    hpx::traits::iter_value_t<InIter>
                >
            )
        // clang-format on
        static OutIter invoke_default(
            InIter first, InIter last, OutIter dest, Pred pred = Pred())
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");

            using result_type = parallel::util::in_out_result<InIter, OutIter>;

            return parallel::util::get_second_element<InIter, OutIter>(
                hpx::parallel::detail::unique_copy<result_type>().call(
                    hpx::execution::seq, first, last, dest, HPX_MOVE(pred),
                    hpx::identity_v));
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
            typename Pred = hpx::parallel::detail::equal_to>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::is_invocable_v<Pred,
                    hpx::traits::iter_value_t<FwdIter1>,
                    hpx::traits::iter_value_t<FwdIter1>
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first,
            FwdIter1 last, FwdIter2 dest, Pred pred = Pred())
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");

            using result_type =
                parallel::util::in_out_result<FwdIter1, FwdIter2>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::unique_copy<result_type>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last, dest,
                    HPX_MOVE(pred), hpx::identity_v));
        }
    } unique_copy{};
}    // namespace hpx

#endif    // DOXYGEN
