//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    // V can be a genuine pack or a scalar value_type (width-1 pack, see
    // vector_pack_type<T, 1, Abi>); scalars take the plain load and store.
    // The value type of the range may differ from the one of the pack, as
    // with the experimental simd backend (flag_convert).

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V, typename ValueType,
        typename Enable>
    struct vector_pack_load
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V aligned(Iter& iter)
        {
            if constexpr (datapar::experimental::is_simd_v<V>)
            {
                return std::simd::unchecked_load<V>(std::addressof(*iter),
                    V::size(),
                    std::simd::flag_aligned | std::simd::flag_convert);
            }
            else
            {
                return *iter;
            }
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V unaligned(Iter& iter)
        {
            if constexpr (datapar::experimental::is_simd_v<V>)
            {
                return std::simd::unchecked_load<V>(
                    std::addressof(*iter), V::size(), std::simd::flag_convert);
            }
            else
            {
                return *iter;
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V, typename ValueType,
        typename Enable>
    struct vector_pack_store
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void aligned(
            V& value, Iter& iter)
        {
            if constexpr (datapar::experimental::is_simd_v<V>)
            {
                std::simd::unchecked_store(value, std::addressof(*iter),
                    V::size(),
                    std::simd::flag_aligned | std::simd::flag_convert);
            }
            else
            {
                *iter = value;
            }
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void unaligned(
            V& value, Iter& iter)
        {
            if constexpr (datapar::experimental::is_simd_v<V>)
            {
                std::simd::unchecked_store(value, std::addressof(*iter),
                    V::size(), std::simd::flag_convert);
            }
            else
            {
                *iter = value;
            }
        }
    };
}    // namespace hpx::parallel::traits

#endif
