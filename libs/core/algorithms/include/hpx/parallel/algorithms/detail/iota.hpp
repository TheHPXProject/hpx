//  Copyright (c) 2026 Anfsity
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <concepts>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Sent, typename T>
    constexpr FwdIter sequential_iota_helper(FwdIter first, Sent last, T& value)
    {
        for (; first != last; ++first)
        {
            *first = value;
            ++value;
        }
        return first;
    }

    HPX_CXX_CORE_EXPORT struct sequential_iota_t
      : hpx::detail::tag_dispatch<sequential_iota_t, hpx::detail::no_base>
    {
        template <typename ExPolicy, typename FwdIter, typename Sent,
            typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr FwdIter invoke_default(
            ExPolicy&&, FwdIter first, Sent last, T& value)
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

    HPX_CXX_CORE_EXPORT template <typename Iter>
    struct iota : public algorithm<iota<Iter>, Iter>
    {
        constexpr iota() noexcept
          : algorithm<iota<Iter>, Iter>("iota")
        {
        }

        // sequential
        template <typename Expolicy, std::input_or_output_iterator FwdIter,
            std::sentinel_for<FwdIter> Sent, std::weakly_incrementable T>
            requires(std::indirectly_writable<FwdIter, T const&>)
        static FwdIter sequential(
            Expolicy&& policy, FwdIter first, Sent last, T value)
        {
            return sequential_iota(
                HPX_FORWARD(Expolicy, policy), first, last, value);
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

                auto f = [&]() {
                    if constexpr (hpx::is_vectorpack_execution_policy_v<
                                      std::decay_t<Expolicy>>)
                    {
                        // The SIMD kernel writes packs without loading
                        // existing output values.
                        return [value, policy](FwdIter part_begin,
                                   std::size_t part_size,
                                   std::size_t global_index) {
                            T cur_value = static_cast<T>(value +
                                static_cast<std::iter_difference_t<FwdIter>>(
                                    global_index));

                            return sequential_iota(policy, part_begin,
                                part_begin +
                                    static_cast<
                                        std::iter_difference_t<FwdIter>>(
                                        part_size),
                                cur_value);
                        };
                    }
                    else
                    {
                        return [value](FwdIter part_begin,
                                   std::size_t part_size,
                                   std::size_t global_index) {
                            T cur_value = static_cast<T>(value +
                                static_cast<std::iter_difference_t<FwdIter>>(
                                    global_index));

                            return util::const_loop_n<std::decay_t<Expolicy>>(
                                part_begin, part_size,
                                [&cur_value](
                                    FwdIter it) { *it = cur_value++; });
                        };
                    }
                }();

                // an iteration assigns an element and increments the value:
                // the run time of writing the element if both are builtin, not
                // known otherwise
                auto const size = [] {
                    if constexpr (hpx::traits::detail::builtin_operand<T>)
                    {
                        return util::detail::element_access_size<1, FwdIter>();
                    }
                    else
                    {
                        return hpx::threads::task_size_and_time{};
                    }
                }();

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
