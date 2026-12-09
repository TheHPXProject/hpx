//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#include <type_traits>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_min(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (std::simd::min) (lhs, rhs);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_max(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (std::simd::max) (lhs, rhs);
    }

    ///////////////////////////////////////////////////////////////////////
    // the generator constructor; it passes the lane as an integral_constant
    // of std::simd's signed size type, gen takes one of std::size_t
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Generator>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_generate(
        Generator&& gen) noexcept
    {
        using value_type = Vector::value_type;
        return Vector([&](auto i) {
            return static_cast<value_type>(
                gen(std::integral_constant<std::size_t, decltype(i)::value>{}));
        });
    }
}    // namespace hpx::parallel::traits

#endif
