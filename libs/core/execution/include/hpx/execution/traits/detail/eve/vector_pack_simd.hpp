//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <eve/eve.hpp>
#include <eve/std.hpp>

namespace hpx::parallel::traits::detail {

    // Whether T is a pack (Mask a mask) of this backend: the traits of the
    // other backends don't take them.
    template <typename T>
    inline constexpr bool is_eve_pack_v = false;

    template <typename T, eve::width_type Width>
    inline constexpr bool is_eve_pack_v<eve::wide<T, Width>> = true;

    // (also EVE's scalar logicals, which its operations give for scalars)
    template <typename Mask>
    inline constexpr bool is_eve_mask_v = eve::logical_value<Mask>;
}    // namespace hpx::parallel::traits::detail

namespace hpx::datapar::eve {

    HPX_CXX_CORE_EXPORT using namespace ::eve::experimental;

    // The largest N of fixed_size_simd<T, N>; as with std::experimental::simd
    // it doesn't depend on the hardware: eve::wide<T, N> spans as many
    // registers as it needs (N must be a power of two, though)
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr int max_fixed_size = 32;
}    // namespace hpx::datapar::eve

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
// the names of hpx::datapar::experimental, for the code using HPX: those of
// the configured backend
namespace hpx::datapar::experimental {

    HPX_CXX_CORE_EXPORT using namespace hpx::datapar::eve;
}    // namespace hpx::datapar::experimental
#endif

#endif
