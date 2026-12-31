//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2021-2022 Chuanqiu He
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
/// \page hpx::rotate, hpx::rotate_copy
/// \headerfile hpx/algorithm.hpp
/// \file hpx/parallel/algorithms/rotate.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {
    /// Performs a left rotation on a range of elements. Specifically,
    /// \a rotate swaps the elements in the range [first, last) in such a way
    /// that the element new_first becomes the first element of the new range
    /// and new_first - 1 becomes the last element.
    ///
    /// \note   Complexity: Linear in the distance between \a first and \a last.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     forward iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param new_first    Refers to the element that should appear at the
    ///                     beginning of the rotated range.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a rotate algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \note The type of dereferenced \a FwdIter must meet the requirements
    ///       of \a MoveAssignable and \a MoveConstructible.
    ///
    /// \returns  The \a rotate algorithm returns a FwdIter.
    ///           The \a rotate algorithm returns the iterator to the new
    ///           location of the element pointed by first,equal to first +
    ///           (last - new_first).
    ///
    template <typename FwdIter>
    FwdIter rotate(FwdIter first, FwdIter new_first, FwdIter last);

    /// Performs a left rotation on a range of elements. Specifically,
    /// \a rotate swaps the elements in the range [first, last) in such a way
    /// that the element new_first becomes the first element of the new range
    /// and new_first - 1 becomes the last element. Executed according to the
    /// policy.
    ///
    /// \note   Complexity: Linear in the distance between \a first and \a last.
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
    /// \param new_first    Refers to the element that should appear at the
    ///                     beginning of the rotated range.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    ///
    /// The assignments in the parallel \a rotate algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a rotate algorithm invoked with
    /// an execution policy object of type \a parallel_policy or
    /// \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \note The type of dereferenced \a FwdIter must meet the requirements
    ///       of \a MoveAssignable and \a MoveConstructible.
    ///
    /// \returns  The \a rotate algorithm returns a \a hpx::future<FwdIter>
    ///           if the execution policy is of type
    ///           \a sequenced_task_policy or \a parallel_task_policy and
    ///           returns \a FwdIter otherwise.
    ///           The \a rotate algorithm returns the iterator equal to
    ///           first + (last - new_first).
    ///
    template <typename ExPolicy, typename FwdIter>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter> rotate(
        ExPolicy&& policy, FwdIter first, FwdIter new_first, FwdIter last);

    /// Copies the elements from the range [first, last), to another range
    /// beginning at \a dest_first in such a way, that the element
    /// \a new_first becomes the first element of the new range and
    /// \a new_first - 1 becomes the last element.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam FwdIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of
    ///                     a forward iterator.
    /// \tparam OutIter     The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of
    ///                     a output iterator.
    ///
    /// \param first        Refers to the beginning of the sequence of
    ///                     elements the algorithm will be applied to.
    /// \param new_first    Refers to the element that should appear at the
    ///                     beginning of the rotated range.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param dest_first   Refers to the begin of the destination range.
    ///
    /// The assignments in the parallel \a rotate_copy algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// \returns  The \a rotate_copy algorithm returns a output iterator,
    ///           The \a rotate_copy algorithm returns the output iterator
    ///           to the element past the last element copied.
    ///
    template <typename FwdIter, typename OutIter>
    OutIter rotate_copy(
        FwdIter first, FwdIter new_first, FwdIter last, OutIter dest_first);

    /// Copies the elements from the range [first, last), to another range
    /// beginning at \a dest_first in such a way, that the element
    /// \a new_first becomes the first element of the new range and
    /// \a new_first - 1 becomes the last element. Executed according to
    /// the policy.
    ///
    /// \note   Complexity: Performs exactly \a last - \a first assignments.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use
    ///                     (deduced). It describes the manner in which the
    ///                     execution of the algorithm may be parallelized
    ///                     and the manner in which it executes the
    ///                     assignments.
    /// \tparam FwdIter1    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of
    ///                     a forward iterator.
    /// \tparam FwdIter2    The type of the iterator representing the
    ///                     destination range (deduced).
    ///                     This iterator type must meet the requirements of
    ///                     a forward iterator.
    ///
    /// \param policy       The execution policy to use for the scheduling
    ///                     of the iterations.
    /// \param first        Refers to the beginning of the sequence of
    ///                     elements the algorithm will be applied to.
    /// \param new_first    Refers to the element that should appear at the
    ///                     beginning of the rotated range.
    /// \param last         Refers to the end of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param dest_first   Refers to the begin of the destination range.
    ///
    /// The assignments in the parallel \a rotate_copy algorithm
    /// execute in sequential order in the calling thread.
    ///
    /// The assignments in the parallel \a rotate_copy algorithm
    /// execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a rotate_copy algorithm returns a
    ///           \a hpx::future<FwdIter2>
    ///           if the execution policy is of type
    ///           \a parallel_task_policy and
    ///           returns FwdIter2
    ///           otherwise.
    ///           The \a rotate_copy algorithm returns the output iterator
    ///           to the element past the last element copied.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter2>
    rotate_copy(ExPolicy&& policy, FwdIter1 first, FwdIter1 new_first,
        FwdIter1 last, FwdIter2 dest_first);

}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/properties.hpp>
#include <hpx/parallel/algorithms/copy.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/rotate.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/for_each.hpp>
#include <hpx/parallel/algorithms/reverse.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/transfer.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // rotate
    namespace detail {

        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
            typename Sent>
        decltype(auto) rotate_helper(
            ExPolicy policy, FwdIter first, FwdIter new_first, Sent last)
        {
            std::ptrdiff_t const size_left = detail::distance(first, new_first);
            std::ptrdiff_t size_right = detail::distance(new_first, last);

            // get number of cores currently used
            std::size_t const cores = (std::max) (static_cast<std::size_t>(1),
                hpx::execution::experimental::processing_units_count(
                    policy.parameters(), policy.executor(),
                    hpx::chrono::null_duration, size_left + size_right));

            // get currently used first core
            std::size_t first_core =
                hpx::execution::experimental::get_first_core(policy);

            // calculate number of cores to be used for left and right section
            // proportional to the ratio of their sizes
            std::size_t cores_left = 1;
            if (size_right > 0)
            {
                double const partition_size_ratio =
                    static_cast<double>(size_left) /
                    static_cast<double>(size_left + size_right);

                // avoid cores_left == 0 after integer rounding, and ensure
                // cores_left leaves at least one core for the right section
                // when multiple cores are available
                std::size_t const max_cores_left =
                    cores > 1 ? cores - 1 : static_cast<std::size_t>(1);

                cores_left = (std::clamp) (static_cast<std::size_t>(
                                               partition_size_ratio *
                                               static_cast<double>(cores)),
                    static_cast<std::size_t>(1), max_cores_left);
            }

            // cores_right should be at least 1.
            std::size_t cores_right =
                cores > cores_left ? cores - cores_left : 1;

            // invoke the reverse operations on the left and right sections
            // concurrently
            auto p = policy(hpx::execution::task);

            auto rebound_left_params =
                hpx::execution::experimental::rebind_executor_parameters(
                    p.parameters(),
                    hpx::execution::experimental::num_cores(cores_left));
            auto left_policy =
                hpx::execution::experimental::create_rebound_policy(
                    hpx::experimental::prefer(hpx::execution::experimental::
                                                  with_processing_units_count,
                        p, cores_left),
                    rebound_left_params);

            auto rebound_right_params =
                hpx::execution::experimental::rebind_executor_parameters(
                    p.parameters(),
                    hpx::execution::experimental::num_cores(cores_right));
            auto right_policy =
                hpx::execution::experimental::create_rebound_policy(
                    hpx::experimental::prefer(hpx::execution::experimental::
                                                  with_processing_units_count,
                        hpx::experimental::prefer(
                            hpx::execution::experimental::with_first_core, p,
                            cores == 1 ? first_core : first_core + cores_left),
                        cores_right),
                    rebound_right_params);

            detail::reverse<FwdIter> r;

            auto&& process = [=](auto&& f1, auto&& f2) mutable {
                // propagate exceptions, if appropriate
                constexpr bool handle_futures =
                    hpx::traits::is_future_v<decltype((f1))> &&
                    hpx::traits::is_future_v<decltype((f2))>;

                if constexpr (handle_futures)
                {
                    f1.get();
                    f2.get();
                }

                r.call(p(hpx::execution::non_task), first, last);

                std::advance(first, size_right);
                return util::in_out_result<FwdIter, Sent>{first, last};
            };

            using rcall_left_t =
                decltype(r.call(left_policy, first, new_first));
            using rcall_right_t =
                decltype(r.call(right_policy, new_first, last));

            // Sanity check
            static_assert(std::is_same_v<rcall_left_t, rcall_right_t>);

            constexpr bool handle_senders =
                hpx::execution::experimental::is_sender_v<rcall_left_t>;
            constexpr bool handle_futures =
                hpx::traits::is_future_v<rcall_left_t>;
            constexpr bool handle_both = handle_senders && handle_futures;

            static_assert(handle_senders || handle_futures,
                "the reverse operation must return either a sender or a "
                "future");

            // Futures pass the concept check for senders, so if something is
            // both a future and a sender we treat it as a future.
            if constexpr (handle_futures || handle_both)
            {
                return hpx::dataflow(hpx::launch::sync, std::move(process),
                    r.call(left_policy, first, new_first),
                    r.call(right_policy, new_first, last));
            }
            else if constexpr (handle_senders && !handle_both)
            {
                return hpx::execution::experimental::then(
                    hpx::execution::experimental::when_all(
                        r.call(left_policy, first, new_first),
                        r.call(right_policy, new_first, last)),
                    std::move(process));
            }
        }

        // The number of cores the policy uses for moving count elements.
        HPX_CXX_CORE_EXPORT template <typename RandIter, typename ExPolicy>
        std::size_t rotate_cores(ExPolicy const& policy, std::size_t count)
        {
            auto const move_element =
                hpx::threads::detail::with_task_size([](std::size_t) {},
                    util::detail::element_access_size<1, RandIter, RandIter>());
            auto const duration = util::detail::get_iteration_duration(
                policy, move_element, count);
            std::size_t const elements =
                util::detail::get_iteration_elements<ExPolicy, RandIter>(
                    move_element, duration);
            std::size_t const groups = (count + elements - 1) / elements;
            if (util::detail::runs_on_one_core(policy, duration, groups))
            {
                return 1;
            }
            return (std::max) (static_cast<std::size_t>(1),
                hpx::execution::experimental::processing_units_count(
                    policy.parameters(), policy.executor(), duration, groups));
        }

        // Rotates [first, last) by moving the shorter part, of d elements, into
        // a buffer, shifting the longer part by d elements and copying the
        // buffer to the other end. The shift runs in chunks of at least d
        // elements. Each overwrites d elements of the chunk next to it, so all
        // chunks first save those of their own elements.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RandIter>
        void parallel_rotate_through_buffer(ExPolicy const& policy,
            RandIter first, RandIter new_first, RandIter last,
            std::size_t const chunks)
        {
            using value_type = std::iter_value_t<RandIter>;
            using difference_type = std::iter_difference_t<RandIter>;

            auto const left = new_first - first;
            auto const right = last - new_first;
            bool const to_front = left < right;
            difference_type const d = to_front ? left : right;
            auto const longer =
                static_cast<std::size_t>(to_front ? right : left);
            RandIter const longer_first = to_front ? new_first : first;

            auto const chunk_first = [=](std::size_t const i) {
                return longer_first +
                    static_cast<difference_type>(longer * i / chunks);
            };

            // the elements each chunk saves, and the shorter part, which is
            // what the chunk at the end would overwrite
            std::unique_ptr<value_type[]> const buffer(
                new value_type[static_cast<std::size_t>(d) * chunks]);
            auto const saved = [d, p = buffer.get()](std::size_t const i) {
                return p + static_cast<difference_type>(i) * d;
            };

            auto const for_each_chunk = [&](auto&& f) {
                using index_iterator =
                    hpx::util::counting_iterator<std::size_t>;
                detail::for_each_n<index_iterator>().call(policy,
                    index_iterator(0), chunks,
                    hpx::threads::detail::with_task_size(
                        HPX_FORWARD(decltype(f), f),
                        hpx::threads::task_size::large),
                    hpx::identity_v);
            };

            if (to_front)
            {
                // chunk i takes the first d elements of the one after it
                for_each_chunk([=](std::size_t const i) {
                    RandIter const from =
                        i + 1 == chunks ? first : chunk_first(i + 1);
                    std::copy(from, from + d, saved(i));
                });
                for_each_chunk([=](std::size_t const i) {
                    RandIter const begin = chunk_first(i);
                    RandIter const end = chunk_first(i + 1);
                    // (the first d elements go to the chunk before it)
                    RandIter const dest =
                        i == 0 ? std::copy(begin, begin + d, first) : begin;
                    std::copy(saved(i), saved(i) + d,
                        std::copy(begin + d, end, dest));
                });
            }
            else
            {
                // chunk i takes the last d elements of the one before it
                for_each_chunk([=](std::size_t const i) {
                    RandIter const end = i == 0 ? last : chunk_first(i);
                    std::copy(end - d, end, saved(i));
                });
                for_each_chunk([=](std::size_t const i) {
                    RandIter const begin = chunk_first(i);
                    RandIter const end = chunk_first(i + 1);
                    // (the last d elements go to the chunk after it)
                    RandIter const dest = i + 1 == chunks ?
                        std::copy_backward(end - d, end, last) :
                        end;
                    std::copy_backward(saved(i), saved(i) + d,
                        std::copy_backward(begin, end - d, dest));
                });
            }
        }

        // The parallel rotation for policies that run synchronously. The longer
        // part consists of a number of parts as long as the shorter one, and a
        // rest: one parallel loop moves each of them by one part, which leaves
        // the shorter part and the rest to be rotated. That moves each element
        // once if there is no rest, and at most about twice in all steps
        // together, as the reversals do. A shorter part with too few elements
        // to share between the cores goes through a buffer.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RandIter>
        void parallel_rotate(ExPolicy const& policy, RandIter first,
            RandIter new_first, RandIter last)
        {
            using value_type = std::iter_value_t<RandIter>;
            using difference_type = std::iter_difference_t<RandIter>;

            // (all positions follow from first, as for the reversals)
            new_first = first + (new_first - first);

            // the least number of elements of the shorter part for a core
            constexpr std::size_t min_elements =
                (std::max) (static_cast<std::size_t>(1),
                    static_cast<std::size_t>(1024 / sizeof(value_type)));
            // the elements in the buffer are at most this part of the longer
            // one
            constexpr std::size_t buffer_fraction = 8;

            while (first != new_first && new_first != last)
            {
                auto const left = static_cast<std::size_t>(new_first - first);
                auto const right = static_cast<std::size_t>(last - new_first);
                std::size_t const shorter = (std::min) (left, right);
                std::size_t const longer = (std::max) (left, right);

                std::size_t const cores =
                    rotate_cores<RandIter>(policy, left + right);
                std::size_t const cores_parts =
                    (std::min) (cores, shorter / min_elements);
                std::size_t const cores_buffer =
                    rotates_through_buffer_v<value_type> ?
                    (std::min) (cores, longer / (buffer_fraction * shorter)) :
                    0;

                if ((std::max) (cores_parts, cores_buffer) <= 1)
                {
                    sequential_rotate_helper(first, new_first, last);
                    return;
                }

                if constexpr (rotates_through_buffer_v<value_type>)
                {
                    if (cores_buffer > cores_parts)
                    {
                        parallel_rotate_through_buffer(
                            policy, first, new_first, last, cores_buffer);
                        return;
                    }
                }

                auto const size = static_cast<difference_type>(shorter);
                auto const moves =
                    static_cast<difference_type>(longer / shorter);
                bool const to_front = left <= right;

                // all elements of an iteration, each read and written
                hpx::threads::task_size_and_time iteration_size{
                    hpx::threads::task_size::unknown,
                    hpx::chrono::picoseconds(0)};
                if constexpr (hpx::traits::detail::builtin_operand<value_type>)
                {
                    std::size_t const footprint =
                        (longer / shorter + 1) * sizeof(value_type);
                    iteration_size = util::detail::memory_task_size(
                        2 * footprint, footprint);
                }
                util::foreach_partitioner<ExPolicy>::call(policy,
                    to_front ? first :
                               first + static_cast<difference_type>(longer),
                    shorter,
                    hpx::threads::detail::with_task_size(
                        rotate_parts_iteration<RandIter>{
                            to_front ? size : -size, moves},
                        iteration_size),
                    [](auto&& it) { return it; });

                if (to_front)
                {
                    first += moves * size;
                    new_first = first + size;
                }
                else
                {
                    last -= moves * size;
                    new_first = last - size;
                }
            }
        }

        HPX_CXX_CORE_EXPORT template <typename IterPair>
        struct rotate : algorithm<rotate<IterPair>, IterPair>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            constexpr rotate() noexcept
              : algorithm<rotate, IterPair>("rotate")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent>
            static constexpr IterPair sequential(
                ExPolicy, InIter first, InIter new_first, Sent last)
            {
                return detail::sequential_rotate(first, new_first, last);
            }

            template <typename ExPolicy, typename FwdIter, typename Sent>
            static decltype(auto) parallel(
                ExPolicy&& policy, FwdIter first, FwdIter new_first, Sent last)
            {
                // (policies that give a future or a sender keep the two
                // concurrent reversals and the third)
                if constexpr (rotates_by_moves<FwdIter> &&
                    !hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>> &&
                    !hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
                {
                    using result_type =
                        util::detail::algorithm_result<ExPolicy, IterPair>;
                    try
                    {
                        FwdIter const end = std::ranges::next(new_first, last);
                        parallel_rotate<std::decay_t<ExPolicy>>(
                            policy, first, new_first, end);
                        return result_type::get(
                            IterPair{first + (end - new_first), last});
                    }
                    catch (...)
                    {
                        return result_type::get(
                            detail::handle_exception<ExPolicy, IterPair>::call(
                                std::current_exception()));
                    }
                }
                else
                {
                    return util::detail::algorithm_result<ExPolicy,
                        IterPair>::get(rotate_helper(HPX_FORWARD(ExPolicy,
                                                         policy),
                        first, new_first, last));
                }
            }
        };
        /// \endcond
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // rotate_copy
    namespace detail {
        /// \cond NOINTERNAL

        // sequential rotate_copy
        HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
            typename OutIter>
        constexpr util::in_out_result<InIter, OutIter> sequential_rotate_copy(
            InIter first, InIter new_first, Sent last, OutIter dest_first)
        {
            util::in_out_result<InIter, OutIter> p1 =
                util::copy(new_first, last, dest_first);
            util::in_out_result<InIter, OutIter> p2 =
                util::copy(first, new_first, HPX_MOVE(p1.out));
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(p1.in), HPX_MOVE(p2.out)};
        }

        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter1,
            typename Sent, typename FwdIter2>
        decltype(auto) rotate_copy_helper(ExPolicy policy, FwdIter1 first,
            FwdIter1 new_first, Sent last, FwdIter2 dest_first)
        {
            constexpr bool has_scheduler_executor =
                hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

            using non_seq = std::false_type;
            using copy_return_type = util::in_out_result<FwdIter1, FwdIter2>;

            if constexpr (!has_scheduler_executor)
            {
                auto p = hpx::execution::parallel_task_policy()
                             .on(policy.executor())
                             .with(policy.parameters());

                hpx::future<copy_return_type> f =
                    detail::copy<copy_return_type>().call2(
                        p, non_seq(), new_first, last, dest_first);

                return f.then([p, first, new_first](
                                  hpx::future<copy_return_type>&& result)
                                  -> hpx::future<copy_return_type> {
                    copy_return_type p1 = result.get();

                    // the first copy ended at last, which is the input
                    // iterator to return
                    return detail::copy<copy_return_type>()
                        .call2(p, non_seq(), first, new_first, p1.out)
                        .then([last = HPX_MOVE(p1.in)](
                                  hpx::future<copy_return_type>&& p2) mutable
                                  -> copy_return_type {
                            return copy_return_type{
                                HPX_MOVE(last), p2.get().out};
                        });
                });
            }
            else
            {
                return detail::copy<copy_return_type>().call(
                           policy, new_first, last, dest_first) |
                    hpx::execution::experimental::let_value(
                        [policy, first, new_first](copy_return_type& result) {
                            return detail::copy<copy_return_type>().call(
                                       policy, first, new_first, result.out) |
                                hpx::execution::experimental::then(
                                    [last = result.in](copy_return_type p2) {
                                        return copy_return_type{
                                            last, HPX_MOVE(p2.out)};
                                    });
                        });
            }
        }

        HPX_CXX_CORE_EXPORT template <typename IterPair>
        struct rotate_copy : algorithm<rotate_copy<IterPair>, IterPair>
        {
            constexpr rotate_copy() noexcept
              : algorithm<rotate_copy, IterPair>("rotate_copy")
            {
            }

            template <typename ExPolicy, typename InIter, typename Sent,
                typename OutIter>
            static constexpr util::in_out_result<InIter, OutIter> sequential(
                ExPolicy, InIter first, InIter new_first, Sent last,
                OutIter dest_first)
            {
                return sequential_rotate_copy(
                    first, new_first, last, dest_first);
            }

            template <typename ExPolicy, typename FwdIter1, typename Sent,
                typename FwdIter2>
            static decltype(auto) parallel(ExPolicy&& policy, FwdIter1 first,
                FwdIter1 new_first, Sent last, FwdIter2 dest_first)
            {
                return util::detail::algorithm_result<ExPolicy, IterPair>::get(
                    rotate_copy_helper(HPX_FORWARD(ExPolicy, policy), first,
                        new_first, last, dest_first));
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::rotate
    HPX_CXX_CORE_EXPORT inline constexpr struct rotate_t final
      : hpx::detail::tag_dispatch<rotate_t,
            hpx::detail::tag_parallel_algorithm<rotate_t>>
    {
        template <typename FwdIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static FwdIter invoke_default(
            FwdIter first, FwdIter new_first, FwdIter last)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            return parallel::util::get_first_element(
                hpx::parallel::detail::rotate<
                    hpx::parallel::util::in_out_result<FwdIter, FwdIter>>()
                    .call(hpx::execution::seq, first, new_first, last));
        }

        template <typename ExPolicy, typename FwdIter>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter>
            )
        // clang-format on
        static decltype(auto) invoke_default(
            ExPolicy&& policy, FwdIter first, FwdIter new_first, FwdIter last)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");

            using is_seq = std::integral_constant<bool,
                hpx::is_sequenced_execution_policy_v<ExPolicy> ||
                    !std::bidirectional_iterator<FwdIter>>;

            return parallel::util::get_first_element(
                hpx::parallel::detail::rotate<
                    hpx::parallel::util::in_out_result<FwdIter, FwdIter>>()
                    .call2(HPX_FORWARD(ExPolicy, policy), is_seq(), first,
                        new_first, last));
        }
    } rotate{};

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::rotate_copy
    HPX_CXX_CORE_EXPORT inline constexpr struct rotate_copy_t final
      : hpx::detail::tag_dispatch<rotate_copy_t,
            hpx::detail::tag_parallel_algorithm<rotate_copy_t>>
    {
        template <typename FwdIter, typename OutIter>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter> &&
                hpx::traits::is_iterator_v<OutIter>
            )
        // clang-format on
        static OutIter invoke_default(
            FwdIter first, FwdIter new_first, FwdIter last, OutIter dest_first)
        {
            static_assert(std::forward_iterator<FwdIter>,
                "Requires at least forward iterator.");
            static_assert(std::output_iterator<OutIter,
                              hpx::traits::iter_value_t<FwdIter>>,
                "Requires at least output iterator.");

            return parallel::util::get_second_element(
                hpx::parallel::detail::rotate_copy<
                    hpx::parallel::util::in_out_result<FwdIter, OutIter>>()
                    .call(hpx::execution::seq, first, new_first, last,
                        dest_first));
        }

        template <typename ExPolicy, typename FwdIter1, typename FwdIter2>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter2>
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first,
            FwdIter1 new_first, FwdIter1 last, FwdIter2 dest_first)
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            using is_seq = std::integral_constant<bool,
                hpx::is_sequenced_execution_policy_v<ExPolicy> ||
                    !std::forward_iterator<FwdIter1>>;

            return parallel::util::get_second_element(
                hpx::parallel::detail::rotate_copy<
                    hpx::parallel::util::in_out_result<FwdIter1, FwdIter2>>()
                    .call2(HPX_FORWARD(ExPolicy, policy), is_seq(), first,
                        new_first, last, dest_first));
        }
    } rotate_copy{};
}    // namespace hpx

#endif    // DOXYGEN
