//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2021 Karame M.shokooh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_adjacent_difference_t
      : hpx::detail::tag_dispatch<sequential_adjacent_difference_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter, typename Op>
        static constexpr inline OutIter invoke_default(
            InIter first, Sent last, OutIter dest, Op&& op)
        {
            if (first == last)
                return dest;

            using value_t = typename std::iterator_traits<InIter>::value_type;
            value_t acc = *first;
            *dest = acc;
            while (++first != last)
            {
                value_t val = *first;
                *++dest = HPX_INVOKE(op, val, HPX_MOVE(acc));
                acc = HPX_MOVE(val);
            }
            return ++dest;
        }

        template <typename InIter, typename Sent, typename OutIter, typename Op,
            typename Value>
        static constexpr inline OutIter invoke_default(
            InIter first, Sent last, OutIter dest, Op&& op, Value&& previous)
        {
            using value_t = typename std::iterator_traits<InIter>::value_type;
            value_t acc = HPX_FORWARD(Value, previous);
            while (first != last)
            {
                value_t val = *first++;
                *dest++ = HPX_INVOKE(op, val, HPX_MOVE(acc));
                acc = HPX_MOVE(val);
            }
            return dest;
        }

        // A part of the parallel adjacent_difference: part_size iterations
        // of a zip_iterator of the current element, the element before it
        // and the destination.
        template <typename ZipIter, typename Op>
        static constexpr void invoke_default(
            ZipIter part_begin, std::size_t part_size, Op&& op)
        {
            // VS2015RC bails out when op is captured by ref
            util::loop_n<std::decay_t<ExPolicy>>(part_begin, part_size,
                [op = HPX_FORWARD(Op, op)](
                    auto&& it) mutable HPX_LAMBDA_FORCEINLINE {
                    using hpx::get;
                    get<2>(*it) = HPX_INVOKE(op, get<0>(*it), get<1>(*it));
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_adjacent_difference_t<policy_kind_t<ExPolicy>>
        sequential_adjacent_difference =
            sequential_adjacent_difference_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename Op>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr OutIter
    sequential_adjacent_difference(
        InIter first, Sent last, OutIter dest, Op&& op)
    {
        return sequential_adjacent_difference_t<policy_kind_t<ExPolicy>>{}(
            first, last, dest, HPX_FORWARD(Op, op));
    }

    template <typename ExPolicy, typename InIter, typename Sent,
        typename OutIter, typename Op, typename Value>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr OutIter
    sequential_adjacent_difference(
        InIter first, Sent last, OutIter dest, Op&& op, Value&& previous)
    {
        return sequential_adjacent_difference_t<policy_kind_t<ExPolicy>>{}(
            first, last, dest, HPX_FORWARD(Op, op),
            HPX_FORWARD(Value, previous));
    }

    template <typename ExPolicy, typename ZipIter, typename Op>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr void
    sequential_adjacent_difference(
        ZipIter part_begin, std::size_t part_size, Op&& op)
    {
        sequential_adjacent_difference_t<policy_kind_t<ExPolicy>>{}(
            part_begin, part_size, HPX_FORWARD(Op, op));
    }
#endif

}    // namespace hpx::parallel::detail
