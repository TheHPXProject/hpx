//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/algorithms/set_difference.hpp>
#include <hpx/parallel/datapar/set_intersection.hpp>

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename Pack, bool UseSimd = true,
        typename I1, typename S1, typename I2, typename S2, typename Out>
    constexpr util::in_out_result<I1, Out> guarded_set_difference(
        I1 first1, S1 last1, I2 first2, S2 last2, Out dest)
    {
        while (first1 != last1 && first2 != last2)
        {
            auto const key1 = *first1;
            auto const key2 = *first2;
            if (key1 < key2)
            {
                *dest++ = *first1++;
                auto const begin = first1;
                skip_sorted_prefix<Pack, UseSimd>(first1, last1, key2);
                if (begin != first1)
                {
                    dest = util::copy(begin, first1, dest).out;
                }
            }
            else if (key2 < key1)
            {
                skip_sorted_prefix<Pack, UseSimd>(++first2, last2, key1);
            }
            else
            {
                ++first1;
                ++first2;
            }
        }
        return util::copy(first1, last1, dest);
    }

    HPX_CXX_CORE_EXPORT template <typename Policy, typename I1, typename S1,
        typename I2, typename S2, typename Out, typename Comp, typename P1,
        typename P2>
        requires(hpx::is_vectorpack_execution_policy_v<Policy> &&
            set_intersection_simd_eligible<Policy, I1, S1, I2, S2, Comp, P1,
                P2>())
    constexpr util::in_out_result<I1, Out> hpx_invoke(
        sequential_set_difference_t<Policy>, I1 first1, S1 last1, I2 first2,
        S2 last2, Out dest, Comp&& comp, P1&& proj1, P2&& proj2)
    {
        if (std::is_constant_evaluated())
        {
            return sequential_set_difference_t<Policy>::invoke_default(first1,
                last1, first2, last2, dest, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(P1, proj1), HPX_FORWARD(P2, proj2));
        }
        using pack =
            traits::datapar_pack_t<traits::policy_datapar_packs_t<Policy>,
                std::iter_value_t<I1>>;
        return guarded_set_difference<pack>(first1, last1, first2, last2, dest);
    }
}    // namespace hpx::parallel::detail

#endif
