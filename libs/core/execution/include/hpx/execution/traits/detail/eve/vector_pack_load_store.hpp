//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_backend.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_load_store.hpp>

#include <eve/eve.hpp>
#include <eve/memory/aligned_ptr.hpp>
#include <eve/module/core.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    template <typename V, typename ValueType>
    struct vector_pack_load<V, ValueType,
        std::enable_if_t<detail::is_eve_pack_v<V>>>
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V aligned(Iter& iter)
        {
            return V(
                eve::as_aligned(std::addressof(*iter), eve::lanes<V::size()>));
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V unaligned(Iter& iter)
        {
            return V(std::addressof(*iter));
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename V, typename ValueType>
    struct vector_pack_store<V, ValueType,
        std::enable_if_t<detail::is_eve_pack_v<V>>>
    {
        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void aligned(
            V& value, Iter& iter)
        {
            if constexpr (detail::eve_stores_v<V>)
            {
                eve::store(value,
                    eve::as_aligned(
                        std::addressof(*iter), eve::lanes<V::size()>));
            }
            else
            {
                detail::eve_store_lanes(value, std::addressof(*iter));
            }
        }

        template <typename Iter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void unaligned(
            V& value, Iter& iter)
        {
            if constexpr (detail::eve_stores_v<V>)
            {
                eve::store(value, std::addressof(*iter));
            }
            else
            {
                detail::eve_store_lanes(value, std::addressof(*iter));
            }
        }
    };
}    // namespace hpx::parallel::traits

#endif
