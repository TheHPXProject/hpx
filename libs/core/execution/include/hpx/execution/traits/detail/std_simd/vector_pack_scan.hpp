//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

// std::simd has no lane shifts; they are built with vector_pack_generate
// (the generator constructor)
#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/detail/vector_pack_scan_shifts.hpp>

namespace hpx::parallel::traits::detail {

    template <typename Vector>
        requires(is_std_simd_pack_v<Vector>)
    inline constexpr bool vector_pack_scans_by_shifts_v<Vector> = true;
}    // namespace hpx::parallel::traits::detail

#endif
