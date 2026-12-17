//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/algorithms/detail/predicates.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_conditionals.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_reduce.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>

#include <cstddef>
#include <cstdint>

#include <eve/module/core.hpp>
#include <eve/wide.hpp>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // EVE's choose takes masks of other element types: count in integers of
    // the size of the elements, their additions take less time than those of
    // floating point values.
    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
    struct vector_pack_counter<eve::wide<T, Width>>
    {
        using value_type = eve::as_integer_t<T, unsigned>;
        using type = eve::wide<value_type, Width>;

        static constexpr bool is_fast = sizeof(T) >= 4;
        static constexpr std::size_t max_elements = std::size_t(1) << 24;

        template <typename Mask>
        HPX_HOST_DEVICE HPX_FORCEINLINE static type add(
            type const& counts, Mask const& mask) noexcept
        {
            return traits::choose(
                mask, type(counts + type(value_type(1))), counts);
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static std::size_t total(
            type const& counts) noexcept
        {
            return static_cast<std::size_t>(
                traits::reduce(hpx::parallel::detail::plus{}, counts));
        }
    };
}    // namespace hpx::parallel::traits

#endif
