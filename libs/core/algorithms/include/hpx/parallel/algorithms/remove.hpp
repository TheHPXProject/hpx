//  Copyright (c) 2017 Taeguk Kwon
//  Copyright (c) 2021 Giannis Gonidelis
//  Copyright (c) 2017-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/remove.hpp
/// \page hpx::remove, hpx::remove_if
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {

    /////////////////////////////////////////////////////////////////////////////
    /// Removes all elements satisfying specific criteria from the range
    /// [first, last) and returns a past-the-end iterator for the new
    /// end of the range. This version removes all elements that are
    /// equal to \a value.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first applications of
    ///         the operator==().
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam T           The type of the value to remove (deduced).
    ///                     This value type must meet the requirements of
    ///                     \a CopyConstructible.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param value        Specifies the value of elements to remove.
    ///
    /// The assignments in the parallel \a remove algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \returns  The \a remove algorithm returns a \a FwdIter.
    ///           The \a remove algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename FwdIter,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    FwdIter remove(FwdIter first, FwdIter last, T const& value);

    /////////////////////////////////////////////////////////////////////////////
    /// Removes all elements satisfying specific criteria from the range
    /// [first, last) and returns a past-the-end iterator for the new
    /// end of the range. This version removes all elements that are
    /// equal to \a value. Executed according to the policy.
    ///
    /// \note   Complexity: Performs O(\a last - \a first) assignments and
    ///         swaps, exactly \a last - \a first applications of the
    ///         operator==().
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam T           The type of the value to remove (deduced).
    ///                     This value type must meet the requirements of
    ///                     \a CopyConstructible.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param value        Specifies the value of elements to remove.
    ///
    /// The assignments in the parallel \a remove algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a remove algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a remove algorithm returns a \a hpx::future<FwdIter>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or \a parallel_task_policy and
    ///           returns \a FwdIter otherwise.
    ///           The \a remove algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename ExPolicy, typename FwdIter,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter> remove(
        ExPolicy&& policy, FwdIter first, FwdIter last, T const& value);

    /// Removes all elements satisfying specific criteria from the range
    /// [first, last) and returns a past-the-end iterator for the new
    /// end of the range. This version removes all elements for which predicate
    /// \a pred returns true.
    ///
    /// \note   Complexity: Performs not more than \a last - \a first
    ///         assignments, exactly \a last - \a first applications of
    ///         the predicate \a pred.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a remove_if requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the function (or function object) which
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
    ///
    /// The assignments in the parallel \a remove_if algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \returns  The \a remove_if algorithm returns a \a FwdIter.
    ///           The \a remove_if algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename FwdIter, typename Pred>
    FwdIter remove_if(FwdIter first, FwdIter last, Pred&& pred);

    /// Removes all elements satisfying specific criteria from the range
    /// [first, last) and returns a past-the-end iterator for the new
    /// end of the range. This version removes all elements for which predicate
    /// \a pred returns true. Executed according to the policy.
    ///
    /// \note   Complexity: Performs O(\a last - \a first) assignments and
    ///         swaps, exactly \a last - \a first applications of the
    ///         predicate \a pred.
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
    ///                     overload of \a remove_if requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param pred         Specifies the function (or function object) which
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
    ///
    /// The assignments in the parallel \a remove_if algorithm invoked with
    /// an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a remove_if algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a remove_if algorithm returns a \a hpx::future<FwdIter>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or \a parallel_task_policy and
    ///           returns \a FwdIter otherwise.
    ///           The \a remove_if algorithm returns the iterator to the new end
    ///           of the range.
    ///
    template <typename ExPolicy, typename FwdIter, typename Pred>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter>
    remove_if(ExPolicy&& policy, FwdIter first, FwdIter last, Pred&& pred);

}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/find.hpp>
#include <hpx/parallel/algorithms/detail/move_runs.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/remove.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <memory>
#include <ratio>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    /////////////////////////////////////////////////////////////////////////////
    // remove_if
    namespace detail {

        /// \cond NOINTERNAL
        template <typename Iter, typename Sent, typename Pred, typename Proj>
        constexpr util::in_out_result<Iter, Iter> sequential_remove_if_result(
            Iter first, Sent last, Pred& pred, Proj& proj)
        {
            first = sequential_find_if<hpx::execution::sequenced_policy>(
                first, last, pred, proj);

            Iter end = first;
            if (end != last)
            {
                for (++end; end != last; ++end)
                {
                    if (!HPX_INVOKE(pred, HPX_INVOKE(proj, *end)))
                    {
                        *first++ = std::ranges::iter_move(end);
                    }
                }
            }
            return {first, end};
        }

        // The chunk function of hpx::remove_if: records for each element of
        // a part whether it is removed. A named type, so that executors can
        // recognize the chunks.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIter,
            typename Pred, typename Proj>
        struct remove_if_iteration
        {
            using execution_policy_type = ExPolicy;

            Pred pred_;
            Proj proj_;

            void operator()(ZipIter part_begin, std::size_t part_size) const
            {
                using hpx::get;

                // (copies, as a predicate or a projection may change when
                // called)
                auto pred = pred_;
                auto proj = proj_;
                auto const& iters = part_begin.get_iterator_tuple();
                sequential_remove_if<ExPolicy>(
                    get<0>(iters), part_size, get<1>(iters), pred, proj);
            }
        };

        // The chunk function of hpx::remove_if for random access iterators:
        // runs the sequential remove_if on a part and returns the first
        // element of the part and the end of the elements it keeps. A named
        // type, so that executors can recognize the chunks.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
            typename Pred, typename Proj>
        struct remove_if_part_iteration
        {
            using execution_policy_type = ExPolicy;

            Pred pred_;
            Proj proj_;

            std::pair<Iter, Iter> operator()(
                Iter part_begin, std::size_t part_size) const
            {
                // (copies, as a predicate or a projection may change when
                // called)
                auto pred = pred_;
                auto proj = proj_;
                Iter part_end = std::next(part_begin,
                    static_cast<std::iter_difference_t<Iter>>(part_size));
                return {part_begin,
                    sequential_remove_if<ExPolicy>(
                        part_begin, part_end, pred, proj)};
            }
        };

        HPX_CXX_CORE_EXPORT template <typename FwdIter,
            typename Result = FwdIter>
        struct remove_if : public algorithm<remove_if<FwdIter, Result>, Result>
        {
            template <typename ExPolicy, typename Iter, typename Sent,
                typename Pred, typename Proj>
            static constexpr bool calls_with_packs = parts_call_with_packs_v<
                sequential_remove_if_t<policy_kind_t<ExPolicy>>, Iter, Pred,
                Proj>;

            constexpr remove_if() noexcept
              : algorithm<remove_if, Result>("remove_if")
            {
            }

            static constexpr Result make_result(FwdIter new_end, FwdIter end)
            {
                if constexpr (std::is_same_v<Result, FwdIter>)
                    return new_end;
                else
                    return {new_end, end};
            }

            template <typename ExPolicy, typename Iter, typename Sent,
                typename Pred, typename Proj>
            static constexpr Result sequential(
                ExPolicy, Iter first, Sent last, Pred&& pred, Proj&& proj)
            {
                if constexpr (std::is_same_v<Result, Iter>)
                {
                    return sequential_remove_if<ExPolicy>(
                        first, last, pred, proj);
                }
                else if constexpr (std::is_same_v<Iter, Sent>)
                {
                    Iter new_end =
                        sequential_remove_if<ExPolicy>(first, last, pred, proj);
                    return {new_end, last};
                }
                else
                {
                    return sequential_remove_if_result(first, last, pred, proj);
                }
            }

            template <typename ExPolicy, typename Iter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, Iter first,
                Sent last, Pred&& pred, Proj&& proj)
            {
                if constexpr (movable_in_parallel<Iter>)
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

            // Random access iterators: each part moves the elements it keeps
            // to its front, then these runs of elements move together, in
            // parallel too.
            template <typename ExPolicy, typename Iter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) parallel_moves(ExPolicy&& policy, Iter first,
                Sent last, Pred&& pred, Proj&& proj)
            {
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy, Result>;
                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                Iter end = first;
                auto const distance = std::is_same_v<Result, Iter> ?
                    detail::distance(first, last) :
                    detail::advance_and_get_distance(end, last);
                auto const count = static_cast<std::size_t>(distance);

                if constexpr (!has_scheduler_executor)
                {
                    if (count == 0)
                        return algorithm_result::get(make_result(first, end));
                }

                // the first element of a part and the end of the elements it
                // keeps
                using part_result = std::pair<Iter, Iter>;

                // an iteration has the size of the predicate called with an
                // element
                auto const size = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<Iter, Proj>>(
                    parts_iteration_cost_v<
                        sequential_remove_if_t<policy_kind_t<ExPolicy>>, Iter,
                        Pred, Proj>,
                    pred, first);
                auto f1 = remove_if_part_iteration<std::decay_t<ExPolicy>, Iter,
                    std::decay_t<Pred>, std::decay_t<Proj>>{
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj)};

                auto f2 = [params = policy.parameters(),
                              exec = policy.executor(), first, end,
                              count](auto&& parts) mutable -> Result {
                    std::vector<kept_run> runs;
                    runs.reserve(std::size(parts));
                    std::transform(std::begin(parts), std::end(parts),
                        std::back_inserter(runs), [&](auto const& part) {
                            return kept_run{
                                .source = static_cast<std::size_t>(
                                    std::distance(first, part.first)),
                                .size = static_cast<std::size_t>(
                                    std::distance(part.first, part.second))};
                        });
                    return make_result(
                        move_runs_together(HPX_MOVE(exec), params, first, count,
                            HPX_MOVE(runs)),
                        end);
                };

                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    calls_with_packs<ExPolicy, Iter, Sent, Pred, Proj>>;
                return util::partitioner<ExPolicy, Result, part_result,
                    handler>::call(HPX_FORWARD(ExPolicy, policy), first, count,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                    hpx::unwrapping(HPX_MOVE(f2)));
            }

            // All other iterators: the parts record which elements are removed,
            // then the others move one after the other.
            template <typename ExPolicy, typename Iter, typename Sent,
                typename Pred, typename Proj>
            static decltype(auto) sequential_moves(ExPolicy&& policy,
                Iter first, Sent last, Pred&& pred, Proj&& proj)
            {
                using zip_iterator = hpx::util::zip_iterator<Iter, bool*>;
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy, Result>;
                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                Iter end = first;
                auto const count = std::is_same_v<Result, Iter> ?
                    detail::distance(first, last) :
                    detail::advance_and_get_distance(end, last);

                if constexpr (!has_scheduler_executor)
                {
                    if (count == 0)
                        return algorithm_result::get(make_result(first, end));
                }

                std::shared_ptr<bool[]> flags(new bool[count]);

                using hpx::get;

                // an iteration has the size of the predicate called with an
                // element
                auto const size = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<Iter, Proj>>(
                    parts_iteration_cost_v<
                        sequential_remove_if_t<policy_kind_t<ExPolicy>>, Iter,
                        Pred, Proj>,
                    pred, first);
                auto f1 = remove_if_iteration<std::decay_t<ExPolicy>,
                    zip_iterator, std::decay_t<Pred>, std::decay_t<Proj>>{
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj)};

                auto f2 = [flags, first, count, end](auto&&...) -> Result {
                    Iter new_end = sequential_remove_if<ExPolicy>(
                        first, flags.get(), static_cast<std::size_t>(count));
                    return make_result(new_end, end);
                };

                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    calls_with_packs<ExPolicy, Iter, Sent, Pred, Proj>>;
                return util::partitioner<ExPolicy, Result, void, handler>::call(
                    HPX_FORWARD(ExPolicy, policy),
                    zip_iterator(first, flags.get()), count,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                    HPX_MOVE(f2));
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::remove_if
    HPX_CXX_CORE_EXPORT inline constexpr struct remove_if_t final
      : hpx::detail::tag_dispatch<remove_if_t,
            hpx::detail::tag_parallel_algorithm<remove_if_t>>
    {
        template <typename FwdIter, typename Pred>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<FwdIter>::value_type
                >
            )
        // clang-format on
        static FwdIter invoke_default(FwdIter first, FwdIter last, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Required at least forward iterator.");

            return hpx::parallel::detail::remove_if<FwdIter>().call(
                hpx::execution::sequenced_policy{}, first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }

        template <typename ExPolicy, typename FwdIter, typename Pred>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<FwdIter>::value_type
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, Pred pred)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Required at least forward iterator.");

            return hpx::parallel::detail::remove_if<FwdIter>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(pred),
                hpx::identity_v);
        }
    } remove_if{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::remove
    HPX_CXX_CORE_EXPORT inline constexpr struct remove_t final
      : hpx::detail::tag_dispatch<remove_t,
            hpx::detail::tag_parallel_algorithm<remove_t>>
    {
        template <typename FwdIter,
            typename T = typename std::iterator_traits<FwdIter>::value_type>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static FwdIter invoke_default(
            FwdIter first, FwdIter last, T const& value)
        {
            using Type = typename std::iterator_traits<FwdIter>::value_type;

            return hpx::remove_if(hpx::execution::seq, first, last,
                [value](Type const& a) -> bool { return value == a; });
        }

        template <typename ExPolicy, typename FwdIter,
            typename T = typename std::iterator_traits<FwdIter>::value_type>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, T const& value)
        {
            // compares the elements with the value as equal_to does, which
            // gives the worker tasks a size; the value is compared as given,
            // as in the sequential overload and std::remove, not converted to
            // the type of the elements first
            return hpx::remove_if(HPX_FORWARD(ExPolicy, policy), first, last,
                hpx::parallel::detail::compare_to<T>(value));
        }
    } remove{};
}    // namespace hpx

#endif    // DOXYGEN
