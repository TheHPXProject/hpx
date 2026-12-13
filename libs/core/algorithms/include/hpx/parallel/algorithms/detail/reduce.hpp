//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    // Whether the sequential reduce may add blocks of 4 elements first, so
    // that the additions don't all wait for each other (as std::reduce in
    // libstdc++ does). This is done only for a plain + on floating point
    // values that are already of the type of init, so that the result can't
    // change other than by the order of the additions, which reduce allows.
    // Integers keep the plain loop: in another order, adding signed integers
    // could overflow where the plain loop doesn't.
    template <typename T, typename Reduce, typename Arg>
    inline constexpr bool reduce_in_blocks = std::is_floating_point_v<T> &&
        std::is_same_v<std::remove_cvref_t<Arg>, T> &&
        (std::is_same_v<std::decay_t<Reduce>, std::plus<>> ||
            std::is_same_v<std::decay_t<Reduce>, std::plus<T>> ||
            std::is_same_v<std::decay_t<Reduce>, hpx::parallel::detail::plus>);

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_t final
      : hpx::detail::tag_dispatch<sequential_reduce_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIterB, typename InIterE, typename T,
            typename Reduce>
        static constexpr T invoke_default(
            ExPolicy&&, InIterB first, InIterE last, T init, Reduce&& r)
        {
            if constexpr (std::random_access_iterator<InIterB> &&
                std::sized_sentinel_for<InIterE, InIterB> &&
                reduce_in_blocks<T, Reduce, std::iter_reference_t<InIterB>>)
            {
                while (last - first >= 4)
                {
                    T v1 = first[0] + first[1];
                    T v2 = first[2] + first[3];
                    init = init + (v1 + v2);
                    first += 4;
                }
            }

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
        static constexpr auto invoke_default(ExPolicy&&, Iter first, Sent last,
            T init, Reduce&& r, Convert&& conv)
        {
            // conv gets each element the same way as in the loop after this
            // one: as auto const& bound to *it
            using element_ref =
                std::remove_reference_t<std::iter_reference_t<Iter>> const&;

            if constexpr (std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                hpx::is_invocable_v<Convert&, element_ref>)
            {
                if constexpr (reduce_in_blocks<T, Reduce,
                                  hpx::util::invoke_result_t<Convert&,
                                      element_ref>>)
                {
                    while (last - first >= 4)
                    {
                        element_ref e0 = first[0];
                        element_ref e1 = first[1];
                        element_ref e2 = first[2];
                        element_ref e3 = first[3];
                        T v1 = HPX_INVOKE(conv, e0) + HPX_INVOKE(conv, e1);
                        T v2 = HPX_INVOKE(conv, e2) + HPX_INVOKE(conv, e3);
                        init = init + (v1 + v2);
                        first += 4;
                    }
                }
            }

            util::loop_ind<std::decay_t<ExPolicy>>(
                first, last, [&init, &r, &conv](auto const& v) mutable {
                    init = HPX_INVOKE(r, init, HPX_INVOKE(conv, v));
                });
            return init;
        }

        template <typename T, typename Iter, typename Reduce, typename Convert>
        static constexpr auto invoke_default(Iter part_begin,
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
            if constexpr (std::random_access_iterator<Iter1> &&
                std::random_access_iterator<Iter2> &&
                std::sized_sentinel_for<Sent, Iter1> &&
                hpx::is_invocable_v<Convert&, std::iter_reference_t<Iter1>,
                    std::iter_reference_t<Iter2>>)
            {
                if constexpr (reduce_in_blocks<T, Reduce,
                                  hpx::util::invoke_result_t<Convert&,
                                      std::iter_reference_t<Iter1>,
                                      std::iter_reference_t<Iter2>>>)
                {
                    while (last1 - first1 >= 4)
                    {
                        T v1 = HPX_INVOKE(conv, first1[0], first2[0]) +
                            HPX_INVOKE(conv, first1[1], first2[1]);
                        T v2 = HPX_INVOKE(conv, first1[2], first2[2]) +
                            HPX_INVOKE(conv, first1[3], first2[3]);
                        init = init + (v1 + v2);
                        first1 += 4;
                        first2 += 4;
                    }
                }
            }

            util::loop2<ExPolicy>(first1, last1, first2,
                [&init, &r, &conv](Iter1 it1, Iter2 it2) mutable {
                    init = HPX_INVOKE(r, init, HPX_INVOKE(conv, *it1, *it2));
                });
            return init;
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_t<ExPolicy> sequential_reduce =
        sequential_reduce_t<ExPolicy>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce(Args&&... args)
    {
        return sequential_reduce_t<ExPolicy>{}(std::forward<Args>(args)...);
    }
#endif

}    // namespace hpx::parallel::detail
