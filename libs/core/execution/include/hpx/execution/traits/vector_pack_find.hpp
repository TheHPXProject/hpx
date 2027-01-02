//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <cstddef>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT HPX_HOST_DEVICE HPX_FORCEINLINE constexpr int
    find_first_of(bool msk) noexcept
    {
        return msk ? 0 : -1;
    }

    // the position of the first false element of the mask, -1 if there is
    // none (find_first_of(!msk))
    HPX_CXX_CORE_EXPORT HPX_HOST_DEVICE HPX_FORCEINLINE constexpr int
    find_first_not_of(bool msk) noexcept
    {
        return msk ? -1 : 0;
    }

    // whether the lane index of the mask is true (a bool has one lane)
    HPX_CXX_CORE_EXPORT HPX_HOST_DEVICE HPX_FORCEINLINE constexpr bool
    test_lane(bool msk, [[maybe_unused]] std::size_t index) noexcept
    {
        return msk;
    }
}    // namespace hpx::parallel::traits

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_find.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_find.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_find.hpp>

#endif
