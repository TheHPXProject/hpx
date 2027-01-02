//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

// The names the datapar code and its tests use for the C++26 std::simd
// packs. std::simd's mask is basic_mask<sizeof(T), Abi> (the element size,
// not the element type), so simd_mask<T, Abi> is an alias onto it.
#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <simd>
#include <type_traits>
#endif

namespace hpx::datapar::std_simd {

    // the ABI tag of the native pack of T
    HPX_CXX_CORE_EXPORT template <typename T>
    using native = std::simd::vec<T>::abi_type;

    HPX_CXX_CORE_EXPORT template <typename T, typename Abi = native<T>>
    using simd = std::simd::basic_vec<T, Abi>;

    HPX_CXX_CORE_EXPORT template <typename T, typename Abi = native<T>>
    using simd_mask = std::simd::basic_mask<sizeof(T), Abi>;

    HPX_CXX_CORE_EXPORT template <typename T>
    using native_simd = std::simd::vec<T>;

    // the width of std::simd::vec is a signed integer (int in libstdc++)
    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    using fixed_size_simd = std::simd::vec<T, static_cast<int>(N)>;

    // The largest N of fixed_size_simd<T, N> the backend uses; std::simd
    // supports at least 64 lanes for every vectorizable type
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr std::size_t max_fixed_size = 64;

    HPX_CXX_CORE_EXPORT template <typename T>
    struct is_simd : std::false_type
    {
    };

    template <typename T, typename Abi>
    struct is_simd<std::simd::basic_vec<T, Abi>> : std::true_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool is_simd_v = is_simd<T>::value;
}    // namespace hpx::datapar::std_simd

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
// the names of hpx::datapar::experimental, for the code using HPX: those of
// the configured backend
namespace hpx::datapar::experimental {

    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::std_simd;
}    // namespace hpx::datapar::experimental
#endif

namespace hpx::parallel::traits::detail {

    // Whether T is a pack (Mask a mask) of this backend: the traits of the
    // other backends don't take them.
    template <typename T>
    inline constexpr bool is_std_simd_pack_v = false;

    template <typename T, typename Abi>
    inline constexpr bool is_std_simd_pack_v<std::simd::basic_vec<T, Abi>> =
        true;

    template <typename Mask>
    inline constexpr bool is_std_simd_mask_v = false;

    template <std::size_t Bytes, typename Abi>
    inline constexpr bool
        is_std_simd_mask_v<std::simd::basic_mask<Bytes, Abi>> = true;
}    // namespace hpx::parallel::traits::detail

#endif
