//  Copyright (c) 2022 Bhumit Attarde
//  Copyright (c) 2015 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/make_heap.hpp
/// \page hpx::make_heap
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {
    // clang-format off

    /// Constructs a \a max \a heap in the range [first, last).
    /// Executed according to the policy.
    ///
    /// \note Complexity: at most (3*N) comparisons where
    ///       \a N = distance(first, last).
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution of
    ///                     the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam RndIter     The type of the source iterators used for algorithm.
    ///                     This iterator must meet the requirements for a
    ///                     random access iterator.
    /// \tparam Comp        Comparison function object (i.e. an object that
    ///                     satisfies the requirements of Compare) which returns
    ///                     true if the first argument is less than the second.
    ///                     The signature of the comparison function should be
    ///                     equivalent to the following:
    ///                     \code
    ///                     bool cmp(const Type1 &a, const Type2 &b);
    ///                     \endcode
    ///                     While the signature does not need to have const &,
    ///                     the function must not modify the objects passed to
    ///                     it and must be able to accept all values of type
    ///                     (possibly \a const) \a Type1 and \a Type2 regardless
    ///                     of value category (thus, \a Type1 & is not allowed,
    ///                     nor is \a Type1 unless for \a Type1 a move is
    ///                     equivalent to a copy. The types \a Type1 and \a Type2
    ///                     must be such that an object of type \a RandomIt can
    ///                     be dereferenced and then implicitly converted to both
    ///                     of them.
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     of that the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements of
    ///                     that the algorithm will be applied to.
    /// \param comp         Refers to the binary predicate which returns true
    ///                     if the first argument should be treated as less than
    ///                     the second. The signature of the function should be
    ///                     equivalent to
    ///                     \code
    ///                     bool comp(const Type &a, const Type &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const &, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that objects of
    ///                     types \a RndIter can be dereferenced and then
    ///                     implicitly converted to Type.
    ///
    /// The predicate operations in the parallel \a make_heap algorithm invoked
    /// with an execution policy object of type \a sequential_execution_policy
    /// executes in sequential order in the calling thread.
    ///
    /// The comparison operations in the parallel \a make_heap algorithm invoked
    /// with an execution policy object of type \a parallel_execution_policy
    /// or \a parallel_task_execution_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a make_heap algorithm returns a \a hpx::future<void>
    ///           if the execution policy is of type \a task_execution_policy
    ///           and returns \a void otherwise.
    ///
    template <typename ExPolicy, typename RndIter, typename Comp>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy> make_heap(
        ExPolicy&& policy, RndIter first, RndIter last, Comp&& comp);

    /// Constructs a \a max \a heap in the range [first, last). Uses the
    /// operator \a < for comparisons. Executed according to the policy.
    ///
    /// \note Complexity: at most (3*N) comparisons where
    ///       \a N = distance(first, last).
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution of
    ///                     the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam RndIter     The type of the source iterators used for algorithm.
    ///                     This iterator must meet the requirements for a
    ///                     random access iterator.
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     of that the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements of
    ///                     that the algorithm will be applied to.
    ///
    /// The predicate operations in the parallel \a make_heap algorithm invoked
    /// with an execution policy object of type \a sequential_execution_policy
    /// executes in sequential order in the calling thread.
    ///
    /// The comparison operations in the parallel \a make_heap algorithm invoked
    /// with an execution policy object of type \a parallel_execution_policy
    /// or \a parallel_task_execution_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a make_heap algorithm returns a \a hpx::future<void>
    ///           if the execution policy is of type \a task_execution_policy
    ///           and returns \a void otherwise.
    ///
    template <typename ExPolicy, typename RndIter>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy>
    make_heap(ExPolicy&& policy, RndIter first, RndIter last);

    /// Constructs a \a max \a heap in the range [first, last).
    ///
    /// \note Complexity: at most (3*N) comparisons where
    ///       \a N = distance(first, last).
    ///
    /// \tparam RndIter     The type of the source iterators used for algorithm.
    ///                     This iterator must meet the requirements for a
    ///                     random access iterator.
    /// \tparam Comp        Comparison function object (i.e. an object that
    ///                     satisfies the requirements of Compare) which returns
    ///                     true if the first argument is less than the second.
    ///                     The signature of the comparison function should be
    ///                     equivalent to the following:
    ///                     \code
    ///                     bool cmp(const Type1 &a, const Type2 &b);
    ///                     \endcode
    ///                     While the signature does not need to have const &,
    ///                     the function must not modify the objects passed to
    ///                     it and must be able to accept all values of type
    ///                     (possibly \a const) \a Type1 and \a Type2 regardless
    ///                     of value category (thus, \a Type1 & is not allowed,
    ///                     nor is \a Type1 unless for \a Type1 a move is
    ///                     equivalent to a copy. The types \a Type1 and \a Type2
    ///                     must be such that an object of type \a RandomIt can
    ///                     be dereferenced and then implicitly converted to both
    ///                     of them.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     of that the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements of
    ///                     that the algorithm will be applied to.
    /// \param comp         Refers to the binary predicate which returns true
    ///                     if the first argument should be treated as less than
    ///                     the second. The signature of the function should be
    ///                     equivalent to
    ///                     \code
    ///                     bool comp(const Type &a, const Type &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const &, but
    ///                     the function must not modify the objects passed to
    ///                     it. The type \a Type must be such that objects of
    ///                     types \a RndIter can be dereferenced and then
    ///                     implicitly converted to Type.
    ///
    /// \returns  The \a make_heap algorithm returns a \a void.
    ///
    template <typename RndIter, typename Comp>
    void make_heap(RndIter first, RndIter last, Comp&& comp);

    /// Constructs a \a max \a heap in the range [first, last).
    ///
    /// \note Complexity: at most (3*N) comparisons where
    ///       \a N = distance(first, last).
    ///
    /// \tparam RndIter     The type of the source iterators used for algorithm.
    ///                     This iterator must meet the requirements for a
    ///                     random access iterator.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     of that the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements of
    ///                     that the algorithm will be applied to.
    ///
    /// \returns  The \a make_heap algorithm returns a \a void.
    ///
    template <typename RndIter>
    void make_heap(RndIter first, RndIter last);
    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/contracts.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/for_each.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/handle_local_exceptions.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    //////////////////////////////////////////////////////////////////////
    // make_heap
    namespace detail {

        // Perform bottom up heap construction given a range of elements.
        // sift_down_range will take a range from [start,start-count) and
        // apply sift_down to each element in the range
        HPX_CXX_CORE_EXPORT template <typename RndIter, typename Comp,
            typename Proj>
        constexpr void sift_down(RndIter first, Comp&& comp, Proj&& proj,
            typename std::iterator_traits<RndIter>::difference_type len,
            RndIter start)
        {
            typename std::iterator_traits<RndIter>::difference_type child =
                start - first;

            if (len < 2 || (len - 2) / 2 < child)
                return;

            child = 2 * child + 1;
            RndIter child_i = first + child;

            if (child + 1 < len &&
                HPX_INVOKE(comp, HPX_INVOKE(proj, *child_i),
                    HPX_INVOKE(proj, *(child_i + 1))))
            {
                ++child_i;
                ++child;
            }

            if (HPX_INVOKE(
                    comp, HPX_INVOKE(proj, *child_i), HPX_INVOKE(proj, *start)))
            {
                return;
            }

            typename std::iterator_traits<RndIter>::value_type top =
                std::ranges::iter_move(start);
            do
            {
                *start = std::ranges::iter_move(child_i);
                start = child_i;

                if ((len - 2) / 2 < child)
                    break;

                child = 2 * child + 1;
                child_i = first + child;

                if (child + 1 < len &&
                    HPX_INVOKE(comp, HPX_INVOKE(proj, *child_i),
                        HPX_INVOKE(proj, *(child_i + 1))))
                {
                    ++child_i;
                    ++child;
                }

            } while (!HPX_INVOKE(
                comp, HPX_INVOKE(proj, *child_i), HPX_INVOKE(proj, top)));

            *start = HPX_MOVE(top);
        }

        HPX_CXX_CORE_EXPORT template <typename RndIter, typename Comp,
            typename Proj>
        constexpr void sift_down_range(RndIter first, Comp&& comp, Proj&& proj,
            typename std::iterator_traits<RndIter>::difference_type len,
            RndIter start, std::size_t count)
        {
            for (std::size_t i = 0; i != count; ++i)
            {
                sift_down(first, comp, proj, len, start - i);
            }
        }

        HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent,
            typename Comp, typename Proj>
        constexpr Iter sequential_make_heap(
            Iter first, Sent last, Comp&& comp, Proj&& proj)
        {
            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;

            Iter end = first;
            difference_type n = detail::advance_and_get_distance(end, last);
            if (n > 1)
            {
                for (difference_type start = (n - 2) / 2; start >= 0; --start)
                {
                    sift_down(first, comp, proj, n, first + start);
                }
            }
            return end;
        }

        // The parallel make_heap works on bands of levels of the heap, from the
        // bottom to the top. The nodes of a band are the disjoint subtrees
        // below the nodes of its first level, the roots: a core takes whole
        // subtrees, which need no synchronization inside of the band.
        HPX_CXX_CORE_EXPORT struct heap_band
        {
            std::size_t first_root = 0;
            std::size_t roots = 0;
            std::size_t height = 0;    // the number of levels

            // the nodes of a full subtree
            [[nodiscard]] constexpr std::size_t subtree_nodes() const noexcept
            {
                return (std::size_t(1) << height) - 1;
            }
        };

        // The lowest band of the nodes [0, end), of at least the given number
        // of levels if there are that many. It has at most 1024 subtrees,
        // which are enough to give each core several of them and leave few
        // nodes to the bands above.
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr heap_band lowest_heap_band(
            std::size_t const end, std::size_t const min_height) noexcept
        {
            constexpr std::size_t max_depth = 10;

            auto const levels = static_cast<std::size_t>(std::bit_width(end));
            std::size_t const depth = (std::min) (max_depth,
                levels - (std::min) (levels, min_height));
            std::size_t const first_root = (std::size_t(1) << depth) - 1;
            return {first_root, (std::min) (first_root + 1, end - first_root),
                levels - depth};
        }

        // The number of levels the subtrees of a band have at least, for nodes
        // of the given size: starting a band costs as much as many short sift
        // operations, but the fewer nodes a subtree has the more of them can be
        // handled at the same time.
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr std::size_t
        min_heap_band_height(
            hpx::threads::task_size_and_time const& size) noexcept
        {
            if (size.time.count() <= 0)
            {
                return 5;
            }
            constexpr hpx::chrono::picoseconds subtree_time =
                std::chrono::microseconds(5);
            return (std::clamp) (static_cast<std::size_t>(
                                     std::bit_width(static_cast<std::uint64_t>(
                                         subtree_time / size.time))),
                std::size_t(1), std::size_t(9));
        }

        // The chunk function of hpx::make_heap: makes heaps of the subtrees of
        // a band. An iteration is a node, a chunk consists of whole subtrees. A
        // named type, so that executors can recognize the chunks.
        HPX_CXX_CORE_EXPORT template <typename RndIter, typename Comp,
            typename Proj>
        struct make_heap_iteration
        {
            RndIter first;
            typename std::iterator_traits<RndIter>::difference_type len;
            heap_band band;
            HPX_NO_UNIQUE_ADDRESS Comp comp;
            HPX_NO_UNIQUE_ADDRESS Proj proj;

            void make_subtree(std::size_t const root)
            {
                // the nodes that have children
                auto const inner = static_cast<std::size_t>(len) / 2;
                for (std::size_t level = band.height; level != 0; --level)
                {
                    std::size_t const begin = ((root + 1) << (level - 1)) - 1;
                    std::size_t const end =
                        (std::min) (((root + 2) << (level - 1)) - 1, inner);
                    if (begin < end)
                    {
                        sift_down_range(first, comp, proj, len,
                            first + (end - 1), end - begin);
                    }
                }
            }

            void operator()(hpx::util::counting_iterator<std::size_t> const it,
                std::size_t const count, std::size_t = 0)
            {
                std::size_t const nodes = band.subtree_nodes();
                hpx::util::counting_iterator<std::size_t> const root(
                    band.first_root + *it / nodes);
                std::for_each(root, detail::next(root, count / nodes),
                    [this](std::size_t const i) { make_subtree(i); });
            }
        };

        //////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Iter>
        struct make_heap : public algorithm<make_heap<Iter>, Iter>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            constexpr make_heap() noexcept
              : algorithm<make_heap, Iter>("make_heap")
            {
            }

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static constexpr RndIter sequential(
                ExPolicy, RndIter first, Sent last, Comp&& comp, Proj&& proj)
            {
                return sequential_make_heap(first, last,
                    HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
            }

            // Runs the bands one after the other, for policies that aren't
            // asynchronous.
            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static RndIter make_heap_bands(ExPolicy&& policy, RndIter first,
                Sent last, Comp&& comp, Proj&& proj)
            {
                using index_iterator =
                    hpx::util::counting_iterator<std::size_t>;

                RndIter end = first;
                auto const n = detail::advance_and_get_distance(end, last);

                // an iteration has the size of the comparison of a node with
                // its children, it reads the node and writes it back
                auto const size = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<RndIter, Proj>,
                    task_size_argument_t<RndIter, Proj>>(
                    iteration_factors::make_heap, comp, detail::updates(first));
                std::size_t const min_height = min_heap_band_height(size);

                make_heap_iteration<RndIter, std::decay_t<Comp>,
                    std::decay_t<Proj>>
                    f{first, n, {}, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj)};

                std::size_t nodes = static_cast<std::size_t>(n) / 2;
                while (nodes != 0)
                {
                    f.band = lowest_heap_band(nodes, min_height);
                    if (f.band.roots == 1)
                    {
                        f.make_subtree(f.band.first_root);
                    }
                    else
                    {
                        std::size_t const stride = f.band.subtree_nodes();
                        util::partitioner<ExPolicy, void,
                            void>::call_with_index(policy,
                            index_iterator(std::size_t(0)),
                            f.band.roots * stride, stride,
                            hpx::threads::detail::with_task_size(f, size),
                            [](auto&&...) {});
                    }
                    nodes = f.band.first_root;
                }
                return end;
            }

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static util::detail::algorithm_result_t<ExPolicy, RndIter>
            make_heap_thread(ExPolicy&& policy, RndIter first, Sent last,
                Comp&& comp, Proj&& proj)
            {
                using result =
                    util::detail::algorithm_result<ExPolicy, RndIter>;
                try
                {
                    return result::get(make_heap_bands(
                        hpx::execution::experimental::to_non_task(policy),
                        first, last, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj)));
                }
                catch (...)
                {
                    return result::get(
                        detail::handle_exception<ExPolicy, RndIter>::call(
                            std::current_exception()));
                }
            }

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static auto make_heap_sender_impl(ExPolicy&& policy, RndIter first,
                Sent last, Comp&& comp, Proj&& proj)
            {
                namespace ex = hpx::execution::experimental;
                using index_iterator =
                    hpx::util::counting_iterator<std::size_t>;

                RndIter end = first;
                auto const n = detail::advance_and_get_distance(end, last);
                make_heap_iteration<RndIter, std::decay_t<Comp>,
                    std::decay_t<Proj>>
                    f{first, n, {}, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj)};

                // The number of bands is only known at runtime. Type erasure
                // lets us chain their nested sender types without blocking
                // between bands.
                ex::unique_any_sender<> bands(ex::just());
                std::size_t nodes = static_cast<std::size_t>(n) / 2;
                while (nodes != 0)
                {
                    f.band = lowest_heap_band(nodes, min_heap_band_height({}));
                    bands = ex::unique_any_sender<>(
                        ex::let_value(HPX_MOVE(bands), [policy, f]() mutable {
                            heap_band const band = f.band;
                            for_each_n<index_iterator> for_each;
                            auto work = for_each.call(
                                policy, index_iterator(band.first_root),
                                band.roots,
                                [f = HPX_MOVE(f)](std::size_t const i) mutable {
                                    f.make_subtree(i);
                                },
                                hpx::identity_v);
                            return HPX_MOVE(work) |
                                ex::then([](index_iterator) {});
                        }));
                    nodes = f.band.first_root;
                }
                return HPX_MOVE(bands) | ex::then([end]() { return end; });
            }

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            struct make_heap_sender_factory
            {
                std::decay_t<ExPolicy> policy;
                RndIter first;
                Sent last;
                std::decay_t<Comp> comp;
                std::decay_t<Proj> proj;

                auto operator()()
                {
                    using sender_type =
                        decltype(make_heap_sender_impl(HPX_MOVE(policy), first,
                            last, HPX_MOVE(comp), HPX_MOVE(proj)));

                    return hpx::detail::try_catch_exception_ptr(
                        [&]() -> sender_type {
                            return make_heap_sender_impl(HPX_MOVE(policy),
                                first, last, HPX_MOVE(comp), HPX_MOVE(proj));
                        },
                        [](std::exception_ptr error) -> sender_type {
                            util::detail::handle_local_exceptions<
                                ExPolicy>::call(error);
                            HPX_UNREACHABLE;
                        });
                }
            };

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static auto make_heap_sender(ExPolicy&& policy, RndIter first,
                Sent last, Comp&& comp, Proj&& proj)
            {
                namespace ex = hpx::execution::experimental;
                auto sched = policy.executor().sched();
                auto task_policy = ex::to_task(HPX_FORWARD(ExPolicy, policy));
                using task_policy_type = decltype(task_policy);
                auto result = ex::let_value(ex::schedule(sched),
                    make_heap_sender_factory<task_policy_type, RndIter, Sent,
                        Comp, Proj>{HPX_MOVE(task_policy), first, last,
                        HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj)});

                return result;
            }

            template <typename ExPolicy, typename RndIter, typename Sent,
                typename Comp, typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, RndIter first,
                Sent last, Comp&& comp, Proj&& proj)
            {
                if constexpr (hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    return make_heap_sender(HPX_FORWARD(ExPolicy, policy),
                        first, last, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj));
                }
                else
                {
                    return make_heap_thread(HPX_FORWARD(ExPolicy, policy),
                        first, last, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj));
                }
            }

            template <typename RndIter, typename Sent, typename Comp,
                typename Proj>
            static typename util::detail::algorithm_result<
                hpx::execution::parallel_task_policy, RndIter>::type
            parallel(hpx::execution::parallel_task_policy policy, RndIter first,
                Sent last, Comp&& comp, Proj&& proj)
            {
                return execution::async_execute(policy.executor(),
                    [=, comp = HPX_FORWARD(Comp, comp),
                        proj = HPX_FORWARD(Proj, proj)]() mutable {
                        return make_heap_thread(policy, first, last,
                            HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
                    });
            }
        };
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::make_heap
    HPX_CXX_CORE_EXPORT inline constexpr struct make_heap_t final
      : hpx::detail::tag_dispatch<make_heap_t,
            hpx::detail::tag_parallel_algorithm<make_heap_t>>
    {
        template <typename ExPolicy, typename RndIter, typename Comp>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<RndIter> &&
                hpx::is_invocable_v<Comp,
                    typename std::iterator_traits<RndIter>::value_type,
                    typename std::iterator_traits<RndIter>::value_type
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, RndIter first,
            RndIter last, Comp comp) HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RndIter>,
                "Requires random access iterator.");

            return hpx::parallel::util::detail::algorithm_result<ExPolicy>::get(
                hpx::parallel::detail::make_heap<RndIter>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
                    hpx::identity_v));
        }

        template <typename ExPolicy, typename RndIter>
        // clang-format off
        requires (
            hpx::is_execution_policy_v<ExPolicy> &&
            hpx::traits::is_iterator_v<RndIter>
        )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, RndIter first,
            RndIter last) HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RndIter>,
                "Requires random access iterator.");

            using value_type =
                typename std::iterator_traits<RndIter>::value_type;

            return hpx::parallel::util::detail::algorithm_result<ExPolicy>::get(
                hpx::parallel::detail::make_heap<RndIter>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last,
                    std::less<value_type>(), hpx::identity_v));
        }

        template <typename RndIter, typename Comp>
        // clang-format off
        requires (
            hpx::traits::is_iterator_v<RndIter> &&
            hpx::is_invocable_v<Comp,
                hpx::traits::iter_value_t<RndIter>,
                hpx::traits::iter_value_t<RndIter>
            >
        )
        // clang-format on
        static void invoke_default(RndIter first, RndIter last, Comp comp)
            HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RndIter>,
                "Requires random access iterator.");

            hpx::parallel::detail::make_heap<RndIter>().call(
                hpx::execution::seq, first, last, HPX_MOVE(comp),
                hpx::identity_v);
        }

        template <typename RndIter>
            requires(hpx::traits::is_iterator_v<RndIter>)
        static void invoke_default(RndIter first, RndIter last)
            HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RndIter>,
                "Requires random access iterator.");

            using value_type =
                typename std::iterator_traits<RndIter>::value_type;

            hpx::parallel::detail::make_heap<RndIter>().call(
                hpx::execution::seq, first, last, std::less<value_type>(),
                hpx::identity_v);
        }
    } make_heap{};
}    // namespace hpx

#endif    // DOXYGEN
