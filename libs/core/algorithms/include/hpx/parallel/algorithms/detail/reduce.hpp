//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The sequential dispatch point of reduce and transform_reduce, a template
    // on the kind of the policy only (see policy_kind_t): it reduces a range,
    // given by its end or by its number of elements, the results of a
    // conversion of its elements, or those of a conversion of the elements of
    // two ranges.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_t final
      : hpx::detail::tag_dispatch<sequential_reduce_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIterB, typename InIterE, typename T,
            typename Reduce>
        static constexpr T invoke_default(
            InIterB first, InIterE last, T init, Reduce&& r)
        {
            util::loop_ind<ExPolicy>(
                first, last, [&init, &r](auto const& v) mutable {
                    init = HPX_INVOKE(r, init, v);
                });
            return init;
        }

        template <typename T, typename FwdIterB, typename Reduce>
        static constexpr T invoke_default(
            FwdIterB part_begin, std::size_t part_size, T init, Reduce r)
        {
            util::loop_n_ind<ExPolicy>(
                part_begin, part_size, [&init, &r](auto const& v) mutable {
                    init = HPX_INVOKE(r, init, v);
                });
            return init;
        }

        template <typename Iter, typename Sent, typename T, typename Reduce,
            typename Convert>
        static constexpr T invoke_default(
            Iter first, Sent last, T init, Reduce&& r, Convert&& conv)
        {
            util::loop_ind<ExPolicy>(
                first, last, [&init, &r, &conv](auto const& v) mutable {
                    init = HPX_INVOKE(r, init, HPX_INVOKE(conv, v));
                });
            return init;
        }

        template <typename T, typename Iter, typename Reduce, typename Convert>
        static constexpr T invoke_default(Iter part_begin,
            std::size_t part_size, T init, Reduce r, Convert conv)
        {
            util::loop_n_ind<ExPolicy>(part_begin, part_size,
                [&init, &r, &conv](auto const& v) mutable {
                    init = HPX_INVOKE(r, init, HPX_INVOKE(conv, v));
                });
            return init;
        }

        template <typename Iter1, typename Sent, typename Iter2, typename T,
            typename Reduce, typename Convert>
        static constexpr T invoke_default(Iter1 first1, Sent last1,
            Iter2 first2, T init, Reduce&& r, Convert&& conv)
        {
            util::loop2<ExPolicy>(first1, last1, first2,
                [&init, &r, &conv](Iter1 it1, Iter2 it2) mutable {
                    init = HPX_INVOKE(r, init, HPX_INVOKE(conv, *it1, *it2));
                });
            return init;
        }
    };

    // The cost of an iteration of the loops above (see parts_iteration_cost).
    template <typename Kind, typename Iter, typename T, typename Reduce>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter, T, Reduce>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce<T>;
    };

    template <typename Kind, typename Iter, typename T, typename Reduce,
        typename Convert>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter, T, Reduce,
        Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce<T>;
    };

    template <typename Kind, typename Iter1, typename Iter2, typename T,
        typename Reduce, typename Convert>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter1, Iter2, T,
        Reduce, Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::transform_reduce_binary<T>;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_t<policy_kind_t<ExPolicy>>
        sequential_reduce = sequential_reduce_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce(Args&&... args)
    {
        return sequential_reduce_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    // The loop bodies of the parallel reduce and transform_reduce: they reduce
    // a part, starting with its first element, as the sequential algorithm
    // does for the policy. Types of their own, so that the number of elements
    // a call of the functions handles can be given for the implementations of
    // the dispatch point that process several at once (see elements_per_call).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
        typename Reduce, typename Convert = hpx::identity>
    struct reduce_iteration
    {
        HPX_NO_UNIQUE_ADDRESS Reduce r_;
        HPX_NO_UNIQUE_ADDRESS Convert conv_;

        template <typename Iter>
        T operator()(Iter part_begin, std::size_t part_size)
        {
            // accumulate in T, not in the type conv_ returns (sign extension
            // into T is intended)
            if constexpr (std::is_same_v<Convert, hpx::identity>)
            {
                // NOLINTNEXTLINE(bugprone-signed-char-misuse)
                T val = *part_begin;
                return sequential_reduce<ExPolicy>(
                    ++part_begin, --part_size, HPX_MOVE(val), r_);
            }
            else
            {
                // NOLINTNEXTLINE(bugprone-signed-char-misuse)
                T val = HPX_INVOKE(conv_, *part_begin);
                return sequential_reduce<ExPolicy>(
                    ++part_begin, --part_size, HPX_MOVE(val), r_, conv_);
            }
        }
    };

    // The same for two ranges, part_begin is a zip_iterator of them.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
        typename Reduce, typename Convert>
    struct reduce_binary_iteration
    {
        HPX_NO_UNIQUE_ADDRESS Reduce r_;
        HPX_NO_UNIQUE_ADDRESS Convert conv_;

        template <typename ZipIter>
        T operator()(ZipIter part_begin, std::size_t part_size)
        {
            auto iters = part_begin.get_iterator_tuple();
            auto it1 = hpx::get<0>(iters);
            auto it2 = hpx::get<1>(iters);

            auto last = it1;
            std::advance(last, part_size);

            // NOLINTNEXTLINE(bugprone-signed-char-misuse)
            T val = HPX_INVOKE(conv_, *it1, *it2);
            ++it1;
            ++it2;

            return sequential_reduce<ExPolicy>(
                it1, last, it2, HPX_MOVE(val), r_, conv_);
        }
    };
}    // namespace hpx::parallel::detail
