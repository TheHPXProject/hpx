//  Copyright (c) 2026 Anfsity
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Sent, typename T>
    constexpr FwdIter sequential_iota_helper(FwdIter first, Sent last, T& value)
    {
        for (; first != last; ++first)
        {
            // NOLINTNEXTLINE(bugprone-signed-char-misuse)
            *first = value;
            ++value;
        }
        return first;
    }

    HPX_CXX_CORE_EXPORT struct sequential_iota_t final
    {
        template <typename ExPolicy, typename FwdIter, typename Sent,
            typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr FwdIter operator()(
            ExPolicy&&, FwdIter first, Sent last, T& value) const
        {
            return sequential_iota_helper(first, last, value);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT inline constexpr sequential_iota_t sequential_iota =
        sequential_iota_t{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Sent, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_iota(
        ExPolicy&& policy, FwdIter first, Sent last, T& value)
    {
        return sequential_iota_t{}(
            HPX_FORWARD(ExPolicy, policy), first, last, value);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Assigns count consecutive values, starting at value, to the elements at
    // first: the sequential iota of a range of known size and the loop body of
    // the parallel iota. The dispatch point is a template on the kind of the
    // policy only (see policy_kind_t).
    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename T>
    constexpr FwdIter sequential_iota_n_helper(
        FwdIter first, std::size_t count, T value)
    {
        // (the ranges algorithm, as an iterator of a sized range need not
        // have an iterator_category)
        return std::ranges::for_each_n(first,
            static_cast<std::iter_difference_t<FwdIter>>(count),
            [&value](auto&& element) {
                // (a signed char value assigned to a wider element is what
                // iota specifies)
                // NOLINTNEXTLINE(bugprone-signed-char-misuse)
                element = std::as_const(value);
                ++value;
            })
            .in;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_iota_n_t final
      : hpx::detail::tag_dispatch<sequential_iota_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename FwdIter, typename T>
        static constexpr FwdIter invoke_default(
            FwdIter first, std::size_t count, T value)
        {
            return sequential_iota_n_helper(first, count, HPX_MOVE(value));
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_iota_n_t<policy_kind_t<ExPolicy>>
        sequential_iota_n = sequential_iota_n_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_iota_n(
        FwdIter first, std::size_t count, T value)
    {
        return sequential_iota_n_t<policy_kind_t<ExPolicy>>{}(
            first, count, HPX_MOVE(value));
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The chunk function of hpx::iota: fills a part with consecutive values,
    // starting at the value plus the index of the part's first element. A
    // named type, so that executors can recognize the chunks.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename T>
    struct iota_iteration
    {
        using execution_policy_type = ExPolicy;

        T value_;

        auto operator()(FwdIter part_begin, std::size_t part_size,
            std::size_t global_index) const
        {
            T cur_value = static_cast<T>(value_ +
                static_cast<std::iter_difference_t<FwdIter>>(global_index));
            return sequential_iota_n<ExPolicy>(
                part_begin, part_size, HPX_MOVE(cur_value));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iter>
    struct iota : public algorithm<iota<Iter>, Iter>
    {
        static constexpr written_elements writes = written_elements::arguments;

        constexpr iota() noexcept
          : algorithm<iota<Iter>, Iter>("iota")
        {
        }

        // sequential
        template <typename Expolicy, std::input_or_output_iterator FwdIter,
            std::sentinel_for<FwdIter> Sent, std::weakly_incrementable T>
            requires(std::indirectly_writable<FwdIter, T const&>)
        static FwdIter sequential([[maybe_unused]] Expolicy&& policy,
            FwdIter first, Sent last, T value)
        {
            // a range of known size goes through the dispatch point of the
            // loop body
            if constexpr (std::forward_iterator<FwdIter> &&
                std::sized_sentinel_for<Sent, FwdIter>)
            {
                return sequential_iota_n<std::decay_t<Expolicy>>(first,
                    static_cast<std::size_t>(last - first), HPX_MOVE(value));
            }
            else
            {
                return sequential_iota(
                    HPX_FORWARD(Expolicy, policy), first, last, value);
            }
        }

        // parallel
        template <typename Expolicy, std::forward_iterator FwdIter,
            std::sentinel_for<FwdIter> Sent, std::weakly_incrementable T>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<std::decay_t<Expolicy>> &&
                std::indirectly_writable<FwdIter, T const&>
            )
        // clang-format on
        static auto parallel(
            Expolicy&& policy, FwdIter first, Sent last, T value)
        {
            constexpr bool is_parallel_iota_compatible =
                std::random_access_iterator<FwdIter> &&
                requires(T t, std::iter_difference_t<FwdIter> d) {
                    { t + d } -> std::convertible_to<T>;
                };

            if constexpr (is_parallel_iota_compatible)
            {
                auto dist = hpx::parallel::detail::distance(first, last);

                auto f =
                    iota_iteration<std::decay_t<Expolicy>, FwdIter, T>{value};

                // an iteration assigns an element and increments the value:
                // the run time of writing the element if both are builtin, not
                // known otherwise, unless the cost of the loop gives it
                auto const size = task_size_with_cost(
                    parts_iteration_cost_v<
                        sequential_iota_n_t<policy_kind_t<Expolicy>>, FwdIter,
                        T>,
                    [] {
                        if constexpr (hpx::traits::detail::builtin_operand<T>)
                        {
                            return util::detail::element_access_size<1,
                                FwdIter>();
                        }
                        else
                        {
                            return hpx::threads::task_size_and_time{};
                        }
                    }());

                return util::partitioner<Expolicy, FwdIter,
                    FwdIter>::call_with_index(HPX_FORWARD(Expolicy, policy),
                    first, dist, 1,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f), size),
                    [last = first + dist](auto&&) { return last; });
            }
            else
            {
                return sequential_iota(
                    HPX_FORWARD(Expolicy, policy), first, last, value);
            }
        }
    };

}    // namespace hpx::parallel::detail
