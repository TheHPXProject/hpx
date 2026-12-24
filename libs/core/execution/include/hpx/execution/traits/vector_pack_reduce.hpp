//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/functional.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    namespace detail {

        // The function a backend's reduce is called with for the reduction r
        // of values of type T: the libraries know the function objects of the
        // standard library (a reduction instruction for std::plus<>, for
        // instance), but not HPX's own ones. An operation known to do the
        // same (see hpx::traits::binary_operation_of) is replaced by the
        // standard one that takes packs, all others are passed on. (The
        // standard library has no function objects for the minimum and the
        // maximum.)
        HPX_CXX_CORE_EXPORT template <typename T, typename Reduce>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto pack_reduction(
            [[maybe_unused]] Reduce r)
        {
            using hpx::traits::binary_operation;
            constexpr binary_operation operation =
                hpx::traits::binary_operation_of_v<Reduce, T>;

            if constexpr (operation == binary_operation::plus)
                return std::plus<>{};
            else if constexpr (operation == binary_operation::multiplies)
                return std::multiplies<>{};
            else if constexpr (operation == binary_operation::bit_and)
                return std::bit_and<>{};
            else if constexpr (operation == binary_operation::bit_or)
                return std::bit_or<>{};
            else if constexpr (operation == binary_operation::bit_xor)
                return std::bit_xor<>{};
            else
                return r;
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Reduce>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr T reduce(Reduce, T val) noexcept
    {
        return val;
    }
}    // namespace hpx::parallel::traits

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_reduce.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_reduce.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_reduce.hpp>

#endif
