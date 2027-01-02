//  Copyright (c) 2027 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/scan_by_key.hpp
/// \page hpx::experimental::inclusive_scan_by_key, hpx::experimental::exclusive_scan_by_key
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx { namespace experimental {
    // clang-format off
    /// Scans each group of consecutive equal keys in [key_first, key_last) on
    /// its own: the element of \a dest for a key is the generalized sum of
    /// the values of the group up to and including the one of that key.
    ///
    /// \note   Complexity: O(\a key_last - \a key_first) applications of
    ///         \a comp and \a op.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param key_first    Refers to the beginning of the sequence of keys.
    /// \param key_last     Refers to the end of the sequence of keys.
    /// \param value_first  Refers to the beginning of the sequence of values,
    ///                     one for each key.
    /// \param dest         Refers to the beginning of the destination range.
    ///                     It may be the same as \a key_first or
    ///                     \a value_first, but must not overlap the input
    ///                     otherwise.
    /// \param comp         Returns whether two consecutive keys are equal.
    /// \param op           The associative operation that combines two values.
    ///
    /// \returns  The end of the destination range, as a \a hpx::future if the
    ///           execution policy is a task policy.
    ///
    template <typename ExPolicy, typename RanIter1, typename RanIter2,
        typename RanIter3, typename Compare = std::equal_to<>,
        typename Op = std::plus<>>
    typename util::detail::algorithm_result<ExPolicy, RanIter3>::type
    inclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest,
        Compare comp = Compare(), Op op = Op());

    /// Same as above, executed sequentially in the calling thread.
    template <typename RanIter1, typename RanIter2, typename RanIter3,
        typename Compare = std::equal_to<>, typename Op = std::plus<>>
    RanIter3 inclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest, Compare comp = Compare(),
        Op op = Op());

    /// Scans each group of consecutive equal keys in [key_first, key_last) on
    /// its own: the element of \a dest for a key is the generalized sum of
    /// \a init and the values of the group before the one of that key.
    ///
    /// \note   Complexity: O(\a key_last - \a key_first) applications of
    ///         \a comp and \a op.
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param key_first    Refers to the beginning of the sequence of keys.
    /// \param key_last     Refers to the end of the sequence of keys.
    /// \param value_first  Refers to the beginning of the sequence of values,
    ///                     one for each key.
    /// \param dest         Refers to the beginning of the destination range.
    ///                     It may be the same as \a key_first or
    ///                     \a value_first, but must not overlap the input
    ///                     otherwise.
    /// \param init         The initial value of each group.
    /// \param comp         Returns whether two consecutive keys are equal.
    /// \param op           The associative operation that combines two values.
    ///
    /// \returns  The end of the destination range, as a \a hpx::future if the
    ///           execution policy is a task policy.
    ///
    template <typename ExPolicy, typename RanIter1, typename RanIter2,
        typename RanIter3, typename T, typename Compare = std::equal_to<>,
        typename Op = std::plus<>>
    typename util::detail::algorithm_result<ExPolicy, RanIter3>::type
    exclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest, T init,
        Compare comp = Compare(), Op op = Op());

    /// Same as above, with a value-initialized value of the type of the input
    /// values as the initial value of each group, and \a std::equal_to and
    /// \a std::plus.
    template <typename ExPolicy, typename RanIter1, typename RanIter2,
        typename RanIter3>
    typename util::detail::algorithm_result<ExPolicy, RanIter3>::type
    exclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest);

    /// Same as above, executed sequentially in the calling thread.
    template <typename RanIter1, typename RanIter2, typename RanIter3,
        typename T, typename Compare = std::equal_to<>,
        typename Op = std::plus<>>
    RanIter3 exclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest, T init, Compare comp = Compare(),
        Op op = Op());

    /// Same as above, executed sequentially in the calling thread.
    template <typename RanIter1, typename RanIter2, typename RanIter3>
    RanIter3 exclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest);
    // clang-format on
}}    // namespace hpx::experimental

#else

#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/scan_partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    /// \cond NOINTERNAL

    // What a chunk hands to the next one: the sum of the group of keys that
    // goes on there, or no sum if a new group starts there. complete says
    // whether the sum has all values of its group, those of the chunks before
    // included.
    template <typename T>
    struct scan_by_key_sum
    {
        std::optional<T> sum;
        bool complete = true;
    };

    // The initial value of each group of an inclusive scan.
    struct no_scan_by_key_init
    {
    };

    // The scan of a chunk. The initial value is that of each group. The keys and
    // values are read before the element of dest is written, which may be one of
    // them.
    template <typename T, typename Init, typename Keys, typename Values,
        typename Dest, typename Compare, typename Op>
    struct scan_by_key_chunk
    {
        static constexpr bool Exclusive =
            !std::is_same_v<Init, no_scan_by_key_init>;

        using value_type = T;
        using sum_type = scan_by_key_sum<T>;
        using key_type = hpx::traits::iter_value_t<Keys>;

        // Whether op adds numbers. Adding -0.0 (0 for integers) doesn't change
        // any of them, 0.0 would change -0.0.
        static constexpr bool adds_numbers = std::is_arithmetic_v<T> &&
            hpx::traits::binary_operation_of_v<Op, T> ==
                hpx::traits::binary_operation::plus;

        Keys keys;
        Values values;
        Dest dest;
        std::size_t count;
        Init init;
        Compare comp;
        Op op;

        // The size of an iteration that scans an element: that of op, or of
        // comp if it takes longer, unknown if one of the two is.
        template <typename ExPolicy>
        [[nodiscard]] hpx::threads::task_size_and_time iteration_size() const
        {
            auto const access_keys = detail::reads(keys, count != 0);
            auto const comparison = task_size_of_iteration<ExPolicy,
                key_type const&, key_type const&>(
                iteration_factors::memory_bound, comp, access_keys);
            auto const scan = task_size_of_iteration<ExPolicy, T&, T&>(
                iteration_factors::scan_by_key_chain, op, access_keys,
                detail::reads(values, count != 0), detail::writes(dest));
            if (scan.size == hpx::threads::task_size::unknown)
            {
                return scan;
            }
            return comparison.size == hpx::threads::task_size::unknown ||
                    comparison.size > scan.size ?
                comparison :
                scan;
        }

        // Step 1: the last group of the chunk, from its end to its start. It
        // isn't needed if the next chunk starts a new group.
        sum_type operator()(std::size_t const first, std::size_t const size)
        {
            std::size_t i = first + size;
            if (i == count || !HPX_INVOKE(comp, keys[i - 1], keys[i]))
            {
                return {};
            }

            --i;
            T sum = values[i];
            for (/**/; i != first; --i)
            {
                if (!HPX_INVOKE(comp, keys[i - 1], keys[i]))
                {
                    if constexpr (Exclusive)
                    {
                        sum = T(HPX_INVOKE(op, init, HPX_MOVE(sum)));
                    }
                    return {HPX_MOVE(sum), true};
                }
                sum = T(HPX_INVOKE(op, T(values[i - 1]), HPX_MOVE(sum)));
            }
            return {HPX_MOVE(sum), false};
        }

        // All steps at once, for a chunk that runs while no other one does.
        sum_type operator()(std::size_t const first, std::size_t const size,
            sum_type const& start)
        {
            std::size_t const last = first + size;
            bool const ends_group =
                last == count || !HPX_INVOKE(comp, keys[last - 1], keys[last]);
            T sum = scan(first, size, start, !ends_group);
            if (ends_group)
            {
                return {};
            }
            return {HPX_MOVE(sum), true};
        }

        // Step 3: scan the chunk from the sum of the chunks before it. Doesn't
        // read the keys of other chunks, which may have been overwritten.
        // Returns the sum for the next chunk if the last group goes on there.
        T scan(std::size_t const first, std::size_t const size,
            sum_type const& start, bool const goes_on = false)
        {
            std::size_t const last = first + size;
            std::size_t i = first;
            key_type key = keys[i];
            T value = values[i];
            T sum = [&]() -> T {
                if constexpr (Exclusive)
                {
                    return start.sum ? *start.sum : init;
                }
                else
                {
                    return start.sum ? T(HPX_INVOKE(op, *start.sum, value)) :
                                       value;
                }
            }();

            while (true)
            {
                dest[i] = sum;
                if (++i == last)
                {
                    if constexpr (Exclusive)
                    {
                        if (goes_on)
                        {
                            return T(
                                HPX_INVOKE(op, HPX_MOVE(sum), HPX_MOVE(value)));
                        }
                    }
                    return sum;
                }

                key_type next = keys[i];
                T next_value = values[i];
                bool const same = HPX_INVOKE(comp, key, next);
                key = HPX_MOVE(next);
                sum = next_sum(same, HPX_MOVE(sum), value, next_value);
                value = HPX_MOVE(next_value);
            }
        }

    private:
        // The sum for the next element, same tells whether it is in the group of
        // the current one. op is not called for values of different groups.
        T next_sum(bool const same, T sum, [[maybe_unused]] T& value,
            [[maybe_unused]] T const& next_value)
        {
            if constexpr (adds_numbers)
            {
                // The ends of short groups can't be predicted: no branch.
                constexpr T nothing = static_cast<T>(-0.0);
                if constexpr (Exclusive)
                {
                    return T(HPX_INVOKE(
                        op, same ? sum : init, same ? value : nothing));
                }
                else
                {
                    return T(HPX_INVOKE(op, same ? sum : nothing, next_value));
                }
            }
            else if constexpr (Exclusive)
            {
                return same ?
                    T(HPX_INVOKE(op, HPX_MOVE(sum), HPX_MOVE(value))) :
                    init;
            }
            else
            {
                return same ? T(HPX_INVOKE(op, HPX_MOVE(sum), next_value)) :
                              next_value;
            }
        }
    };

    // Step 2: the sum after two neighboring chunks.
    template <typename T, typename Init, typename Op>
    struct combine_scan_by_key_sums
    {
        Init init;
        Op op;

        scan_by_key_sum<T> operator()(
            scan_by_key_sum<T> const& lhs, scan_by_key_sum<T> const& rhs)
        {
            if (rhs.complete)
            {
                return rhs;
            }
            if (lhs.sum)
            {
                return {T(HPX_INVOKE(op, *lhs.sum, *rhs.sum)), true};
            }
            if constexpr (std::is_same_v<Init, no_scan_by_key_init>)
            {
                return {rhs.sum, true};
            }
            else
            {
                return {T(HPX_INVOKE(op, init, *rhs.sum)), true};
            }
        }
    };

    template <typename Dest, bool Exclusive>
    struct scan_by_key : public algorithm<scan_by_key<Dest, Exclusive>, Dest>
    {
        static constexpr written_elements writes = written_elements::result;

        constexpr scan_by_key() noexcept
          : algorithm<scan_by_key, Dest>("scan_by_key")
        {
        }

        template <typename ExPolicy, typename Chunk>
        static Dest sequential(ExPolicy, std::size_t const count, Chunk chunk)
        {
            if (count != 0)
            {
                chunk(0, count, typename Chunk::sum_type{});
            }
            return std::next(chunk.dest, count);
        }

        template <typename ExPolicy, typename Chunk>
        static decltype(auto) parallel(
            ExPolicy&& policy, std::size_t const count, Chunk chunk)
        {
            using sum_type = typename Chunk::sum_type;
            Dest const last = std::next(chunk.dest, count);
            if constexpr (!hpx::execution_policy_has_scheduler_executor_v<
                              ExPolicy>)
            {
                if (count == 0)
                {
                    return util::detail::algorithm_result<ExPolicy, Dest>::get(
                        Dest(last));
                }
            }

            using hpx::threads::detail::with_task_size;
            auto const size =
                chunk.template iteration_size<std::decay_t<ExPolicy>>();
            auto combine = combine_scan_by_key_sums<typename Chunk::value_type,
                decltype(chunk.init), decltype(chunk.op)>{chunk.init, chunk.op};
            return util::scan_partitioner<ExPolicy, Dest, sum_type>::call(
                HPX_FORWARD(ExPolicy, policy),
                hpx::util::counting_iterator<std::size_t>(0), count, sum_type{},
                // a start value is only given if the chunk is scanned from it
                with_task_size(
                    [chunk](auto const part, std::size_t const part_size,
                        auto const&... start) mutable {
                        return chunk(*part, part_size, start...);
                    },
                    size),
                HPX_MOVE(combine),
                with_task_size(
                    [chunk](auto const part, std::size_t const part_size,
                        sum_type const& start) mutable {
                        chunk.scan(*part, part_size, start);
                    },
                    size),
                [last](std::vector<sum_type>&&,
                    std::vector<hpx::future<void>>&&) { return last; });
        }
    };
    /// \endcond
}    // namespace hpx::parallel::detail

namespace hpx::experimental {

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RanIter1,
        typename RanIter2, typename RanIter3,
        typename Compare = std::equal_to<>, typename Op = std::plus<>>
    // clang-format off
        requires (
            hpx::is_execution_policy_v<ExPolicy> &&
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    decltype(auto) inclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest,
        Compare comp = Compare(), Op op = Op())
    {
        using T = hpx::traits::iter_value_t<RanIter2>;
        auto const count = static_cast<std::size_t>(key_last - key_first);
        return hpx::parallel::detail::scan_by_key<RanIter3, false>().call(
            HPX_FORWARD(ExPolicy, policy), count,
            hpx::parallel::detail::scan_by_key_chunk<T,
                hpx::parallel::detail::no_scan_by_key_init, RanIter1, RanIter2,
                RanIter3, Compare, Op>{key_first, value_first, dest, count,
                hpx::parallel::detail::no_scan_by_key_init{}, HPX_MOVE(comp),
                HPX_MOVE(op)});
    }

    HPX_CXX_CORE_EXPORT template <typename RanIter1, typename RanIter2,
        typename RanIter3, typename Compare = std::equal_to<>,
        typename Op = std::plus<>>
    // clang-format off
        requires (
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    RanIter3 inclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest, Compare comp = Compare(),
        Op op = Op())
    {
        return hpx::experimental::inclusive_scan_by_key(hpx::execution::seq,
            key_first, key_last, value_first, dest, HPX_MOVE(comp),
            HPX_MOVE(op));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RanIter1,
        typename RanIter2, typename RanIter3, typename T,
        typename Compare = std::equal_to<>, typename Op = std::plus<>>
    // clang-format off
        requires (
            hpx::is_execution_policy_v<ExPolicy> &&
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    decltype(auto) exclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest, T init,
        Compare comp = Compare(), Op op = Op())
    {
        auto const count = static_cast<std::size_t>(key_last - key_first);
        return hpx::parallel::detail::scan_by_key<RanIter3, true>().call(
            HPX_FORWARD(ExPolicy, policy), count,
            hpx::parallel::detail::scan_by_key_chunk<T, T, RanIter1, RanIter2,
                RanIter3, Compare, Op>{key_first, value_first, dest, count,
                HPX_MOVE(init), HPX_MOVE(comp), HPX_MOVE(op)});
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename RanIter1,
        typename RanIter2, typename RanIter3>
    // clang-format off
        requires (
            hpx::is_execution_policy_v<ExPolicy> &&
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    decltype(auto) exclusive_scan_by_key(ExPolicy&& policy, RanIter1 key_first,
        RanIter1 key_last, RanIter2 value_first, RanIter3 dest)
    {
        return hpx::experimental::exclusive_scan_by_key(
            HPX_FORWARD(ExPolicy, policy), key_first, key_last, value_first,
            dest, hpx::traits::iter_value_t<RanIter2>{});
    }

    HPX_CXX_CORE_EXPORT template <typename RanIter1, typename RanIter2,
        typename RanIter3, typename T, typename Compare = std::equal_to<>,
        typename Op = std::plus<>>
    // clang-format off
        requires (
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    RanIter3 exclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest, T init, Compare comp = Compare(),
        Op op = Op())
    {
        return hpx::experimental::exclusive_scan_by_key(hpx::execution::seq,
            key_first, key_last, value_first, dest, HPX_MOVE(init),
            HPX_MOVE(comp), HPX_MOVE(op));
    }

    HPX_CXX_CORE_EXPORT template <typename RanIter1, typename RanIter2,
        typename RanIter3>
    // clang-format off
        requires (
            std::random_access_iterator<RanIter1> &&
            std::random_access_iterator<RanIter2> &&
            std::random_access_iterator<RanIter3>
        )
    // clang-format on
    RanIter3 exclusive_scan_by_key(RanIter1 key_first, RanIter1 key_last,
        RanIter2 value_first, RanIter3 dest)
    {
        return hpx::experimental::exclusive_scan_by_key(
            hpx::execution::seq, key_first, key_last, value_first, dest);
    }
}    // namespace hpx::experimental

#endif
