//  Copyright (c) 2015 John Biddiscombe
//  Copyright (c) 2015-2024 Hartmut Kaiser
//  Copyright (c) 2015-2019 Francisco Jose Tapia
//  Copyright (c) 2018 Taeguk Kwon
//  Copyright (c) 2021 Akhil J Nair
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::sort
/// \headerfile hpx/algorithm.hpp

// Implementation: in-place parallel sample sort (IPS^4o) and, for arithmetic
// keys with std::less or std::greater, in-place parallel radix sort (IPS^2Ra)
// (Axtmann et al., ACM TOPC 2022); the sequential parts use a branchless block
// quicksort (pdqsort, Edelkamp & Weiss, ACM JEA 2019; Peters,
// arXiv:2106.05123) with vectorized sorting networks for short ranges.

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx {
    // clang-format off

    ///////////////////////////////////////////////////////////////////////////
    /// Sorts the elements in the range [first, last) in ascending order. The
    /// order of equal elements is not guaranteed to be preserved. The function
    /// uses the given comparison function object comp (defaults to using
    /// operator<()).
    ///
    /// \note   Complexity: O(N log(N)), where N = std::distance(first, last)
    ///                     comparisons.
    ///
    /// A sequence is sorted with respect to a comparator \a comp and a
    /// projection \a proj if for every iterator i pointing to the sequence and
    /// every non-negative integer n such that i + n is a valid iterator
    /// pointing to an element of the sequence, and
    /// INVOKE(comp, INVOKE(proj, *(i + n)), INVOKE(proj, *i)) == false.
    ///
    /// \tparam RandomIt    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     random access iterator.
    /// \tparam Comp        The type of the function/function object to use
    ///                     (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to
    ///                     \a hpx::identity.
    ///
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param comp         comp is a callable object. The return value of the
    ///                     INVOKE operation applied to an object of type \a Comp,
    ///                     when contextually converted to bool, yields true if
    ///                     the first argument of the call is less than the
    ///                     second, and false otherwise. It is assumed that comp
    ///                     will not apply any non-constant function through the
    ///                     dereferenced iterator.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each pair of elements as a
    ///                     projection operation before the actual predicate
    ///                     \a comp is invoked.
    ///
    /// \pre \a first must not follow \a last in the same range.
    ///
    /// \a comp has to induce a strict weak ordering on the values.
    ///
    /// The assignments in the parallel \a sort algorithm invoked without
    /// an execution policy object execute in sequential order in the
    /// calling thread.
    ///
    /// \returns  The \a sort algorithm returns \a void.
    ///
    template <typename RandomIt,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
    void sort(RandomIt first, RandomIt last, Comp&& comp, Proj&& proj = Proj());

    ///////////////////////////////////////////////////////////////////////////
    /// Sorts the elements in the range [first, last) in ascending order. The
    /// order of equal elements is not guaranteed to be preserved. The function
    /// uses the given comparison function object comp (defaults to using
    /// operator<()). Executed according to the policy.
    ///
    /// \note   Complexity: O(N log(N)), where N = std::distance(first, last)
    ///                     comparisons.
    ///
    /// A sequence is sorted with respect to a comparator \a comp and a
    /// projection \a proj if for every iterator i pointing to the sequence and
    /// every non-negative integer n such that i + n is a valid iterator
    /// pointing to an element of the sequence, and
    /// INVOKE(comp, INVOKE(proj, *(i + n)), INVOKE(proj, *i)) == false.
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it applies user-provided function objects.
    /// \tparam RandomIt    The type of the source iterators used (deduced).
    ///                     This iterator type must meet the requirements of a
    ///                     random access iterator.
    /// \tparam Comp        The type of the function/function object to use
    ///                     (deduced).
    /// \tparam Proj        The type of an optional projection function. This
    ///                     defaults to
    ///                     \a hpx::identity.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first        Refers to the beginning of the sequence of elements
    ///                     the algorithm will be applied to.
    /// \param last         Refers to the end of the sequence of elements the
    ///                     algorithm will be applied to.
    /// \param comp         comp is a callable object. The return value of the
    ///                     INVOKE operation applied to an object of type \a Comp,
    ///                     when contextually converted to bool, yields true if
    ///                     the first argument of the call is less than the
    ///                     second, and false otherwise. It is assumed that comp
    ///                     will not apply any non-constant function through the
    ///                     dereferenced iterator.
    /// \param proj         Specifies the function (or function object) which
    ///                     will be invoked for each pair of elements as a
    ///                     projection operation before the actual predicate
    ///                     \a comp is invoked.
    ///
    /// \pre \a first must not follow \a last in the same range.
    ///
    /// \a comp has to induce a strict weak ordering on the values.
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
    /// \returns  The \a sort algorithm returns a
    ///           \a hpx::future<void> if the execution policy is of
    ///           type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and returns \a void
    ///           otherwise.
    ///
    template <typename ExPolicy, typename RandomIt,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy>
    sort(ExPolicy&& policy, RandomIt first, RandomIt last, Comp&& comp,
        Proj&& proj);

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/assert.hpp>
#include <hpx/contracts.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/ips_distribution.hpp>
#include <hpx/parallel/algorithms/detail/is_sorted.hpp>
#include <hpx/parallel/algorithms/detail/pdq_block_sort.hpp>
#include <hpx/parallel/algorithms/detail/pivot.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/radix_sort_engine.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/compare_projected.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>
#include <hpx/parallel/util/detail/handle_remote_exceptions.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <bit>
#include <exception>
#include <iterator>
#include <list>
#include <memory>
#include <ratio>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // sort
    namespace detail {

        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT inline constexpr std::size_t sort_limit_per_task =
            65536ul;

        // \brief this function is the work assigned to each thread in the
        //        parallel process
        // The policy is taken by value: some executors call the function of a
        // task with copies of its arguments, others with the arguments as they
        // were passed.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RandomIt,
            typename Comp>
        hpx::future<RandomIt> sort_thread(ExPolicy policy, RandomIt first,
            RandomIt last, Comp comp, std::size_t chunk_size)
        {
            std::ptrdiff_t const N = last - first;
            if (static_cast<std::size_t>(N) <= chunk_size)
            {
                return execution::async_execute(policy.executor(),
                    [first, last, comp = HPX_MOVE(comp)]() -> RandomIt {
                        std::sort(first, last, comp);
                        return last;
                    });
            }

            // check if sorted
            if (detail::is_sorted_sequential(first, last, comp))
            {
                return hpx::make_ready_future(last);
            }

            // pivot selections
            pivot9(first, last, comp);

            // the pivot stays at first until the partition is done, so it is
            // referred to instead of copied (which allows move-only types),
            // and not as const: a projection may take a non-const reference
            auto&& val = *first;
            RandomIt c_first = first + 1, c_last = last - 1;

            while (c_first < last && comp(*c_first, val))
            {
                ++c_first;
            }
            while (c_last > first && comp(val, *c_last))
            {
                --c_last;
            }
            while (c_first < c_last)
            {
                std::ranges::iter_swap(c_first, c_last);
                ++c_first;
                --c_last;
                while (c_first < last && comp(*c_first, val))
                {
                    ++c_first;
                }
                while (c_last > first && comp(val, *c_last))
                {
                    --c_last;
                }
            }

            std::ranges::iter_swap(first, c_last);

            // spawn tasks for each sub section
            hpx::future<RandomIt> left = execution::async_execute(
                policy.executor(), &sort_thread<ExPolicy, RandomIt, Comp>,
                policy, first, c_last, comp, chunk_size);

            hpx::future<RandomIt> right = execution::async_execute(
                policy.executor(), &sort_thread<ExPolicy, RandomIt, Comp>,
                policy, c_first, last, comp, chunk_size);

            return hpx::dataflow(
                policy.executor(),
                [last](hpx::future<RandomIt>&& leftf,
                    hpx::future<RandomIt>&& rightf) -> RandomIt {
                    if (leftf.has_exception() || rightf.has_exception())
                    {
                        // Recursive children may already hold exception_lists.
                        // Flatten them before reporting the combined errors.
                        std::list<std::exception_ptr> errors;
                        if (leftf.has_exception())
                        {
                            util::detail::handle_remote_exceptions<
                                ExPolicy>::call(leftf.get_exception_ptr(),
                                errors);
                        }
                        if (rightf.has_exception())
                        {
                            util::detail::handle_remote_exceptions<
                                ExPolicy>::call(rightf.get_exception_ptr(),
                                errors);
                        }

                        throw exception_list(HPX_MOVE(errors));
                    }
                    return last;
                },
                HPX_MOVE(left), HPX_MOVE(right));
        }

        // policy : execution policy
        // [in] first   iterator to the first element to sort
        // [in] last    iterator to the next element after the last
        // [in] comp    object for to Comp
        // [in] element_time  the run time of sorting one element on one core
        //              (see sort_tuning::element_sort_time), from which the
        //              executor chooses the cores and the chunk size; empty
        //              if it isn't known
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RandomIt,
            typename Comp>
        hpx::future<RandomIt> parallel_sort_async(ExPolicy&& policy,
            RandomIt first, RandomIt last, Comp&& comp,
            hpx::chrono::steady_duration const& element_time =
                hpx::chrono::null_duration)
        {
            // number of elements to sort
            std::size_t count = last - first;
            if (count == 0)
            {
                return hpx::make_ready_future(last);
            }

            // figure out the chunk size to use
            std::size_t const cores =
                hpx::execution::experimental::processing_units_count(
                    policy.parameters(), policy.executor(), element_time,
                    count);

            std::size_t max_chunks =
                hpx::execution::experimental::maximal_number_of_chunks(
                    policy.parameters(), policy.executor(), cores, count);

            std::size_t chunk_size =
                hpx::execution::experimental::get_chunk_size(
                    policy.parameters(), policy.executor(), element_time, cores,
                    count);

            util::detail::adjust_chunk_size_and_max_chunks(
                cores, count, max_chunks, chunk_size);

            // we should not get smaller than our sort_limit_per_task
            chunk_size = (std::max) (chunk_size, sort_limit_per_task);

            if (count < chunk_size)
            {
                std::sort(first, last, comp);
                return hpx::make_ready_future(last);
            }

            // check if already sorted
            if (detail::is_sorted_sequential(first, last, comp))
            {
                return hpx::make_ready_future(last);
            }

            return execution::async_execute(policy.executor(),
                &sort_thread<std::decay_t<ExPolicy>, RandomIt, Comp>,
                HPX_FORWARD(ExPolicy, policy), first, last,
                HPX_FORWARD(Comp, comp), chunk_size);
        }

        ///////////////////////////////////////////////////////////////////////
        // In-place parallel sort: sample sort (IPS^4o) and, for arithmetic
        // keys with standard comparators, radix sort (IPS^2Ra). The task-based
        // quicksort above remains for elements these can't handle.
        namespace sort_detail {

            template <typename RandomIt>
            inline constexpr bool can_use_fast_sort_v =
                std::is_lvalue_reference_v<std::iter_reference_t<RandomIt>> &&
                noexcept(*std::declval<RandomIt&>()) &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<RandomIt>>> &&
                std::is_nothrow_default_constructible_v<
                    std::iter_value_t<RandomIt>> &&
                std::is_nothrow_move_constructible_v<
                    std::iter_value_t<RandomIt>> &&
                std::is_nothrow_move_assignable_v<std::iter_value_t<RandomIt>>;

            // These sorts also compare through T const& (the pivot, the
            // samples and the splitters are copies): a comparator or
            // projection that takes non-const references, which the ranges
            // algorithms accept, uses the other sorts.
            template <typename T, typename Comp, typename Proj>
            inline constexpr bool sort_accepts_const_v = []() constexpr {
                if constexpr (sort_is_identity_v<Proj>)
                {
                    return std::is_invocable_v<Comp&, T const&, T const&>;
                }
                else if constexpr (std::is_invocable_v<Proj&, T const&>)
                {
                    using key_t = std::invoke_result_t<Proj&, T const&>;
                    return std::is_invocable_v<Comp&, key_t, key_t>;
                }
                else
                {
                    return false;
                }
            }();

            // The parallel sample sort also copies samples and splitters.
            template <typename RandomIt>
            inline constexpr bool can_use_parallel_fast_sort_v =
                can_use_fast_sort_v<RandomIt> &&
                std::is_copy_constructible_v<std::iter_value_t<RandomIt>> &&
                std::is_copy_assignable_v<std::iter_value_t<RandomIt>>;

            // 0-alloc O(1)-probed parallel sorted / all-equal / reverse fast path.
            template <typename ExPolicy, typename RandomIt, typename Comp>
            inline bool try_parallel_presorted_fast_path(ExPolicy const& policy,
                RandomIt data, std::size_t n, std::size_t p, Comp& comp)
            {
                constexpr std::size_t probes = 16;
                bool looks_non_dec = true, looks_strict_dec = true;
                for (std::size_t i = 0; i < probes; ++i)
                {
                    auto const a =
                        static_cast<std::ptrdiff_t>((i * (n - 1)) / probes);
                    auto const b = static_cast<std::ptrdiff_t>(
                        ((i + 1) * (n - 1)) / probes);
                    if (HPX_INVOKE(comp, data[b], data[a]))
                        looks_non_dec = false;
                    else
                        looks_strict_dec = false;
                }
                if (!looks_non_dec && !looks_strict_dec)
                    return false;

                auto check_parallel_adj = [&](auto bad_pair) -> bool {
                    std::atomic<bool> ok{true};
                    ips_flat_parallel_for(policy, p, p, [&](std::size_t tid) {
                        std::size_t s = ips_stripe_offset(n, p, tid),
                                    e = ips_stripe_offset(n, p, tid + 1);
                        if (s == 0)
                            s = 1;
                        for (std::size_t i = s; i < e;)
                        {
                            if (!ok.load(std::memory_order_relaxed))
                                return;
                            std::size_t const blk_end = (std::min) (i + 512, e);
                            for (; i < blk_end; ++i)
                            {
                                auto const pi = static_cast<std::ptrdiff_t>(i);
                                if (bad_pair(data[pi - 1], data[pi]))
                                {
                                    ok.store(false, std::memory_order_relaxed);
                                    return;
                                }
                            }
                        }
                    });
                    return ok.load(std::memory_order_relaxed);
                };

                if (looks_non_dec)
                    return check_parallel_adj(
                        [&](auto const& prev, auto const& cur) {
                            return HPX_INVOKE(comp, cur, prev);
                        });

                if (check_parallel_adj([&](auto const& prev, auto const& cur) {
                        return HPX_INVOKE(comp, prev, cur);
                    }))
                {
                    std::size_t const half = n >> 1;
                    ips_flat_parallel_for(policy, p, p, [&](std::size_t tid) {
                        std::size_t const s = ips_stripe_offset(half, p, tid),
                                          e = ips_stripe_offset(
                                              half, p, tid + 1);
                        for (std::size_t i = s; i < e; ++i)
                            std::iter_swap(
                                data + static_cast<std::ptrdiff_t>(i),
                                data + static_cast<std::ptrdiff_t>(n - 1 - i));
                    });
                    return true;
                }
                return false;
            }

            template <typename T>
            inline void build_eytzinger(
                T const* sorted_splitters, T* tree, std::size_t K)
            {
                std::size_t idx = 0;
                auto dfs = [&](auto& self, std::size_t node) -> void {
                    if (node >= K)
                        return;
                    self(self, node << 1);
                    tree[node] = sorted_splitters[idx++];
                    self(self, (node << 1) | 1u);
                };
                dfs(dfs, 1);
            }

            // Single non-L-templated Eytzinger classifier with 4x-unrolled
            // descend_4x<5..8> and optional equality buckets (also handles 3-way pivot).
            template <typename T, typename Comp>
            struct ips_eytzinger_classifier
            {
                T const* HPX_RESTRICT tree;
                T const* HPX_RESTRICT sorted_s;
                Comp& comp;
                int L;
                bool use_eq;

                [[nodiscard]] std::size_t num_buckets() const noexcept
                {
                    std::size_t const K = std::size_t(1) << L;
                    return use_eq ? (2 * K - 1) : K;
                }

                [[nodiscard]] HPX_FORCEINLINE std::size_t classify_one(
                    T const& x) const
                {
                    std::size_t const K = std::size_t(1) << L;
                    std::size_t i = 1;
                    for (int lv = 0; lv < L; ++lv)
                        i = (i << 1) +
                            static_cast<std::size_t>(static_cast<bool>(
                                HPX_INVOKE(comp, tree[i], x)));
                    std::size_t b = i - K;
                    if (use_eq)
                    {
                        bool const eq = (b < K - 1) &&
                            !static_cast<bool>(
                                HPX_INVOKE(comp, x, sorted_s[b]));
                        b = (b << 1) + static_cast<std::size_t>(eq);
                    }
                    return b;
                }

                template <int CL, typename RandomIt>
                inline void descend_4x(
                    RandomIt src, std::size_t count, std::uint8_t* out) const
                {
                    constexpr std::size_t K = std::size_t(1) << CL;
                    std::size_t j = 0;
                    for (; j + 4 <= count; j += 4)
                    {
                        T const& x0 = src[static_cast<std::ptrdiff_t>(j + 0)];
                        T const& x1 = src[static_cast<std::ptrdiff_t>(j + 1)];
                        T const& x2 = src[static_cast<std::ptrdiff_t>(j + 2)];
                        T const& x3 = src[static_cast<std::ptrdiff_t>(j + 3)];
                        std::size_t i0 = 1, i1 = 1, i2 = 1, i3 = 1;
                        auto step = [&]() {
                            i0 = (i0 << 1) +
                                static_cast<std::size_t>(static_cast<bool>(
                                    HPX_INVOKE(comp, tree[i0], x0)));
                            i1 = (i1 << 1) +
                                static_cast<std::size_t>(static_cast<bool>(
                                    HPX_INVOKE(comp, tree[i1], x1)));
                            i2 = (i2 << 1) +
                                static_cast<std::size_t>(static_cast<bool>(
                                    HPX_INVOKE(comp, tree[i2], x2)));
                            i3 = (i3 << 1) +
                                static_cast<std::size_t>(static_cast<bool>(
                                    HPX_INVOKE(comp, tree[i3], x3)));
                        };
                        if constexpr (CL >= 1)
                            step();
                        if constexpr (CL >= 2)
                            step();
                        if constexpr (CL >= 3)
                            step();
                        if constexpr (CL >= 4)
                            step();
                        if constexpr (CL >= 5)
                            step();
                        if constexpr (CL >= 6)
                            step();
                        if constexpr (CL >= 7)
                            step();
                        if constexpr (CL >= 8)
                            step();
                        out[j + 0] = static_cast<std::uint8_t>(i0 - K);
                        out[j + 1] = static_cast<std::uint8_t>(i1 - K);
                        out[j + 2] = static_cast<std::uint8_t>(i2 - K);
                        out[j + 3] = static_cast<std::uint8_t>(i3 - K);
                    }
                    for (; j < count; ++j)
                    {
                        T const& x = src[static_cast<std::ptrdiff_t>(j)];
                        std::size_t i = 1;
                        for (int lv = 0; lv < CL; ++lv)
                            i = (i << 1) +
                                static_cast<std::size_t>(static_cast<bool>(
                                    HPX_INVOKE(comp, tree[i], x)));
                        out[j] = static_cast<std::uint8_t>(i - K);
                    }
                }

// GCC 13 and 14 take the vectorized stores of the loop below for writes past
// the end of the caller's batch of bucket ids (count is at most its size)
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 130000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
                template <typename RandomIt>
                inline void classify_batch(
                    RandomIt src, std::size_t count, std::uint8_t* out) const
                {
                    switch (L)
                    {
                    case 8:
                        descend_4x<8>(src, count, out);
                        break;
                    case 7:
                        descend_4x<7>(src, count, out);
                        break;
                    case 6:
                        descend_4x<6>(src, count, out);
                        break;
                    case 5:
                        descend_4x<5>(src, count, out);
                        break;
                    default:
                    {
                        std::size_t const K = std::size_t(1) << L;
                        for (std::size_t j = 0; j < count; ++j)
                        {
                            T const& x = src[static_cast<std::ptrdiff_t>(j)];
                            std::size_t i = 1;
                            for (int lv = 0; lv < L; ++lv)
                                i = (i << 1) +
                                    static_cast<std::size_t>(static_cast<bool>(
                                        HPX_INVOKE(comp, tree[i], x)));
                            out[j] = static_cast<std::uint8_t>(i - K);
                        }
                        break;
                    }
                    }
                    if (use_eq)
                    {
                        std::size_t const km1 = (std::size_t(1) << L) - 1;
                        for (std::size_t j = 0; j < count; ++j)
                        {
                            std::size_t const b = out[j];
                            bool const eq = (b < km1) &&
                                !static_cast<bool>(HPX_INVOKE(comp,
                                    src[static_cast<std::ptrdiff_t>(j)],
                                    sorted_s[b]));
                            out[j] = static_cast<std::uint8_t>(
                                (b << 1) + static_cast<std::size_t>(eq));
                        }
                    }
                }
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 130000
#pragma GCC diagnostic pop
#endif
            };

            // Tuning of the parallel sort. These values were chosen by the
            // original author from measurements on x86-64 servers; they decide
            // only when to go parallel and how wide to distribute, never the
            // result.
            namespace sort_tuning {

                // ranges up to this many elements are sorted sequentially
                template <bool IsRadix, typename T, typename Comp>
                inline constexpr std::size_t sequential_elems = IsRadix ?
                    ((sizeof(T) == 2) ? 16384 :
                                        ((sizeof(T) <= 8) ? 8192 : 4096)) :
                    ((sizeof(T) >= 16 ||
                         sort_standard_order_v<Comp, T> ==
                             sort_order_kind::none) ?
                            4096 :
                            8192);

                // the fewest elements worth giving to one core
                template <bool IsRadix, typename T>
                inline constexpr std::size_t min_elems_per_core =
                    (IsRadix && sizeof(T) == 2) ?
                    4096 :
                    ((sizeof(T) >= 16) ? 1024 : 2048);

                // elements per core for the parallel counting sort of one byte
                inline constexpr std::size_t counting_sort_elems_per_core =
                    16384;

                // the workspace has room for this many buckets: 256 for large
                // inputs, 64 below 2^18 elements
                [[nodiscard]] constexpr std::size_t workspace_buckets(
                    std::size_t n) noexcept
                {
                    return (n >= (std::size_t(1) << 18)) ? 256 : 64;
                }

                // a bucket is distributed in parallel again if it is larger than
                // three times the average share of a core, and at least this big
                inline constexpr std::size_t min_parallel_bucket = 65536;

                // the most levels of parallel distribution
                inline constexpr int max_distribution_depth = 6;

                // radix distribution is used if a sample of the next digit hits
                // at least radix_probe_min_digits values and none of them more
                // than a 1 / radix_probe_max_share_inverse of the sample
                inline constexpr std::size_t radix_probe_samples = 512;
                inline constexpr std::size_t radix_probe_min_digits = 16;
                inline constexpr std::size_t radix_probe_max_share_inverse = 5;

                // leaves of the sample sort at most this big are sorted with the
                // block quicksort even when the keys allow a radix sort
                inline constexpr std::size_t radix_leaf_min_elems = 16384;

                // a leaf counts as skewed if a sample of skew_samples keys has a
                // run of more than skew_max_run equal keys
                inline constexpr std::size_t skew_samples = 64;
                inline constexpr std::size_t skew_max_run = 8;

                // A step of the sample sort with a builtin comparison of
                // builtin keys takes about this many times the run time of
                // the bytes of the element it reads and writes (see
                // iteration_factors::sort_comparison_step).
                inline constexpr iteration_factors::iteration_cost
                    comparison_step_cost =
                        iteration_factors::sort_comparison_step;

                // The run time of sorting one of n elements of type T on one
                // core, from which the executor chooses the number of cores
                // for the sort (see processing_units_count): an element
                // takes part in about log2(n) comparisons in the sample sort
                // and in a pass of 8 bits per level of the radix sort, plus
                // the sort of its leaf. A comparison runs for the time it
                // gives (see hpx::timed_task) or the time of its size (see
                // hpx::traits::get_task_size_for), a builtin comparison of
                // builtin keys for the time of the bytes of the element it
                // reads and writes (see iteration_memory_task_size), all of
                // which follow from the configured or measured memory rates.
                // As in merge, a comparison step is an iteration of the size
                // task_size_of_iteration gives, and the levels of the
                // short ranges that sort_short_range_t of the policy kind
                // Kind sorts take as many times less time as it handles
                // elements in a step (sort_short_range_elements_per_step_t,
                // see merge_elements_per_step_t). Empty
                // (null_duration) if the size of the comparison isn't known:
                // the sort then chooses its cores by the number of elements
                // alone. Arg is what the comparison is called with for an
                // element: the sample sort compares through T const&, the
                // quicksort through the reference of the iterator.
                template <typename Kind, bool IsRadix, typename T,
                    typename Arg = T const&, typename Comp>
                [[nodiscard]] hpx::chrono::steady_duration element_sort_time(
                    Comp const& comp, std::size_t n) noexcept
                {
                    if constexpr (IsRadix)
                    {
                        return radix_sort_element_time<T>(radix_sort_passes(n));
                    }
                    else
                    {
                        auto const levels =
                            static_cast<std::int64_t>(std::bit_width(n));

                        // a step reads an element, compares it, and writes it
                        // (the pointer only names the type of the elements),
                        // the comparison is called with two elements by the
                        // vectorizing policies as well
                        T* const elements = nullptr;
                        hpx::threads::task_size_and_time const step =
                            task_size_of_iteration<
                                hpx::execution::sequenced_policy, Arg, Arg>(
                                comparison_step_cost, comp, elements,
                                detail::writes(elements));
                        std::int64_t const step_time = step.time.count() > 0 ?
                            step.time.count() :
                            hpx::chrono::picoseconds(
                                hpx::threads::task_size_duration(step.size))
                                .count();

                        // the levels of the short ranges sort_short_range_t
                        // sorts (none for a sort that doesn't use it, Kind
                        // void), with as many elements per step as it says
                        std::int64_t short_range_levels = 0;
                        std::int64_t elements_per_step = 1;
                        if constexpr (!std::is_void_v<Kind>)
                        {
                            constexpr std::size_t short_range =
                                sort_short_range_size_t<Kind>{}(
                                    std::type_identity<T>{},
                                    std::type_identity<std::decay_t<Comp>>{});
                            constexpr std::size_t per_step =
                                sort_short_range_elements_per_step_t<Kind>{}(
                                    std::type_identity<T>{},
                                    std::type_identity<std::decay_t<Comp>>{});
                            if constexpr (short_range > 1 && per_step > 1)
                            {
                                short_range_levels = (std::min) (levels,
                                    static_cast<std::int64_t>(
                                        std::bit_width(short_range) - 1));
                                elements_per_step =
                                    static_cast<std::int64_t>(per_step);
                            }
                        }
                        std::int64_t const time =
                            (levels - short_range_levels) * step_time +
                            short_range_levels * step_time / elements_per_step;
                        if (time <= 0)
                            return hpx::chrono::null_duration;
                        return hpx::chrono::picoseconds(time);
                    }
                }
            }    // namespace sort_tuning

            template <typename T, bool Descending>
            inline bool leaf_looks_skewed(T const* ptr, std::size_t n) noexcept
            {
                using U = typename sort_radix_key_traits<T>::unsigned_type;
                constexpr std::size_t S = sort_tuning::skew_samples;
                U keys[S];
                std::size_t const stride = n / S;
                for (std::size_t i = 0; i < S; ++i)
                    keys[i] = sort_lift_key<T, Descending>(
                        ptr[i * stride + ((i * 2654435761ull) % stride)]);
                std::sort(keys, keys + S);
                std::size_t run = 1, max_run = 1;
                for (std::size_t i = 1; i < S; ++i)
                    if (keys[i] == keys[i - 1])
                        max_run = (std::max) (max_run, ++run);
                    else
                        run = 1;
                return max_run > sort_tuning::skew_max_run;
            }

            template <typename ExPolicy, bool IsRadix, bool Descending,
                typename RandomIt, typename Comp>
            void parallel_hybrid_inplace_impl(ExPolicy const& policy,
                RandomIt data, std::size_t n, Comp& comp)
            {
                using T = std::iter_value_t<RandomIt>;
                // the kind of the policy, whose customizations sort the
                // short ranges of the leaves (see sort_short_range_t); the
                // sort has no unsequenced implementation, so the
                // unsequenced policies take the one of seq and par
                using leaf_policy = policy_kind_no_unseq_t<ExPolicy>;
                constexpr int full_bits = []() constexpr {
                    if constexpr (IsRadix)
                        return sort_radix_key_traits<T>::num_bits;
                    else
                        return 0;
                }();
                constexpr std::size_t seq_threshold =
                    sort_tuning::sequential_elems<IsRadix, T, Comp>;
                constexpr std::size_t min_per_core =
                    sort_tuning::min_elems_per_core<IsRadix, T>;

                auto run_seq_full = [&]() {
                    if constexpr (IsRadix)
                        seq_sort_radix_leaf<leaf_policy, T, Descending>(
                            std::to_address(data), n, full_bits);
                    else
                        pdq_block_sort<leaf_policy>(
                            data, data + static_cast<std::ptrdiff_t>(n), comp);
                };

                std::size_t const p_global = ips_choose_sort_cores(policy, n,
                    min_per_core, seq_threshold,
                    sort_tuning::element_sort_time<leaf_policy, IsRadix, T>(
                        comp, n));
                // too few elements for two cores' blocks: the parallel
                // distribution can't run, so don't check for presorted input
                // on several cores either
                std::size_t const ws_K_alloc =
                    sort_tuning::workspace_buckets(n);
                std::size_t const max_p_for_blocks =
                    n / (2 * ws_K_alloc * ips_min_block_elems<T>);
                if (p_global <= 1 || max_p_for_blocks < 2)
                {
                    run_seq_full();
                    return;
                }
                if (try_parallel_presorted_fast_path(
                        policy, data, n, p_global, comp))
                    return;

                std::size_t const p_ws =
                    (std::min) (p_global, max_p_for_blocks);
                std::size_t const B_ws = ips_choose_block_size<T>(
                    n, p_ws, ws_K_alloc, ips_max_par_block_elems<T>);
                ips_parallel_workspace<T> ws(p_ws, ws_K_alloc, B_ws);
                std::size_t const big_thresh =
                    (std::max) (std::size_t(3) * (n / p_ws),
                        sort_tuning::min_parallel_bucket);

                struct range_task
                {
                    std::size_t begin, end;
                    int bits_remaining, depth;
                    bool try_radix;
                };
                struct leaf_task
                {
                    std::size_t begin, end;
                    int bits_remaining;
                    bool from_radix;
                };
                std::vector<range_task> big_queue{
                    {0, n, full_bits, 0, IsRadix}};
                std::vector<leaf_task> leaf_queue;
                leaf_queue.reserve(512);
                std::vector<T> sample, sorted_s(ips_max_buckets),
                    tree(ips_max_buckets);

                auto choose_par = [&](std::size_t rn, std::size_t p_want,
                                      std::size_t num_b) noexcept
                    -> std::pair<std::size_t, std::size_t> {
                    std::size_t const p_cap = (std::min) (p_want,
                        rn / (2 * num_b * ips_min_block_elems<T>) );
                    if (p_cap < 2)
                        return {0, 0};
                    std::size_t const B_task =
                        ips_choose_block_size<T>(rn, p_cap, num_b, ws.B_alloc);
                    std::size_t const p_task = (std::min) (p_cap, rn / B_task);
                    return (p_task < 2) ?
                        std::pair<std::size_t, std::size_t>{0, 0} :
                        std::pair<std::size_t, std::size_t>{p_task, B_task};
                };

                auto enqueue = [&](std::size_t bs, std::size_t be,
                                   std::size_t rn, int bits, int next_depth,
                                   bool try_r, bool from_r) {
                    if (std::size_t const bsz = be - bs; bsz <= 1)
                        return;
                    else if (bsz > big_thresh && bsz < rn &&
                        next_depth < sort_tuning::max_distribution_depth)
                        big_queue.push_back({bs, be, bits, next_depth, try_r});
                    else
                        leaf_queue.push_back({bs, be, bits, from_r});
                };

                while (!big_queue.empty())
                {
                    range_task const task = big_queue.back();
                    big_queue.pop_back();
                    std::size_t const rn = task.end - task.begin;
                    if (rn <= 1)
                        continue;

                    if constexpr (IsRadix)
                    {
                        if (task.bits_remaining <= 0)
                            continue;
                        if (task.bits_remaining <= 8)
                        {
                            counting_sort_low_byte_parallel<ExPolicy, T,
                                Descending>(policy,
                                std::to_address(data) + task.begin, rn,
                                (std::min) (p_global,
                                    ips_choose_sort_cores(policy, rn,
                                        sort_tuning::
                                            counting_sort_elems_per_core,
                                        sort_tuning::
                                            counting_sort_elems_per_core,
                                        radix_sort_element_time<T>(1))));
                            continue;
                        }
                    }

                    std::size_t const p_want = (std::min) (p_ws,
                        ips_choose_sort_cores(policy, rn, min_per_core,
                            seq_threshold,
                            sort_tuning::element_sort_time<leaf_policy, IsRadix,
                                T>(comp, rn)));
                    if (p_want <= 1 ||
                        task.depth >= sort_tuning::max_distribution_depth)
                    {
                        leaf_queue.push_back({task.begin, task.end,
                            task.bits_remaining, task.try_radix});
                        continue;
                    }

                    // Path 1: radix distribution (IPS^2Ra) if a sample shows the
                    // next digit to be spread well enough.
                    if constexpr (IsRadix)
                    {
                        if (task.try_radix && task.bits_remaining > 8)
                        {
                            int R_bits = 6;
                            if constexpr (sizeof(T) == 2)
                                R_bits = (rn >= (std::size_t(1) << 18) &&
                                             ws_K_alloc >= 256) ?
                                    8 :
                                    6;
                            else if (rn >= (std::size_t(1) << 21) &&
                                ws_K_alloc >= 256)
                                R_bits = 8;
                            else if (rn >= (std::size_t(1) << 18) &&
                                ws_K_alloc >= 128)
                                R_bits = 7;

                            R_bits = (std::min) (R_bits, task.bits_remaining);
                            if (task.bits_remaining <= 16 &&
                                task.bits_remaining - R_bits > 8 &&
                                ws_K_alloc >= (std::size_t(1)
                                                  << (task.bits_remaining - 8)))
                                R_bits = task.bits_remaining - 8;

                            std::size_t const K = std::size_t(1) << R_bits,
                                              mask = K - 1;
                            int const shift = task.bits_remaining - R_bits;
                            T* const rptr = std::to_address(data) + task.begin;
                            std::size_t const
                                S = (std::min) (rn,
                                    sort_tuning::radix_probe_samples),
                                stride = rn / S;
                            std::uint16_t shist[ips_max_buckets]{};
                            for (std::size_t i = 0; i < S; ++i)
                                ++shist[sort_extract_rt_masked(
                                    sort_lift_key<T, Descending>(
                                        rptr[i * stride +
                                            ((i * 2654435761ull) % stride)]),
                                    shift, mask)];

                            std::size_t distinct = 0, max_cnt = 0;
                            for (std::size_t b = 0; b < K; ++b)
                                if (shist[b] != 0)
                                {
                                    ++distinct;
                                    max_cnt = (std::max) (max_cnt,
                                        static_cast<std::size_t>(shist[b]));
                                }

                            if (distinct >=
                                    sort_tuning::radix_probe_min_digits &&
                                max_cnt <= S /
                                        sort_tuning::
                                            radix_probe_max_share_inverse)
                            {
                                if (auto const [p_task, B_task] =
                                        choose_par(rn, p_want, K);
                                    p_task >= 2)
                                {
                                    ips_radix_classifier<T, Descending> cls{
                                        shift, K, mask};
                                    ips_distribute_inplace_parallel(policy,
                                        rptr, rn, p_task, B_task, cls, ws);
                                    if (shift > 0)
                                        for (std::size_t b = 0; b < K; ++b)
                                            enqueue(
                                                task.begin + ws.bucket_start[b],
                                                task.begin +
                                                    ws.bucket_start[b + 1],
                                                rn, shift, task.depth + 1, true,
                                                true);
                                    continue;
                                }
                            }
                        }
                    }

                    // Path 2: IPS^4o (4x-unrolled Eytzinger + equality buckets).
                    int L = 5;
                    std::size_t oversample = 6;
                    if (rn >= (std::size_t(1) << 23) && ws_K_alloc >= 256)
                    {
                        L = 8;
                        oversample = 32;
                    }
                    else if (rn >= (std::size_t(1) << 21) && ws_K_alloc >= 256)
                    {
                        L = 8;
                        oversample = 16;
                    }
                    else if (rn >= (std::size_t(1) << 18) && ws_K_alloc >= 128)
                    {
                        L = 7;
                        oversample = 12;
                    }
                    else if (rn >= (std::size_t(1) << 15) && ws_K_alloc >= 64)
                    {
                        L = 6;
                        oversample = 8;
                    }
                    while ((std::size_t(1) << L) > ws_K_alloc && L > 1)
                        --L;

                    std::size_t const K_target = std::size_t(1) << L,
                                      S = (std::min) (rn,
                                          oversample * K_target);
                    sample.clear();
                    sample.reserve(S);
                    std::uint64_t rng = 0x9e3779b97f4a7c15ull ^
                        (rn * 0xbf58476d1ce4e5b9ull) ^
                        (static_cast<std::uint64_t>(task.depth) *
                            0x94d049bb133111ebull);
                    RandomIt const rsrc =
                        data + static_cast<std::ptrdiff_t>(task.begin);
                    for (std::size_t i = 0; i < S; ++i)
                    {
                        rng += 0x9e3779b97f4a7c15ull;
                        std::uint64_t z =
                            (rng ^ (rng >> 30)) * 0xbf58476d1ce4e5b9ull;
                        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                        z ^= (z >> 31);
                        std::size_t const lo = (i * rn) / S,
                                          hi = ((i + 1) * rn) / S;
                        sample.push_back(rsrc[static_cast<std::ptrdiff_t>(
                            (hi > lo) ?
                                (lo + static_cast<std::size_t>(z % (hi - lo))) :
                                lo)]);
                    }
                    pdq_block_sort<leaf_policy>(
                        sample.begin(), sample.end(), comp);

                    // All S samples equal -> 3-way partition via L = 1, use_eq = true.
                    if (!HPX_INVOKE(comp, sample[0], sample[S - 1]))
                    {
                        auto const [p_task, B_task] = choose_par(rn, p_want, 3);
                        if (p_task < 2)
                        {
                            leaf_queue.push_back({task.begin, task.end,
                                task.bits_remaining, false});
                            continue;
                        }
                        sorted_s[0] = sorted_s[1] = tree[1] = sample[0];
                        ips_eytzinger_classifier<T, Comp> cls{
                            tree.data(), sorted_s.data(), comp, 1, true};
                        ips_distribute_inplace_parallel(
                            policy, rsrc, rn, p_task, B_task, cls, ws);
                        for (std::size_t b : {std::size_t(0), std::size_t(2)})
                            enqueue(task.begin + ws.bucket_start[b],
                                task.begin + ws.bucket_start[b + 1], rn,
                                task.bits_remaining, task.depth + 1, false,
                                false);
                        continue;
                    }

                    bool use_eq = false;
                    std::size_t const n_cand = K_target - 1;
                    for (std::size_t j = 0; j < n_cand; ++j)
                        sorted_s[j] = sample[((j + 1) * S) / K_target];
                    for (std::size_t j = 0; j + 1 < n_cand; ++j)
                        if (!HPX_INVOKE(comp, sorted_s[j], sorted_s[j + 1]))
                        {
                            use_eq = true;
                            break;
                        }
                    if (!use_eq &&
                        (!HPX_INVOKE(comp, sample[0], sorted_s[0]) ||
                            !HPX_INVOKE(
                                comp, sorted_s[n_cand - 1], sample[S - 1])))
                        use_eq = true;

                    int eff_L = L;
                    std::size_t K = K_target, num_buckets = K;
                    if (use_eq)
                    {
                        int const max_eq_L = (std::min) (L,
                            (std::min) (7,
                                (std::max) (1,
                                    static_cast<int>(
                                        std::countr_zero(ws_K_alloc)) -
                                        1)));
                        std::size_t const max_eq_K = std::size_t(1) << max_eq_L;
                        std::size_t m = 0;
                        for (std::size_t j = 0; j < max_eq_K - 1; ++j)
                        {
                            T const& cand = sample[((j + 1) * S) / max_eq_K];
                            if (m == 0 ||
                                HPX_INVOKE(comp, sorted_s[m - 1], cand))
                                sorted_s[m++] = cand;
                        }
                        if (m == 0)
                        {
                            sorted_s[0] = sample[0];
                            m = 1;
                        }
                        eff_L = 1;
                        while ((std::size_t(1) << eff_L) - 1 < m)
                            ++eff_L;
                        K = std::size_t(1) << eff_L;
                        num_buckets = 2 * K - 1;
                        for (std::size_t j = m; j < K; ++j)
                            sorted_s[j] = sorted_s[m - 1];
                    }
                    else
                        sorted_s[K - 1] = sorted_s[K - 2];

                    auto const [p_task, B_task] =
                        choose_par(rn, p_want, num_buckets);
                    if (p_task < 2)
                    {
                        leaf_queue.push_back(
                            {task.begin, task.end, task.bits_remaining, false});
                        continue;
                    }

                    build_eytzinger(sorted_s.data(), tree.data(), K);
                    ips_eytzinger_classifier<T, Comp> cls{
                        tree.data(), sorted_s.data(), comp, eff_L, use_eq};
                    ips_distribute_inplace_parallel(
                        policy, rsrc, rn, p_task, B_task, cls, ws);
                    for (std::size_t b = 0; b < num_buckets; ++b)
                        if (!use_eq || ((b & 1u) == 0))
                            enqueue(task.begin + ws.bucket_start[b],
                                task.begin + ws.bucket_start[b + 1], rn,
                                task.bits_remaining, task.depth + 1, false,
                                false);
                }

                if (leaf_queue.empty())
                    return;
                std::sort(leaf_queue.begin(), leaf_queue.end(),
                    [](leaf_task const& a, leaf_task const& b) noexcept {
                        return (a.end - a.begin) > (b.end - b.begin);
                    });

                std::size_t const num_leaves = leaf_queue.size(),
                                  p_leaves = (std::min) (p_global, num_leaves);
                std::atomic<std::size_t> next_task{0};
                ips_flat_parallel_for(
                    policy, p_leaves, p_leaves, [&](std::size_t) {
                        for (;;)
                        {
                            std::size_t const idx = next_task.fetch_add(
                                1, std::memory_order_relaxed);
                            if (idx >= num_leaves)
                                break;
                            leaf_task const& lt = leaf_queue[idx];
                            std::size_t const sz = lt.end - lt.begin;
                            if (sz <= 1)
                                continue;
                            if constexpr (IsRadix)
                            {
                                T* const lptr =
                                    std::to_address(data) + lt.begin;
                                if (lt.from_radix)
                                    seq_sort_radix_leaf<leaf_policy, T,
                                        Descending>(
                                        lptr, sz, lt.bits_remaining);
                                else if (lt.bits_remaining <= 8)
                                    counting_sort_low_byte_seq<T, Descending>(
                                        lptr, sz);
                                else if (sz <=
                                        sort_tuning::radix_leaf_min_elems ||
                                    leaf_looks_skewed<T, Descending>(lptr, sz))
                                    pdq_block_sort<leaf_policy>(
                                        lptr, lptr + sz, comp);
                                else
                                    seq_sort_radix_leaf<leaf_policy, T,
                                        Descending>(
                                        lptr, sz, lt.bits_remaining);
                            }
                            else
                            {
                                pdq_block_sort<leaf_policy>(data +
                                        static_cast<std::ptrdiff_t>(lt.begin),
                                    data + static_cast<std::ptrdiff_t>(lt.end),
                                    comp);
                            }
                        }
                    });
            }

            template <typename ExPolicy, typename RandomIt, typename Comp>
            inline void sort_sequential_fast(
                RandomIt first, RandomIt last, Comp& comp)
            {
                std::size_t const n = static_cast<std::size_t>(last - first);
                if (n <= 1)
                    return;
                using T = std::iter_value_t<RandomIt>;
                constexpr sort_order_kind ord = sort_standard_order_v<Comp, T>;
                if constexpr (sort_is_radix_key_v<T> &&
                    ord != sort_order_kind::none &&
                    std::contiguous_iterator<RandomIt>)
                {
                    constexpr bool desc = (ord == sort_order_kind::descending);
                    if constexpr (sizeof(T) == 1)
                        counting_sort_low_byte_seq<T, desc>(
                            std::to_address(first), n);
                    else
                        seq_sort_radix_leaf<ExPolicy, T, desc>(
                            std::to_address(first), n,
                            sort_radix_key_traits<T>::num_bits);
                }
                else if constexpr (std::contiguous_iterator<RandomIt>)
                    pdq_block_sort<ExPolicy>(std::to_address(first),
                        std::to_address(first) + n, comp);
                else
                    pdq_block_sort<ExPolicy>(first, last, comp);
            }

            template <typename ExPolicy, typename RandomIt, typename Comp>
            inline void sort_parallel_fast(ExPolicy const& policy,
                RandomIt first, RandomIt last, Comp& comp)
            {
                std::size_t const n = static_cast<std::size_t>(last - first);
                if (n <= 1)
                    return;
                using T = std::iter_value_t<RandomIt>;
                constexpr sort_order_kind ord = sort_standard_order_v<Comp, T>;
                if constexpr (sort_is_radix_key_v<T> &&
                    ord != sort_order_kind::none &&
                    std::contiguous_iterator<RandomIt>)
                {
                    constexpr bool desc = (ord == sort_order_kind::descending);
                    if constexpr (sizeof(T) == 1)
                        counting_sort_low_byte_parallel<ExPolicy, T, desc>(
                            policy, std::to_address(first), n,
                            ips_choose_sort_cores(policy, n,
                                sort_tuning::counting_sort_elems_per_core,
                                sort_tuning::counting_sort_elems_per_core,
                                radix_sort_element_time<T>(1)));
                    else
                        parallel_hybrid_inplace_impl<ExPolicy, true, desc>(
                            policy, std::to_address(first), n, comp);
                }
                else if constexpr (std::contiguous_iterator<RandomIt>)
                    parallel_hybrid_inplace_impl<ExPolicy, false, false>(
                        policy, std::to_address(first), n, comp);
                else
                    parallel_hybrid_inplace_impl<ExPolicy, false, false>(
                        policy, first, n, comp);
            }

            template <typename Fn, typename Comp, typename Proj>
            inline void with_projected_comp(Fn&& fn, Comp& comp, Proj& proj)
            {
                if constexpr (sort_is_identity_v<Proj>)
                    fn(comp);
                else
                {
                    auto cp = util::compare_projected<Comp&, Proj&>(comp, proj);
                    fn(cp);
                }
            }
        }    // namespace sort_detail

        ///////////////////////////////////////////////////////////////////////
        // sort
        HPX_CXX_CORE_EXPORT template <typename RandomIt>
        struct sort : public algorithm<sort<RandomIt>, RandomIt>
        {
            static constexpr written_elements writes =
                written_elements::arguments;

            static constexpr bool uses_legacy_futures = true;
            constexpr sort() noexcept
              : algorithm<sort, RandomIt>("sort")
            {
            }

            template <typename ExPolicy, typename Sent, typename Comp,
                typename Proj>
            static constexpr RandomIt sequential(
                ExPolicy, RandomIt first, Sent last, Comp&& comp, Proj&& proj)
            {
                auto last_iter = detail::advance_to_sentinel(first, last);
                if (std::is_constant_evaluated())
                {
                    std::sort(first, last_iter,
                        util::compare_projected<Comp&, Proj&>(comp, proj));
                    return last_iter;
                }
                if constexpr (sort_detail::can_use_fast_sort_v<RandomIt> &&
                    sort_detail::sort_accepts_const_v<
                        std::iter_value_t<RandomIt>, std::decay_t<Comp>,
                        std::decay_t<Proj>>)
                    sort_detail::with_projected_comp(
                        [&](auto& c) {
                            sort_detail::sort_sequential_fast<
                                policy_kind_no_unseq_t<ExPolicy>>(
                                first, last_iter, c);
                        },
                        comp, proj);
                else
                    std::sort(first, last_iter,
                        util::compare_projected<Comp&, Proj&>(comp, proj));
                return last_iter;
            }

            template <typename ExPolicy, typename Sent, typename Comp,
                typename Proj>
            static decltype(auto) parallel(ExPolicy&& policy, RandomIt first,
                Sent last_s, Comp&& comp, Proj&& proj)
            {
                auto last = detail::advance_to_sentinel(first, last_s);
                using algorithm_result =
                    util::detail::algorithm_result<ExPolicy, RandomIt>;
                try
                {
                    if constexpr (!sort_detail::can_use_parallel_fast_sort_v<
                                      RandomIt> ||
                        !sort_detail::sort_accepts_const_v<
                            std::iter_value_t<RandomIt>, std::decay_t<Comp>,
                            std::decay_t<Proj>>)
                    {
                        // the quicksort sorts with comparisons only (Kind
                        // void: no short ranges sorted otherwise). Its tasks
                        // hold copies of the comparator and the projection:
                        // with a task policy they run after this returns,
                        // when the caller's arguments are gone. It compares
                        // the elements in place, so that the comparator and
                        // the projection may take them as non-const.
                        util::compare_projected<std::decay_t<Comp>,
                            std::decay_t<Proj>>
                            projected_comp(HPX_FORWARD(Comp, comp),
                                HPX_FORWARD(Proj, proj));
                        hpx::chrono::steady_duration const element_time =
                            sort_detail::sort_tuning::element_sort_time<void,
                                false, std::iter_value_t<RandomIt>,
                                std::iter_reference_t<RandomIt>>(projected_comp,
                                static_cast<std::size_t>(last - first));
                        return algorithm_result::get(parallel_sort_async(
                            HPX_FORWARD(ExPolicy, policy), first, last,
                            HPX_MOVE(projected_comp), element_time));
                    }
                    else if constexpr (hpx::is_async_execution_policy_v<
                                           ExPolicy>)
                    {
                        using comp_t = std::decay_t<Comp>;
                        using proj_t = std::decay_t<Proj>;
                        return algorithm_result::get(execution::async_execute(
                            policy.executor(),
                            [policy, first, last,
                                comp = comp_t(HPX_FORWARD(Comp, comp)),
                                proj = proj_t(HPX_FORWARD(
                                    Proj, proj))]() mutable -> RandomIt {
                                using non_task_policy =
                                    decltype(hpx::execution::experimental::
                                            to_non_task(policy));
                                try
                                {
                                    sort_detail::with_projected_comp(
                                        [&](auto& c) {
                                            sort_detail::sort_parallel_fast(
                                                policy, first, last, c);
                                        },
                                        comp, proj);
                                    return last;
                                }
                                catch (...)
                                {
                                    using exc_ret_t =
                                        decltype(detail::handle_exception<
                                            non_task_policy, RandomIt>::
                                                call(std::current_exception()));
                                    if constexpr (std::is_same_v<exc_ret_t,
                                                      RandomIt>)
                                        return detail::handle_exception<
                                            non_task_policy, RandomIt>::
                                            call(std::current_exception());
                                    else
                                        return detail::handle_exception<
                                            non_task_policy, RandomIt>::
                                            call(std::current_exception())
                                                .get();
                                }
                            }));
                    }
                    else
                    {
                        sort_detail::with_projected_comp(
                            [&](auto& c) {
                                sort_detail::sort_parallel_fast(
                                    policy, first, last, c);
                            },
                            comp, proj);
                        return algorithm_result::get(HPX_MOVE(last));
                    }
                }
                catch (...)
                {
                    return algorithm_result::get(
                        detail::handle_exception<ExPolicy, RandomIt>::call(
                            std::current_exception()));
                }
            }
        };
        /// \endcond
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::sort
    HPX_CXX_CORE_EXPORT inline constexpr struct sort_t final
      : hpx::detail::tag_dispatch<sort_t,
            hpx::detail::tag_parallel_algorithm<sort_t>>
    {
        template <typename RandomIt,
            typename Comp = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<RandomIt> &&
                hpx::is_invocable_v<Comp,
                    hpx::traits::iter_value_t<RandomIt>,
                    hpx::traits::iter_value_t<RandomIt>
                >
            )
        // clang-format on
        static void invoke_default(RandomIt first, RandomIt last,
            Comp comp = Comp()) HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "Requires a random access iterator.");

            hpx::parallel::detail::sort<RandomIt>().call(hpx::execution::seq,
                first, last, HPX_MOVE(comp), hpx::identity_v);
        }

        template <typename ExPolicy, typename RandomIt,
            typename Comp = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<RandomIt> &&
                hpx::is_invocable_v<Comp,
                    hpx::traits::iter_value_t<RandomIt>,
                    hpx::traits::iter_value_t<RandomIt>
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, RandomIt first,
            RandomIt last, Comp comp = Comp()) HPX_PRE(first <= last)
        {
            static_assert(std::random_access_iterator<RandomIt>,
                "Requires a random access iterator.");

            return hpx::parallel::util::detail::algorithm_result<ExPolicy>::get(
                hpx::parallel::detail::sort<RandomIt>().call(
                    HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
                    hpx::identity_v));
        }
    } sort{};
}    // namespace hpx

#endif    // DOXYGEN
