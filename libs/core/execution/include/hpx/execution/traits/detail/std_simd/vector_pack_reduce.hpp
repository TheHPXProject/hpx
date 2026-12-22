//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_reduce.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // std::simd::reduce applies the operation to packs (of every width down
    // to one lane); an operation on elements only (such as a lambda taking T)
    // is applied to the lanes one at a time instead.
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi, typename Reduce>
    HPX_HOST_DEVICE HPX_FORCEINLINE T reduce(
        Reduce r, std::simd::basic_vec<T, Abi> const& val) noexcept
    {
        using one_lane = std::simd::vec<T, 1>;
        auto const reduction = detail::pack_reduction<T>(r);
        if constexpr (requires(decltype(reduction)& op, one_lane const& a) {
                          { op(a, a) } -> std::same_as<one_lane>;
                      })
        {
            return std::simd::reduce(val, reduction);
        }
        else
        {
            T result = val[0];
            for (int i = 1; i != val.size(); ++i)
            {
                result = r(result, val[i]);
            }
            return result;
        }
    }
}    // namespace hpx::parallel::traits

#endif
