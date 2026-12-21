//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/vector_pack_backend.hpp>
#if !defined(__CUDACC__)
#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#endif

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstring>
#include <type_traits>
#endif

namespace hpx::parallel::traits {

#if !defined(__CUDACC__)
    // the packs of EVE (eve::wide)
    template <typename T>
    struct vector_pack_backend<T, std::enable_if_t<detail::is_eve_pack_v<T>>>
    {
        using type = hpx::execution::datapar_backend::eve_t;
    };
#endif

    // Outside of x86 EVE's loads and stores pass the pointer to intrinsics
    // that take pointers to the fixed width integers, and neither char* nor
    // long long* converts to those (std::int64_t is long on 64-bit Linux).
    // Its loads of the other integer types work there.
    template <>
    struct is_datapar_backend<hpx::execution::datapar_backend::eve_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<hpx::execution::datapar_backend::eve_t>
    {
        static constexpr bool has_fast_pack_operations = true;
        static constexpr bool has_fast_interleave = true;
        static constexpr bool has_bitonic_network = true;

        template <typename T>
        static constexpr bool has_packs_of = true;

        template <typename T>
        static constexpr bool loads_value_type =
            detail::datapar_target_is_x86 || !std::is_same_v<T, char>;

        template <typename T>
        static constexpr bool stores_value_type =
            detail::datapar_target_is_x86 || !std::is_integral_v<T> ||
            detail::is_fixed_width_integer_v<T>;
    };

#if !defined(__CUDACC__)
    namespace detail {

        // Whether EVE stores packs V itself. Outside x86 it stores the fixed
        // width integers only, although it has packs of the other ones (long
        // long where std::int64_t is long) and loads them.
        template <typename V>
        inline constexpr bool eve_stores_v =
            datapar_backend_traits<hpx::execution::datapar_backend::eve_t>::
                template stores_value_type<typename V::value_type>;

        // Stores the lanes of the packs EVE doesn't store, which compiles to
        // the same store instruction.
        template <typename V, typename T>
        HPX_FORCEINLINE void eve_store_lanes(V const& value, T* p) noexcept
        {
            std::memcpy(p, &value, V::size() * sizeof(T));
        }
    }    // namespace detail
#endif
}    // namespace hpx::parallel::traits

#endif
