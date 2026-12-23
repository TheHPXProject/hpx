//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/functional.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // Whether the backend applies Operation to packs of type Pack with vector
    // instructions. A backend specializes this for the operations it applies
    // lane by lane, for which a loop over the elements is faster: algorithms
    // use packs for those only if the execution policy asks for packs.
    HPX_CXX_CORE_EXPORT template <typename Pack,
        hpx::traits::binary_operation Operation>
    struct vector_pack_has_fast_operation : std::true_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Pack,
        hpx::traits::binary_operation Operation>
    inline constexpr bool vector_pack_has_fast_operation_v =
        vector_pack_has_fast_operation<Pack, Operation>::value;
}    // namespace hpx::parallel::traits

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_fast_operation.hpp>

#endif
