//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_load_store.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    // The value type of the range may differ from the one of the pack, as
    // with the experimental simd backend (flag_convert). The scalars (packs
    // of one lane, see vector_pack_type<T, 1>) take the primary templates.

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V, typename ValueType>
    struct vector_pack_load<V, ValueType,
        std::enable_if_t<detail::is_std_simd_pack_v<V>>>
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V aligned(Iter& iter)
        {
            return std::simd::unchecked_load<V>(std::addressof(*iter),
                V::size(), std::simd::flag_aligned | std::simd::flag_convert);
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V unaligned(Iter& iter)
        {
            return std::simd::unchecked_load<V>(
                std::addressof(*iter), V::size(), std::simd::flag_convert);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V, typename ValueType>
    struct vector_pack_store<V, ValueType,
        std::enable_if_t<detail::is_std_simd_pack_v<V>>>
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void aligned(
            V& value, Iter& iter)
        {
            std::simd::unchecked_store(value, std::addressof(*iter), V::size(),
                std::simd::flag_aligned | std::simd::flag_convert);
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void unaligned(
            V& value, Iter& iter)
        {
            std::simd::unchecked_store(value, std::addressof(*iter), V::size(),
                std::simd::flag_convert);
        }
    };
}    // namespace hpx::parallel::traits

#endif
