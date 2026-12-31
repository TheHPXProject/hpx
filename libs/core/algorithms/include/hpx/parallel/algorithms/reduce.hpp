//  Copyright (c) 2022 Bhumit Attarde
//  Copyright (c) 2007-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/reduce.hpp
/// \page hpx::reduce
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx {

    // clang-format off

    /// Returns GENERALIZED_SUM(f, init, *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         predicate \a f.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a reduce requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param init         The initial value for the generalized sum.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is a
    ///                     binary predicate. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     Ret fun(const Type1 &a, const Type1 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&.
    ///                     The types \a Type1 \a Ret must be
    ///                     such that an object of type \a FwdIter can be
    ///                     dereferenced and then implicitly converted to any
    ///                     of those types.
    ///
    /// The reduce operations in the parallel \a reduce algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The reduce operations in the parallel \a copy_if algorithm invoked
    /// with an execution policy object of type \a parallel_policy
    /// or \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a reduce algorithm returns a \a hpx::future<T> if the
    ///           execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a T otherwise.
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum over the elements given by the input range
    ///           [first, last).
    ///
    /// \note   GENERALIZED_SUM(op, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(op, b1, ..., bK), GENERALIZED_SUM(op, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename ExPolicy, typename FwdIter, typename F,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, T>
    reduce(ExPolicy&& policy, FwdIter first, FwdIter last, T init, F&& f);

    /// Returns GENERALIZED_SUM(+, init, *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         operator+().
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param init         The initial value for the generalized sum.
    ///
    /// The reduce operations in the parallel \a reduce algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The reduce operations in the parallel \a copy_if algorithm invoked
    /// with an execution policy object of type \a parallel_policy
    /// or \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a reduce algorithm returns a \a hpx::future<T> if the
    ///           execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a T otherwise.
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum (applying operator+()) over the elements given
    ///           by the input range [first, last).
    ///
    /// \note   GENERALIZED_SUM(+, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(+, b1, ..., bK), GENERALIZED_SUM(+, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename ExPolicy, typename FwdIter,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    util::detail::algorithm_result_t<ExPolicy, T>
    reduce(ExPolicy&& policy, FwdIter first, FwdIter last, T init);

    /// Returns GENERALIZED_SUM(+, T(), *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         operator+().
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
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
    /// The reduce operations in the parallel \a reduce algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The reduce operations in the parallel \a reduce algorithm invoked
    /// with an execution policy object of type \a parallel_policy
    /// or \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a reduce algorithm returns a \a hpx::future<T> if the
    ///           execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns T otherwise (where T is the value_type of
    ///           \a FwdIter).
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum (applying operator+()) over the elements given
    ///           by the input range [first, last).
    ///
    /// \note   The type of the initial value (and the result type) \a T is
    ///         determined from the value_type of the used \a FwdIter.
    ///
    /// \note   GENERALIZED_SUM(+, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(+, b1, ..., bK), GENERALIZED_SUM(+, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename ExPolicy, typename FwdIter>
    typename hpx::parallel::util::detail::algorithm_result<ExPolicy,
        typename std::iterator_traits<FwdIter>::value_type
    >::type
    reduce(ExPolicy&& policy, FwdIter first, FwdIter last);

    /// Returns GENERALIZED_SUM(f, init, *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         predicate \a f.
    ///
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    /// \tparam F           The type of the function/function object to use
    ///                     (deduced). Unlike its sequential form, the parallel
    ///                     overload of \a reduce requires \a F to meet the
    ///                     requirements of \a CopyConstructible.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param init         The initial value for the generalized sum.
    /// \param f            Specifies the function (or function object) which
    ///                     will be invoked for each of the elements in the
    ///                     sequence specified by [first, last). This is a
    ///                     binary predicate. The signature of this predicate
    ///                     should be equivalent to:
    ///                     \code
    ///                     Ret fun(const Type1 &a, const Type1 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const&.
    ///                     The types \a Type1 \a Ret must be
    ///                     such that an object of type \a InIter can be
    ///                     dereferenced and then implicitly converted to any
    ///                     of those types.
    ///
    /// \returns  The \a reduce algorithm returns \a T.
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum over the elements given by the input range
    ///           [first, last).
    ///
    /// \note   GENERALIZED_SUM(op, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(op, b1, ..., bK), GENERALIZED_SUM(op, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename FwdIter, typename F,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    T reduce(FwdIter first, FwdIter last, T init, F&& f);

    /// Returns GENERALIZED_SUM(+, init, *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         operator+().
    ///
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param init         The initial value for the generalized sum.
    ///
    /// \returns  The \a reduce algorithm returns a \a T.
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum (applying operator+()) over the elements given
    ///           by the input range [first, last).
    ///
    /// \note   GENERALIZED_SUM(+, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(+, b1, ..., bK), GENERALIZED_SUM(+, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename FwdIter,
        typename T = typename std::iterator_traits<FwdIter>::value_type>
    T reduce(FwdIter first, FwdIter last, T init);

    /// Returns GENERALIZED_SUM(+, T(), *first, ..., *(first + (last - first) - 1)).
    /// Executed according to the policy.
    ///
    /// \note   Complexity: O(\a last - \a first) applications of the
    ///         operator+().
    ///
    /// \tparam FwdIter     The type of the source begin and end iterators used
    ///                     (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// \returns  The \a reduce algorithm returns \a T (where T is the
    ///           value_type of \a FwdIter).
    ///           The \a reduce algorithm returns the result of the
    ///           generalized sum (applying operator+()) over the elements given
    ///           by the input range [first, last).
    ///
    /// \note   The type of the initial value (and the result type) \a T is
    ///         determined from the value_type of the used \a FwdIter.
    ///
    /// \note   GENERALIZED_SUM(+, a1, ..., aN) is defined as follows:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_SUM(+, b1, ..., bK), GENERALIZED_SUM(+, bM, ..., bN)),
    ///           where:
    ///           * b1, ..., bN may be any permutation of a1, ..., aN and
    ///           * 1 < K+1 = M <= N.
    ///
    /// The difference between \a reduce and \a accumulate is
    /// that the behavior of reduce may be non-deterministic for
    /// non-associative or non-commutative binary predicate.
    ///
    template <typename FwdIter>
    typename std::iterator_traits<FwdIter>::value_type
    reduce(FwdIter first, FwdIter last);
    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/pack_traversal.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/accumulate.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/reduce.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <ratio>
#include <type_traits>
#include <utility>
#include <variant>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // reduce
    namespace detail {

        /// \cond NOINTERNAL
        template <typename Iter>
        struct reduce_single_element
        {
            Iter it;
        };

        // The chunk function of hpx::reduce for elements that don't convert
        // to T: reduces a part starting with its first two elements, a part
        // of one element is returned as is. A named type, so that executors
        // can recognize the chunks.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
            typename FwdIterB, typename Reduce>
        struct reduce_variant_iteration
        {
            using execution_policy_type = std::decay_t<ExPolicy>;

            Reduce r_;

            std::variant<T, reduce_single_element<FwdIterB>> operator()(
                FwdIterB part_begin, std::size_t part_size)
            {
                if (part_size == 1)
                {
                    return reduce_single_element<FwdIterB>{part_begin};
                }

                T val = HPX_INVOKE(r_, *part_begin, *std::next(part_begin));
                return detail::sequential_reduce<ExPolicy>(
                    std::next(part_begin, 2), part_size - 2, HPX_MOVE(val), r_);
            }
        };

        // Whether the final fold of hpx::reduce may move the accumulated
        // value and a chunk result into the reduction: it takes them as
        // rvalues, and its result can be assigned to the accumulated value
        // (an rvalue reference after materializing it, as it may refer to
        // that value). Otherwise the fold passes them as the chunks do.
        HPX_CXX_CORE_EXPORT template <typename Reduce, typename T,
            typename Result>
        constexpr bool reduce_fold_moves() noexcept
        {
            if constexpr (std::is_invocable_v<Reduce&, T&&, Result&&>)
            {
                using type = std::invoke_result_t<Reduce&, T&&, Result&&>;
                if constexpr (std::is_rvalue_reference_v<type>)
                {
                    return std::is_constructible_v<T, type> &&
                        std::is_move_assignable_v<T>;
                }
                else
                {
                    return std::is_assignable_v<T&, type>;
                }
            }
            else
            {
                return false;
            }
        }

        HPX_CXX_CORE_EXPORT template <typename T>
        struct reduce : public algorithm<reduce<T>, T>
        {
            template <typename ExPolicy, typename Iter, typename Sent,
                typename T_, typename Reduce>
            static constexpr bool calls_with_packs = parts_call_with_packs_v<
                sequential_reduce_t<policy_kind_t<ExPolicy>>, Iter, T, Reduce>;

            constexpr reduce() noexcept
              : algorithm<reduce, T>("reduce")
            {
            }

            template <typename ExPolicy, typename InIterB, typename InIterE,
                typename T_, typename Reduce>
            static constexpr T sequential(
                ExPolicy&&, InIterB first, InIterE last, T_&& init, Reduce&& r)
            {
                return detail::sequential_reduce<ExPolicy>(first, last,
                    T(HPX_FORWARD(T_, init)), HPX_FORWARD(Reduce, r));
            }

            template <typename ExPolicy, typename FwdIterB, typename FwdIterE,
                typename T_, typename Reduce>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIterB first,
                FwdIterE last, T_&& init, Reduce&& r)
            {
                constexpr bool has_scheduler_executor =
                    hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

                if constexpr (!has_scheduler_executor)
                {
                    if (first == last)
                    {
                        return util::detail::algorithm_result<ExPolicy, T>::get(
                            HPX_FORWARD(T_, init));
                    }
                }

                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    calls_with_packs<ExPolicy, FwdIterB, FwdIterE, T_, Reduce>>;

                if constexpr (std::is_convertible_v<
                                  std::iter_reference_t<FwdIterB>, T>)
                {
                    // an iteration has the size of r called with the result
                    // so far, a variable of the loop that r may write to, and
                    // an element, which is const there
                    using reduce_type = std::decay_t<Reduce>;
                    auto f1 = hpx::threads::detail::with_task_size(
                        reduce_iteration<ExPolicy, T, reduce_type>{r, {}},
                        task_size_of_iteration<ExPolicy, T&,
                            std::remove_reference_t<
                                std::iter_reference_t<FwdIterB>> const&>(
                            parts_iteration_cost_v<
                                sequential_reduce_t<policy_kind_t<ExPolicy>>,
                                FwdIterB, T, reduce_type>,
                            r, first));

                    return util::partitioner<ExPolicy, T, T, handler>::call(
                        HPX_FORWARD(ExPolicy, policy), first,
                        detail::distance(first, last), HPX_MOVE(f1),
                        hpx::unwrapping([init = HPX_FORWARD(T_, init),
                                            r = HPX_FORWARD(Reduce, r)](
                                            auto&& results) mutable -> T {
                            // The results are this call's own: the fold
                            // moves the accumulated value and each result
                            // into the reduction, unless the reduction can't
                            // take them as rvalues (a non-const lvalue
                            // reference parameter); then it passes them as
                            // the chunks do. std::for_each, as the results
                            // are modified.
                            T acc = HPX_MOVE(init);
                            std::for_each(hpx::util::begin(results),
                                hpx::util::end(results),
                                [&acc, &r](auto& result) {
                                    using result_type = std::remove_reference_t<
                                        decltype(result)>;
                                    if constexpr (!reduce_fold_moves<Reduce, T,
                                                      result_type>())
                                    {
                                        acc = HPX_INVOKE(
                                            r, acc, std::as_const(result));
                                    }
                                    else if constexpr (
                                        std::is_rvalue_reference_v<
                                            std::invoke_result_t<Reduce&, T&&,
                                                result_type&&>>)
                                    {
                                        acc = T(HPX_INVOKE(r, HPX_MOVE(acc),
                                            HPX_MOVE(result)));
                                    }
                                    else
                                    {
                                        acc = HPX_INVOKE(
                                            r, HPX_MOVE(acc), HPX_MOVE(result));
                                    }
                                });
                            return acc;
                        }));
                }
                else
                {
                    using single_element = reduce_single_element<FwdIterB>;
                    using part_result = std::variant<T, single_element>;

                    auto f1 = hpx::threads::detail::with_task_size(
                        reduce_variant_iteration<ExPolicy, T, FwdIterB,
                            std::decay_t<Reduce>>{r},
                        task_size_of_iteration<ExPolicy, T&,
                            std::remove_reference_t<
                                std::iter_reference_t<FwdIterB>> const&>(
                            parts_iteration_cost_v<
                                sequential_reduce_t<policy_kind_t<ExPolicy>>,
                                FwdIterB, T, Reduce>,
                            r, first));

                    return util::partitioner<ExPolicy, T, part_result,
                        handler>::call(HPX_FORWARD(ExPolicy, policy), first,
                        detail::distance(first, last), HPX_MOVE(f1),
                        hpx::unwrapping([init = HPX_FORWARD(T_, init),
                                            r = HPX_FORWARD(Reduce, r)](
                                            auto&& results) mutable -> T {
                            T acc = HPX_MOVE(init);
                            auto const end = hpx::util::end(results);
                            for (auto it = hpx::util::begin(results); it != end;
                                ++it)
                            {
                                if (std::holds_alternative<T>(*it))
                                {
                                    acc = HPX_INVOKE(r, acc, std::get<T>(*it));
                                }
                                else
                                {
                                    acc = HPX_INVOKE(r, acc,
                                        *std::get<single_element>(*it).it);
                                }
                            }
                            return acc;
                        }));
                }
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::reduce
    HPX_CXX_CORE_EXPORT inline constexpr struct reduce_t final
      : hpx::detail::tag_dispatch<reduce_t,
            hpx::detail::tag_parallel_algorithm<reduce_t>>
    {
        template <typename ExPolicy, typename FwdIter, typename F,
            typename T = typename std::iterator_traits<FwdIter>::value_type>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static auto invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, T init, F f)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::reduce<T>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(init),
                HPX_MOVE(f));
        }

        template <typename ExPolicy, typename FwdIter,
            typename T = typename std::iterator_traits<FwdIter>::value_type>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static auto invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last, T init)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::reduce<T>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(init),
                std::plus<>{});
        }

        template <typename ExPolicy, typename FwdIter>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static auto invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter last)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            using value_type =
                typename std::iterator_traits<FwdIter>::value_type;

            return hpx::parallel::detail::reduce<value_type>().call(
                HPX_FORWARD(ExPolicy, policy), first, last, value_type{},
                std::plus<>{});
        }

        template <typename InIter, typename F,
            typename T = typename std::iterator_traits<InIter>::value_type>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter>
            )
        // clang-format on
        static T invoke_default(InIter first, InIter last, T init, F f)
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");

            return hpx::parallel::detail::reduce<T>().call(
                hpx::execution::seq, first, last, HPX_MOVE(init), HPX_MOVE(f));
        }

        template <typename InIter,
            typename T = typename std::iterator_traits<InIter>::value_type>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter>
            )
        // clang-format on
        static T invoke_default(InIter first, InIter last, T init)
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");

            return hpx::parallel::detail::reduce<T>().call(hpx::execution::seq,
                first, last, HPX_MOVE(init), std::plus<>{});
        }

        template <typename InIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter>
            )
        // clang-format on
        static typename std::iterator_traits<InIter>::value_type invoke_default(
            InIter first, InIter last)
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");

            using value_type =
                typename std::iterator_traits<InIter>::value_type;

            return hpx::parallel::detail::reduce<value_type>().call(
                hpx::execution::seq, first, last, value_type{}, std::plus<>());
        }
    } reduce{};
}    // namespace hpx

#endif    // DOXYGEN
