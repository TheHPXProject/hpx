//  Copyright (c) 2014-2023 Hartmut Kaiser
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/transform_inclusive_scan.hpp
/// \page hpx::transform_inclusive_scan
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Assigns through each iterator \a i in [result, result + (last - first))
    /// the value of
    /// GENERALIZED_NONCOMMUTATIVE_SUM(op, conv(*first), ...,
    /// conv(*(first + (i - result)))).
    ///
    /// \note   Complexity: O(last - first) applications of each of
    ///                     \a binary_op and \a unary_op.
    ///
    /// \tparam InIter      The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    /// \tparam OutIter     The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     output iterator.
    /// \tparam BinOp       The type of \a binary_op.
    /// \tparam UnOp        The type of \a unary_op.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param binary_op    Binary \a FunctionObject that will be applied in to
    ///                     the result of \a unary_op, the results of other
    ///                     \a binary_op, and \a init if provided.
    /// \param unary_op     Unary \a FunctionObject that will be applied to each
    ///                     element of the input range. The return type must
    ///                     be acceptable as input to \a binary_op.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked without an execution policy object execute in
    /// sequential order in the calling thread.
    ///
    /// \returns  The \a transform_inclusive_scan algorithm returns a
    ///           returns \a OutIter.
    ///           The \a transform_inclusive_scan algorithm returns the output
    ///           iterator to the element in the destination range, one past
    ///           the last element copied.
    ///
    /// \note   GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aN) is defined as:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aK),
    ///           GENERALIZED_NONCOMMUTATIVE_SUM(op, aM, ..., aN))
    ///           where 1 < K+1 = M <= N.
    ///
    /// Neither \a binary_op nor \a unary_op shall invalidate iterators or
    /// sub-ranges, or modify elements in the ranges [first,last) or
    /// [result,result + (last - first)).
    ///
    /// The difference between \a inclusive_scan and \a transform_inclusive_scan is that
    /// \a transform_inclusive_scan includes the ith input element in the ith sum.
    ///
    template <typename InIter, typename OutIter, typename BinOp,
        typename UnOp>
    OutIter transform_inclusive_scan(InIter first, InIter last, OutIter dest,
        BinOp&& binary_op, UnOp&& unary_op);

    ///////////////////////////////////////////////////////////////////////////
    /// Assigns through each iterator \a i in [result, result + (last - first))
    /// the value of
    /// GENERALIZED_NONCOMMUTATIVE_SUM(op, conv(*first), ...,
    /// conv(*(first + (i - result)))). Executed according to the policy.
    ///
    /// \note   Complexity: O(last - first) applications of each of
    ///                     \a binary_op and \a unary_op.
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
    /// \tparam BinOp       The type of \a binary_op.
    /// \tparam UnOp        The type of \a unary_op.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param binary_op    Binary \a FunctionObject that will be applied in to
    ///                     the result of \a unary_op, the results of other
    ///                     \a binary_op, and \a init if provided.
    /// \param unary_op     Unary \a FunctionObject that will be applied to
    ///                     each element of the input range. The return type
    ///                     must be acceptable as input to \a binary_op.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked with an execution policy object of type \a
    /// sequenced_policy execute in sequential order in the calling thread.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked with an execution policy object of type \a
    /// parallel_policy or \a parallel_task_policy are permitted to execute
    /// in an unordered fashion in unspecified threads, and indeterminately
    /// sequenced within each thread.
    ///
    /// \returns  The \a transform_inclusive_scan algorithm returns a
    ///           \a hpx::future<FwdIter2> if
    ///           the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a FwdIter2 otherwise.
    ///           The \a transform_inclusive_scan algorithm returns the output
    ///           iterator to the element in the destination range, one past
    ///           the last element copied.
    ///
    /// \note   GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aN) is defined as:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aK),
    ///           GENERALIZED_NONCOMMUTATIVE_SUM(op, aM, ..., aN))
    ///           where 1 < K+1 = M <= N.
    ///
    /// Neither \a binary_op nor \a unary_op shall invalidate iterators or
    /// sub-ranges, or modify elements in the ranges [first,last) or
    /// [result,result + (last - first)).
    ///
    /// The difference between \a inclusive_scan and \a transform_inclusive_scan is that
    /// \a transform_inclusive_scan includes the ith input element in the ith sum.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
        typename BinOp, typename UnOp>
    typename parallel::util::detail::algorithm_result<ExPolicy,
        FwdIter2>::type
     transform_inclusive_scan(ExPolicy&& policy, FwdIter1 first,
         FwdIter1 last, FwdIter2 dest, BinOp&& binary_op, UnOp&& unary_op);

    ///////////////////////////////////////////////////////////////////////////
    /// Assigns through each iterator \a i in [result, result + (last - first))
    /// the value of
    /// GENERALIZED_NONCOMMUTATIVE_SUM(op, init, conv(*first), ...,
    /// conv(*(first + (i - result)))).
    ///
    /// \note   Complexity: O(last - first) applications of each of
    ///                     \a binary_op and \a unary_op.
    ///
    /// \tparam InIter      The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     input iterator.
    /// \tparam OutIter     The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     output iterator.
    /// \tparam BinOp       The type of \a binary_op.
    /// \tparam UnOp        The type of \a unary_op.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param binary_op    Binary \a FunctionObject that will be applied in to
    ///                     the result of \a unary_op, the results of other
    ///                     \a binary_op, and \a init if provided.
    /// \param unary_op     Unary \a FunctionObject that will be applied to
    ///                     each element of the input range. The return type
    ///                     must be acceptable as input to \a binary_op.
    /// \param init         The initial value for the generalized sum.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked without an execution policy object execute in
    /// sequential order in the calling thread.
    ///
    /// \returns  The \a transform_inclusive_scan algorithm returns a
    ///           returns \a OutIter.
    ///           The \a transform_inclusive_scan algorithm returns the output
    ///           iterator to the element in the destination range, one past
    ///           the last element copied.
    ///
    /// \note   GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aN) is defined as:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aK),
    ///           GENERALIZED_NONCOMMUTATIVE_SUM(op, aM, ..., aN))
    ///           where 1 < K+1 = M <= N.
    ///
    /// Neither \a binary_op nor \a unary_op shall invalidate iterators or
    /// sub-ranges, or modify elements in the ranges [first,last) or
    /// [result,result + (last - first)).
    ///
    /// The difference between \a inclusive_scan and \a transform_inclusive_scan is that
    /// \a transform_inclusive_scan includes the ith input element in the ith sum.
    /// If \a binary_op is not mathematically associative, the behavior of
    /// \a transform_inclusive_scan may be non-deterministic.
    ///
    template <typename InIter, typename OutIter, typename BinOp,
        typename UnOp, typename T = typename std::iterator_traits<InIter>::value_type>
    OutIter transform_inclusive_scan(InIter first, InIter last, OutIter dest,
        BinOp&& binary_op, UnOp&& unary_op, T init);

    ///////////////////////////////////////////////////////////////////////////
    /// Assigns through each iterator \a i in [result, result + (last - first))
    /// the value of
    /// GENERALIZED_NONCOMMUTATIVE_SUM(op, init, conv(*first), ...,
    /// conv(*(first + (i - result)))). Executed according to the policy.
    ///
    /// \note   Complexity: O(last - first) applications of each of
    ///                     \a binary_op and \a unary_op.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter1    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam BinOp       The type of \a binary_op.
    /// \tparam UnOp        The type of \a unary_op.
    /// \tparam T           The type of the value to be used as initial (and
    ///                     intermediate) values (deduced).
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param dest         Refers to the beginning of the destination range.
    /// \param binary_op    Binary \a FunctionObject that will be applied in to
    ///                     the result of \a unary_op, the results of other
    ///                     \a binary_op, and \a init if provided.
    /// \param unary_op     Unary \a FunctionObject that will be applied to
    ///                     each element of the input range. The return type
    ///                     must be acceptable as input to \a binary_op.
    /// \param init         The initial value for the generalized sum.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked with an execution policy object of type \a
    /// sequenced_policy execute in sequential order in the calling thread.
    ///
    /// The reduce operations in the parallel \a transform_inclusive_scan
    /// algorithm invoked with an execution policy object of type \a
    /// parallel_policy or \a parallel_task_policy are permitted to execute
    /// in an unordered fashion in unspecified threads, and indeterminately
    /// sequenced within each thread.
    ///
    /// \returns  The \a transform_inclusive_scan algorithm returns a
    ///           \a hpx::future<FwdIter2> if
    ///           the execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a FwdIter2 otherwise.
    ///           The \a transform_inclusive_scan algorithm returns the output
    ///           iterator to the element in the destination range, one past
    ///           the last element copied.
    ///
    /// \note   GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aN) is defined as:
    ///         * a1 when N is 1
    ///         * op(GENERALIZED_NONCOMMUTATIVE_SUM(op, a1, ..., aK),
    ///           GENERALIZED_NONCOMMUTATIVE_SUM(op, aM, ..., aN))
    ///           where 1 < K+1 = M <= N.
    ///
    /// Neither \a binary_op nor \a unary_op shall invalidate iterators or
    /// sub-ranges, or modify elements in the ranges [first,last) or
    /// [result,result + (last - first)).
    ///
    /// The difference between \a inclusive_scan and \a transform_inclusive_scan is that
    /// \a transform_inclusive_scan includes the ith input element in the ith sum.
    /// If \a binary_op is not mathematically associative, the behavior of
    /// \a transform_inclusive_scan may be non-deterministic.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
        typename BinOp, typename UnOp,
        typename T = typename std::iterator_traits<FwdIter1>::value_type>
    typename parallel::util::detail::algorithm_result<ExPolicy,
        FwdIter2>::type
     transform_inclusive_scan(ExPolicy&& policy, FwdIter1 first,
         FwdIter1 last, FwdIter2 dest, BinOp&& binary_op, UnOp&& unary_op,
         T init);
    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/scan.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/inclusive_scan.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/clear_container.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/scan_partitioner.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // transform_inclusive_scan
    namespace detail {
        /// \cond NOINTERNAL

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename IterPair>
        struct transform_inclusive_scan
          : public algorithm<transform_inclusive_scan<IterPair>, IterPair>
        {
            // (without an initial value, T is the operation: the scan starts with
            // the first converted element)
            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter, typename Conv, typename T, typename Op = void>
            static constexpr bool calls_with_packs = parts_call_with_packs_v<
                sequential_transform_inclusive_scan_n_t<
                    policy_kind_no_unseq_t<ExPolicy>>,
                InIter, OutIter,
                typename std::conditional_t<std::is_void_v<Op>,
                    std::invoke_result<Conv&, std::iter_reference_t<InIter>>,
                    std::type_identity<T>>::type,
                std::conditional_t<std::is_void_v<Op>, T, Op>, Conv>;

            constexpr transform_inclusive_scan() noexcept
              : algorithm<transform_inclusive_scan, IterPair>(
                    "transform_inclusive_scan")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter, typename Conv, typename T, typename Op>
            static constexpr util::in_out_result<InIter, OutIter> sequential(
                ExPolicy, InIter first, Sent last, OutIter dest, Conv&& conv,
                T&& init, Op&& op)
            {
                return sequential_transform_inclusive_scan<ExPolicy>(first,
                    last, dest, HPX_FORWARD(Conv, conv),
                    std::decay_t<T>(HPX_FORWARD(T, init)), HPX_FORWARD(Op, op));
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter, typename Conv, typename Op>
            static constexpr util::in_out_result<InIter, OutIter> sequential(
                ExPolicy&&, InIter first, Sent last, OutIter dest, Conv&& conv,
                Op&& op)
            {
                return sequential_transform_inclusive_scan<ExPolicy>(first,
                    last, dest, HPX_FORWARD(Conv, conv), HPX_FORWARD(Op, op));
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2, typename Conv, typename T, typename Op>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first,
                Sent last, FwdIter2 dest, Conv&& conv, T&& init, Op&& op)
            {
                using result_type = util::in_out_result<FwdIter1, FwdIter2>;
                using result =
                    util::detail::algorithm_result<ExPolicy, result_type>;
                using zip_iterator =
                    hpx::util::zip_iterator<FwdIter1, FwdIter2>;
                using difference_type =
                    typename std::iterator_traits<FwdIter1>::difference_type;

                if constexpr (!hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    if (first == last)
                    {
                        return result::get(std::move(result_type{first, dest}));
                    }
                }

                FwdIter1 last_iter = first;
                difference_type count =
                    detail::advance_and_get_distance(last_iter, last);

                FwdIter2 final_dest = dest;
                std::advance(final_dest, count);

                // The overall scan algorithm is performed by executing 2
                // subsequent parallel steps. The first calculates the scan
                // results for each partition and the second produces the
                // overall result

                using hpx::get;
                using hpx::threads::detail::with_task_size;

                // an iteration of step 1 has the size of the transformation
                // of an element read and written, one of step 3 that of op
                // called with the result so far and an element of dest, which
                // it updates
                auto const size1 = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<FwdIter1>>(
                    parts_iteration_cost_v<
                        sequential_transform_inclusive_scan_n_t<
                            policy_kind_no_unseq_t<ExPolicy>>,
                        FwdIter1, FwdIter2, Op, Conv>,
                    conv, detail::reads(first, count != 0),
                    detail::writes(dest));
                auto const size3 = task_size_of_iteration<ExPolicy, T const&,
                    task_size_argument_t<FwdIter2>>(
                    parts_iteration_cost_v<
                        sequential_scan_update_n_t<policy_kind_t<ExPolicy>>,
                        FwdIter2, Op>,
                    op, detail::updates(dest));

                // step 1 performs first part of scan algorithm
                auto f1 = [op, conv](zip_iterator part_begin,
                              std::size_t part_size,
                              auto const&... start) mutable -> T {
                    // with a start value (a loop of a single chunk, see
                    // scan_partitioner) the chunk is scanned from it, which
                    // makes step 3 unnecessary
                    if constexpr (sizeof...(start) != 0)
                    {
                        auto iters = part_begin.get_iterator_tuple();
                        return sequential_transform_inclusive_scan_n<ExPolicy>(
                            get<0>(iters), part_size, get<1>(iters), conv,
                            T(start...), op);
                    }
                    else
                    {
                        T part_init = HPX_INVOKE(conv, get<0>(*part_begin));
                        get<1>(*part_begin++) = part_init;

                        auto iters = part_begin.get_iterator_tuple();
                        return sequential_transform_inclusive_scan_n<ExPolicy>(
                            get<0>(iters), part_size - 1, get<1>(iters), conv,
                            part_init, op);
                    }
                };

                auto f3 = [op](zip_iterator part_begin, std::size_t part_size,
                              T val) mutable -> void {
                    FwdIter2 dst = get<1>(part_begin.get_iterator_tuple());

                    sequential_scan_update_n<ExPolicy>(dst, part_size, val, op);
                };

                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    calls_with_packs<ExPolicy, FwdIter1, Sent, FwdIter2, Conv,
                        T, Op>>;
                return util::scan_partitioner<ExPolicy, result_type, T, void,
                    handler>::call(HPX_FORWARD(ExPolicy, policy),
                    zip_iterator(first, dest), count, init,
                    // step 1 performs first part of scan algorithm
                    with_task_size(HPX_MOVE(f1), size1),
                    // step 2 propagates the partition results from left
                    // to right
                    op,
                    // step 3 runs final accumulation on each partition
                    with_task_size(HPX_MOVE(f3), size3),
                    // step 4 use this return value
                    [last_iter, final_dest](std::vector<T>&&,
                        std::vector<hpx::future<void>>&& data) -> result_type {
                        // make sure iterators embedded in function object that is
                        // attached to futures are invalidated
                        util::detail::clear_container(data);
                        return result_type{last_iter, final_dest};
                    });
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2, typename Conv, typename Op>
            static decltype(auto) parallel_scheduler_noinit(ExPolicy&& policy,
                FwdIter1 first, Sent last, FwdIter2 dest, Conv&& conv, Op&& op)
            {
                using value_type = std::decay_t<decltype(HPX_INVOKE(
                    conv, *std::declval<FwdIter1>()))>;
                using result_type = util::in_out_result<FwdIter1, FwdIter2>;
                using zip_iterator =
                    hpx::util::zip_iterator<FwdIter1, FwdIter2>;
                using difference_type =
                    typename std::iterator_traits<FwdIter1>::difference_type;

                FwdIter1 const initial_first = first;
                FwdIter2 const initial_dest = dest;
                if (first != last)
                {
                    ++first;
                    ++dest;
                }

                FwdIter1 last_iter = first;
                difference_type count =
                    detail::advance_and_get_distance(last_iter, last);
                FwdIter2 final_dest = dest;
                std::advance(final_dest, count);

                using hpx::get;
                using hpx::threads::detail::with_task_size;

                // an iteration of step 1 has the size of the transformation
                // of an element read and written, one of step 3 that of op
                // called with the result so far and an element of dest, which
                // it updates
                auto const size1 = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<FwdIter1>>(
                    parts_iteration_cost_v<
                        sequential_transform_inclusive_scan_n_t<
                            policy_kind_no_unseq_t<ExPolicy>>,
                        FwdIter1, FwdIter2, Op, Conv>,
                    conv, detail::reads(initial_first, count != 0),
                    detail::writes(initial_dest));
                auto const size3 = task_size_of_iteration<ExPolicy,
                    value_type const&, task_size_argument_t<FwdIter2>>(
                    parts_iteration_cost_v<
                        sequential_scan_update_n_t<policy_kind_t<ExPolicy>>,
                        FwdIter2, Op>,
                    op, detail::updates(initial_dest));

                auto f1 = [op, conv](zip_iterator part_begin,
                              std::size_t part_size,
                              auto const&... start) mutable -> value_type {
                    // with a start value (a loop of a single chunk, see
                    // scan_partitioner) the chunk is scanned from it, which
                    // makes step 3 unnecessary
                    if constexpr (sizeof...(start) != 0)
                    {
                        auto iters = part_begin.get_iterator_tuple();
                        return sequential_transform_inclusive_scan_n<ExPolicy>(
                            get<0>(iters), part_size, get<1>(iters), conv,
                            value_type(start...), op);
                    }
                    else
                    {
                        value_type part_init =
                            HPX_INVOKE(conv, get<0>(*part_begin));
                        get<1>(*part_begin++) = part_init;

                        auto iters = part_begin.get_iterator_tuple();
                        return sequential_transform_inclusive_scan_n<ExPolicy>(
                            get<0>(iters), part_size - 1, get<1>(iters), conv,
                            part_init, op);
                    }
                };

                auto f3 = [op](zip_iterator part_begin, std::size_t part_size,
                              value_type val) mutable -> void {
                    FwdIter2 dst = get<1>(part_begin.get_iterator_tuple());
                    sequential_scan_update_n<ExPolicy>(dst, part_size, val, op);
                };

                using handler = util::detail::handle_part_exceptions_t<ExPolicy,
                    calls_with_packs<ExPolicy, FwdIter1, Sent, FwdIter2, Conv,
                        value_type, Op>>;
                return util::scan_partitioner<ExPolicy, result_type, value_type,
                    void, handler>::
                    call_with_initializer(
                        HPX_FORWARD(ExPolicy, policy),
                        zip_iterator(first, dest),
                        static_cast<std::size_t>(count),
                        [conv, initial_first, last, initial_dest]() mutable {
                            std::optional<value_type> init;
                            if (initial_first != last)
                            {
                                init.emplace(HPX_INVOKE(conv, *initial_first));
                                *initial_dest = *init;
                            }
                            return init;
                        },
                        with_task_size(HPX_MOVE(f1), size1),
                        HPX_FORWARD(Op, op),
                        with_task_size(HPX_MOVE(f3), size3),
                        [last_iter, final_dest](std::vector<value_type>&&,
                            std::vector<hpx::future<void>>&& data)
                            -> result_type {
                            util::detail::clear_container(data);
                            return result_type{last_iter, final_dest};
                        });
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2, typename Conv, typename Op>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first,
                Sent last, FwdIter2 dest, Conv&& conv, Op&& op)
            {
                if constexpr (hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    return parallel_scheduler_noinit(
                        HPX_FORWARD(ExPolicy, policy), first, last, dest,
                        HPX_FORWARD(Conv, conv), HPX_FORWARD(Op, op));
                }
                else
                {
                    using result_type = util::in_out_result<FwdIter1, FwdIter2>;
                    using result =
                        util::detail::algorithm_result<ExPolicy, result_type>;

                    if (first == last)
                    {
                        return result::get(std::move(result_type{first, dest}));
                    }

                    // The first element is converted outside of the parts, an
                    // exception has the effect of one thrown by a part.
                    try
                    {
                        auto init = HPX_INVOKE(conv, *first);

                        *dest++ = init;
                        return parallel(HPX_FORWARD(ExPolicy, policy), ++first,
                            last, dest, HPX_FORWARD(Conv, conv), HPX_MOVE(init),
                            HPX_FORWARD(Op, op));
                    }
                    catch (...)
                    {
                        if constexpr (calls_with_packs<ExPolicy, FwdIter1, Sent,
                                          FwdIter2, Conv, Op>)
                        {
                            exception_list_termination_handler();
                        }
                        else
                        {
                            return result::get(detail::handle_exception<
                                ExPolicy,
                                result_type>::call(std::current_exception()));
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
    // CPO for hpx::transform_inclusive_scan
    HPX_CXX_CORE_EXPORT inline constexpr struct transform_inclusive_scan_t final
      : hpx::detail::tag_dispatch<transform_inclusive_scan_t,
            hpx::detail::tag_parallel_algorithm<transform_inclusive_scan_t>>
    {
        template <typename InIter, typename OutIter, typename BinOp,
            typename UnOp>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter> &&
                hpx::traits::is_iterator_v<OutIter> &&
                hpx::is_invocable_v<UnOp,
                    typename std::iterator_traits<InIter>::value_type> &&
                hpx::is_invocable_v<BinOp,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<InIter>::value_type>,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<InIter>::value_type>
                >
            )
        // clang-format on
        static OutIter invoke_default(InIter first, InIter last, OutIter dest,
            BinOp binary_op, UnOp unary_op)
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");
            static_assert(std::output_iterator<OutIter,
                              hpx::traits::iter_value_t<InIter>>,
                "Requires at least output iterator.");

            using result_type = parallel::util::in_out_result<InIter, OutIter>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::transform_inclusive_scan<result_type>()
                    .call(hpx::execution::seq, first, last, dest,
                        HPX_MOVE(unary_op), HPX_MOVE(binary_op)));
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
            typename BinOp, typename UnOp>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::is_invocable_v<UnOp,
                    typename std::iterator_traits<FwdIter1>::value_type> &&
                hpx::is_invocable_v<BinOp,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<FwdIter1>::value_type>,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<FwdIter1>::value_type>
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first,
            FwdIter1 last, FwdIter2 dest, BinOp binary_op, UnOp unary_op)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            using result_type =
                parallel::util::in_out_result<FwdIter1, FwdIter2>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::transform_inclusive_scan<result_type>()
                    .call(HPX_FORWARD(ExPolicy, policy), first, last, dest,
                        HPX_MOVE(unary_op), HPX_MOVE(binary_op)));
        }

        template <typename InIter, typename OutIter, typename BinOp,
            typename UnOp,
            typename T = typename std::iterator_traits<InIter>::value_type>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<InIter> &&
                hpx::traits::is_iterator_v<OutIter> &&
                hpx::is_invocable_v<UnOp,
                    typename std::iterator_traits<InIter>::value_type> &&
                hpx::is_invocable_v<BinOp,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<InIter>::value_type>,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<InIter>::value_type>
                >
            )
        // clang-format on
        static OutIter invoke_default(InIter first, InIter last, OutIter dest,
            BinOp binary_op, UnOp unary_op, T init)
        {
            static_assert(std::input_iterator<InIter>,
                "Requires at least input iterator.");
            static_assert(std::output_iterator<OutIter,
                              hpx::traits::iter_value_t<InIter>>,
                "Requires at least output iterator.");

            using result_type = parallel::util::in_out_result<InIter, OutIter>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::transform_inclusive_scan<result_type>()
                    .call(hpx::execution::seq, first, last, dest,
                        HPX_MOVE(unary_op), HPX_MOVE(init),
                        HPX_MOVE(binary_op)));
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
            typename BinOp, typename UnOp,
            typename T = typename std::iterator_traits<FwdIter1>::value_type>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::is_invocable_v<UnOp,
                    typename std::iterator_traits<FwdIter1>::value_type> &&
                hpx::is_invocable_v<BinOp,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<FwdIter1>::value_type>,
                    hpx::util::invoke_result_t<UnOp,
                        typename std::iterator_traits<FwdIter1>::value_type>
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first,
            FwdIter1 last, FwdIter2 dest, BinOp binary_op, UnOp unary_op,
            T init)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            using result_type =
                parallel::util::in_out_result<FwdIter1, FwdIter2>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::transform_inclusive_scan<result_type>()
                    .call(HPX_FORWARD(ExPolicy, policy), first, last, dest,
                        HPX_MOVE(unary_op), HPX_MOVE(init),
                        HPX_MOVE(binary_op)));
        }
    } transform_inclusive_scan{};
}    // namespace hpx

#endif    // DOXYGEN
