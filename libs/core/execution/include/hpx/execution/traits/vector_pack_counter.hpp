//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/execution/algorithms/detail/predicates.hpp>
#include <hpx/execution/traits/vector_pack_conditionals.hpp>
#include <hpx/execution/traits/vector_pack_reduce.hpp>
#include <hpx/execution/traits/vector_pack_type.hpp>

#include <cstddef>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // Counts the set lanes of masks, lane by lane in a pack: turning each
    // mask into a number (count_bits) moves a value out of the vector unit
    // for every pack. Pack is the type of the packs whose comparison gives
    // the masks. A backend specializes this where it has something better
    // than adding the choice between one and zero in the type of the
    // elements.
    HPX_CXX_CORE_EXPORT template <typename Pack>
    struct vector_pack_counter
    {
        using value_type = typename Pack::value_type;

        // the pack of the running counts
        using type = Pack;

        // Whether to count in packs. Small types could count few elements
        // only, and have so many lanes that count_bits costs little for each.
        static constexpr bool is_fast = sizeof(value_type) >= 4;

        // the number of elements that can be counted before total has to be
        // called (float has 24 bits for integers)
        static constexpr std::size_t max_elements = std::size_t(1) << 24;

        template <typename Mask>
        HPX_HOST_DEVICE HPX_FORCEINLINE static type add(
            type const& counts, Mask const& mask) noexcept
        {
            return traits::choose(
                mask, type(counts + type(static_cast<value_type>(1))), counts);
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static std::size_t total(
            type const& counts) noexcept
        {
            return static_cast<std::size_t>(
                traits::reduce(hpx::parallel::detail::plus{}, counts));
        }
    };
}    // namespace hpx::parallel::traits

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_counter.hpp>

#endif
