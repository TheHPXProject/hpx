//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/algorithms/includes.hpp>
#include <hpx/parallel/datapar/set_intersection.hpp>

namespace hpx::parallel::detail {
    HPX_CXX_CORE_EXPORT template <typename Policy, typename I1, typename S1,
        typename I2, typename S2, typename Comp, typename P1, typename P2,
        typename Token = includes_no_cancellation>
        requires(hpx::is_vectorpack_execution_policy_v<Policy> &&
            sorted_prefix_simd_eligible<Policy, I1, S1, I2, S2, Comp, P1, P2>())
    constexpr bool hpx_invoke(sequential_includes_t<Policy>, I1 first1,
        S1 last1, I2 first2, S2 last2, Comp&& comp, P1&& proj1, P2&& proj2,
        Token const& tok = {})
    {
        if (std::is_constant_evaluated())
        {
            return sequential_includes(first1, last1, first2, last2,
                HPX_FORWARD(Comp, comp), HPX_FORWARD(P1, proj1),
                HPX_FORWARD(P2, proj2), tok);
        }

        using pack =
            traits::datapar_pack_t<traits::policy_datapar_packs_t<Policy>,
                std::iter_value_t<I1>>;
        while (first2 != last2)
        {
            if (tok.was_cancelled() || first1 == last1)
                return false;

            auto const key = *first2;
            if (*first1 < key)
            {
                skip_sorted_prefix<pack>(++first1, last1, key,
                    [&tok] { return !tok.was_cancelled(); });
                if (tok.was_cancelled() || first1 == last1)
                    return false;
            }
            if (key < *first1)
                return false;

            ++first1;
            ++first2;
        }
        return true;
    }
}    // namespace hpx::parallel::detail

#endif
